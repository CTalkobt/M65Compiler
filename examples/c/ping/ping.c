/* ping.c — ICMP echo over the MEGA65's Ethernet port, as the ping command
 *
 *     RUN "PING" : REM WWW.CNN.COM
 *     RUN "PING" : REM 192.168.1.1, 10
 *
 * The host (a name or a.b.c.d) and how many requests (4 if not given) come
 * from the BASIC line, after ":REM" (main's argc / argv: stdlib_asm/
 * mainargs.s45; without REM, BASIC turns words such as TO in a host name
 * into keywords). It starts the network (net_init, DHCP), looks the name up
 * (DNS), then pings it once a second with net_ping (which waits for the
 * reply and times it with clock_us: frames and the raster line, to tens of
 * microseconds), printing each reply and at the end the statistics, as
 * Linux's ping does. A request a router answers with an ICMP error (#881:
 * destination unreachable, time to live exceeded) is printed as ping
 * prints it, and not counted as received. A key stops it early.
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <conio.h>

#define DATA 56                         /* data bytes a request, as ping's */

static void print_ms(unsigned long us) {
    printf("%lu.%lu", us / 1000, us % 1000 / 100);
}

static const char *addr_text(in_addr_t a) {
    struct in_addr ia;
    ia.s_addr = a;
    return inet_ntoa(ia);
}

int main(int argc, char **argv) {
    const char *host;
    struct hostent *h;
    in_addr_t ip;
    unsigned int count, seq, sent = 0, got = 0;
    unsigned long rmin = 0xFFFFFFFFUL, rmax = 0, rsum = 0;
    signed long rtt;
    net_ping_reply_t rep;
    clock_t start;

    putchar(14);                        /* upper and lower case */
    if (argc < 2 || !argv[1][0]) {
        printf("usage: RUN \"PING\" : REM host [, count]\n");
        printf("  e.g. RUN \"PING\" : REM WWW.CNN.COM\n");
        return 1;
    }
    host = argv[1];
    count = argc > 2 ? (unsigned int)atoi(argv[2]) : 4;
    if (!count) count = 4;

    if (net_init()) {
        printf("ping: no network (net_init: errno %d)\n", errno);
        return 1;
    }
    printf("dhcp...");
    if (net_dhcp()) {
        printf(" no answer (errno %d)\n", errno);
        return 1;
    }
    printf(" %s\n", addr_text(net_info()->ip));
    h = gethostbyname(host);
    if (!h) {
        printf("ping: %s: unknown host (errno %d)\n", host, errno);
        return 1;
    }
    memcpy(&ip, h->h_addr_list[0], 4);
    printf("PING %s (%s) %u data bytes\n", host, addr_text(ip), DATA);

    net_timeout(2 * CLOCKS_PER_SEC);    /* a reply within 2 s */
    for (seq = 1; seq <= count; seq++) {
        start = clock();
        sent++;
        rtt = net_ping(ip, DATA, &rep);
        if (rtt < 0) {
            printf("request timeout for icmp_seq %u\n", seq);
        } else if (rep.type != NET_ICMP_ECHO_REPLY) {
            printf("From %s icmp_seq=%u %s\n", addr_text(rep.from), seq,
                   rep.type == NET_ICMP_TIME_EXCEEDED ? "Time to live exceeded"
                   : rep.code == NET_UNREACH_NET      ? "Destination Net Unreachable"
                   : rep.code == NET_UNREACH_PORT     ? "Destination Port Unreachable"
                                                      : "Destination Host Unreachable");
        } else {
            got++;
            rsum += (unsigned long)rtt;
            if ((unsigned long)rtt < rmin) rmin = (unsigned long)rtt;
            if ((unsigned long)rtt > rmax) rmax = (unsigned long)rtt;
            printf("%u bytes from %s: icmp_seq=%u ttl=%u time=", rep.size + 8, addr_text(rep.from), seq, rep.ttl);
            print_ms((unsigned long)rtt);
            printf(" ms\n");
        }
        if (seq == count) break;
        while (clock() - start < CLOCKS_PER_SEC && !kbhit()) net_poll();   /* the next a second after */
        if (kbhit()) {
            cgetc();
            break;
        }
    }

    printf("\n--- %s ping statistics ---\n", host);
    printf("%u packets transmitted, %u received, %u%% packet loss\n", sent, got,
           sent ? (unsigned int)((sent - got) * 100UL / sent) : 0);
    if (got) {
        printf("rtt min/avg/max = ");
        print_ms(rmin);
        printf("/");
        print_ms(rsum / got);
        printf("/");
        print_ms(rmax);
        printf(" ms\n");
    }
    return got ? 0 : 1;
}
