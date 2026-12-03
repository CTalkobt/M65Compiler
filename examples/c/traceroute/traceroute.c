/* traceroute.c — the routers on the way to a host, as the traceroute
 * command (#881)
 *
 *     RUN "TRACEROUTE" : REM WWW.CNN.COM
 *     RUN "TRACEROUTE" : REM 8.8.8.8, 20
 *
 * The host (a name or a.b.c.d) and the most hops (30 if not given) come
 * from the BASIC line, after ":REM" (main's argc / argv). It starts the
 * network (net_init, DHCP), looks the name up (DNS), then sends ICMP echo
 * requests (traceroute -I, as Windows' tracert) with a time to live of 1, 2,
 * 3 ... (net_ping_ttl): the router where it runs out answers "time
 * exceeded" (net_ping gives its address and the round trip), and the host
 * itself the echo reply, which ends it. Three requests a hop, each waited
 * for up to 2 s ("*" when none came); "!H", "!N", "!P" mark a destination
 * unreachable. A key stops it early.
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <conio.h>

#define TRIES 3
#define DATA 32

static const char *addr_text(in_addr_t a) {
    struct in_addr ia;
    ia.s_addr = a;
    return inet_ntoa(ia);
}

int main(int argc, char **argv) {
    const char *host;
    struct hostent *h;
    in_addr_t ip, shown;
    unsigned int hops, ttl, k;
    unsigned char done = 0;
    signed long rtt;
    net_ping_reply_t rep;

    putchar(14);                        /* upper and lower case */
    if (argc < 2 || !argv[1][0]) {
        printf("usage: RUN \"TRACEROUTE\" : REM host [, hops]\n");
        printf("  e.g. RUN \"TRACEROUTE\" : REM WWW.CNN.COM\n");
        return 1;
    }
    host = argv[1];
    hops = argc > 2 ? (unsigned int)atoi(argv[2]) : 30;
    if (!hops || hops > 255) hops = 30;

    if (net_init()) {
        printf("traceroute: no network (net_init: errno %d)\n", errno);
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
        printf("traceroute: %s: unknown host (errno %d)\n", host, errno);
        return 1;
    }
    memcpy(&ip, h->h_addr_list[0], 4);
    printf("traceroute to %s (%s), %u hops max\n", host, addr_text(ip), hops);

    net_timeout(2 * CLOCKS_PER_SEC);
    for (ttl = 1; ttl <= hops && !done; ttl++) {
        net_ping_ttl((unsigned char)ttl);
        printf("%2u ", ttl);
        shown = 0;
        for (k = 0; k < TRIES; k++) {
            if (kbhit()) {
                cgetc();
                printf("\n");
                net_ping_ttl(0);
                return 1;
            }
            rtt = net_ping(ip, DATA, &rep);
            if (rtt < 0) {
                printf(" *");
                continue;
            }
            if (rep.from != shown) {        /* a router's address once a line */
                printf(" %s", addr_text(rep.from));
                shown = rep.from;
            }
            printf(" %lu.%lu ms", (unsigned long)rtt / 1000, (unsigned long)rtt % 1000 / 100);
            if (rep.type == NET_ICMP_ECHO_REPLY) {
                done = 1;
            } else if (rep.type == NET_ICMP_UNREACH) {
                printf(rep.code == NET_UNREACH_NET ? " !N" : rep.code == NET_UNREACH_PROTO ? " !P" : " !H");
                done = 1;
            }
        }
        printf("\n");
    }
    net_ping_ttl(0);
    return done ? 0 : 1;
}
