/* ping.c — ICMP echo over the MEGA65's Ethernet port, as the ping command
 *
 *     RUN "PING" : REM WWW.CNN.COM
 *     RUN "PING" : REM 192.168.1.1, 10
 *
 * The host (a name or a.b.c.d) and how many requests (4 if not given) come
 * from the BASIC line, after ":REM" (main's argc / argv: stdlib_asm/
 * mainargs.s45; without REM, BASIC turns words such as TO in a host name
 * into keywords). It starts the network (net_init, DHCP), looks the name up
 * (DNS), then sends an echo request of 56 data bytes a second, printing
 * each reply's time, and at the end the statistics, as Linux's ping does.
 * RUN/STOP (any key) stops it early.
 *
 * Times: clock() counts video frames (20 ms at 50 Hz); between two frames
 * the raster line ($D052/$D053, the VIC-IV's physical line) gives the time
 * within the frame, so a time is good to about a raster line (tens of
 * microseconds), shown to a tenth of a millisecond.
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <conio.h>

#define DATA 56                         /* data bytes a request, as ping's */
#define REG(a) (*(volatile unsigned char *)(a))

static unsigned long frame_us;          /* a frame's microseconds */
static unsigned int lines;              /* physical raster lines a frame */
static unsigned int irq_line;           /* where clock() goes up */

static unsigned int raster(void) {
    unsigned char hi, lo;
    do {
        hi = REG(0xD053) & 0x0F;
        lo = REG(0xD052);
    } while (hi != (REG(0xD053) & 0x0F));
    return ((unsigned int)hi << 8) | lo;
}

/* the raster's lines a frame, and the line at which clock() counts */
static void clock_setup(void) {
    clock_t c = clock();
    unsigned int r, top = 0;
    frame_us = 1000000UL / CLOCKS_PER_SEC;
    while (clock() == c) { }            /* a frame begins (as clock() sees it) */
    irq_line = raster();
    c = clock();
    while (clock() - c < 2) {
        r = raster();
        if (r > top) top = r;
    }
    lines = top + 1;
}

/* microseconds since power-on (wraps after about 70 minutes) */
static unsigned long now_us(void) {
    clock_t c1, c2;
    unsigned int r;
    do {
        c1 = clock();
        r = raster();
        c2 = clock();
    } while (c1 != c2);
    r = r >= irq_line ? r - irq_line : r + lines - irq_line;
    return c1 * frame_us + (unsigned long)r * frame_us / lines;
}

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
    unsigned long t0, rtt, rmin = 0xFFFFFFFFUL, rmax = 0, rsum = 0;
    signed int r;
    net_ping_reply_t rep;
    unsigned char stop = 0;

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
    clock_setup();
    printf("PING %s (%s) %u data bytes\n", host, addr_text(ip), DATA);

    for (seq = 1; seq <= count && !stop; seq++) {
        clock_t start = clock();
        /* sent at once, or after ARP has found the next hop */
        while ((r = net_ping_send(ip, seq, DATA)) == 0) {
            net_poll();
            if (clock() - start > CLOCKS_PER_SEC * 2) break;
        }
        t0 = now_us();
        if (r < 0) {
            printf("ping: send failed (errno %d)\n", errno);
            break;
        }
        if (r == 0) {
            printf("no route to %s (no ARP answer)\n", addr_text(ip));
            sent++;
            continue;
        }
        sent++;
        /* the reply: within 2 s */
        for (;;) {
            if (net_ping_recv(&rep) && rep.seq == seq) {
                rtt = now_us() - t0;
                got++;
                rsum += rtt;
                if (rtt < rmin) rmin = rtt;
                if (rtt > rmax) rmax = rtt;
                printf("%u bytes from %s: icmp_seq=%u ttl=%u time=", rep.size + 8, addr_text(rep.from), seq,
                       rep.ttl);
                print_ms(rtt);
                printf(" ms\n");
                break;
            }
            if (clock() - start > CLOCKS_PER_SEC * 2) {
                printf("request timeout for icmp_seq %u\n", seq);
                break;
            }
            if (kbhit()) {
                cgetc();
                stop = 1;
                break;
            }
        }
        /* the next a second after this one */
        while (!stop && seq < count && clock() - start < CLOCKS_PER_SEC) {
            net_poll();
            if (kbhit()) {
                cgetc();
                stop = 1;
            }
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
