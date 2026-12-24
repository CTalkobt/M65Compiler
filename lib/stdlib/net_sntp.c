/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_sntp.c — <net.h>'s net_sntp: the time from an NTP server (SNTP,
 * RFC 4330; #879)
 *
 * A 48-byte client request (version 4, mode 3) to the server's port 123,
 * its transmit timestamp a value of the call's own; the answer taken is a
 * server's (mode 4) from that address and port, for this request (its
 * originate timestamp ours), synchronized (stratum 1 to 15, leap indicator
 * not 3). Its transmit timestamp, seconds since 1900, becomes time_t's
 * seconds since 2000 (unsigned arithmetic: right until 2068, NTP's era 1
 * included), half the round trip (clock_us) added. The request goes again
 * every second (UDP may lose it) until net_timeout's time from the call.
 */

#include <net.h>
#include <errno.h>
#include <string.h>
#include <time.h>

__fastcall__ unsigned char __net_waiting(unsigned long t);

#define NTP_PORT 123
/* 2000-01-01 00:00:00 UTC in NTP's seconds (since 1900-01-01) */
#define NTP_2000 3155673600UL
#define RESEND_US 1000000UL

/* the default server (gethostbyname sends a name's letters as ASCII) */
static const char pool[] = "pool.ntp.org";

static unsigned long g32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

__fastcall__ signed int net_sntp(const char *server, struct timespec *t) {
    static unsigned char pkt[48];
    static unsigned char req[48];
    clock_t start = clock();
    struct sockaddr_in to, from;
    socklen_t fl;
    in_addr_t ip;
    signed int s, n;
    unsigned long sent, rtt, frac, ns, sec;

    if (server) {
        struct hostent *h = gethostbyname(server);
        if (!h) return -1;
        memcpy(&ip, h->h_addr, 4);
    } else if ((ip = net_info()->ntp) == 0) {
        struct hostent *h = gethostbyname(pool);
        if (!h) return -1;
        memcpy(&ip, h->h_addr, 4);
    }

    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    net_nonblock(s, 1);
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(NTP_PORT);
    to.sin_addr.s_addr = ip;

    memset(req, 0, sizeof req);
    req[0] = 0x23;                      /* LI 0, version 4, mode 3 (client) */
    sent = clock_us();
    memcpy(req + 40, &sent, 4);         /* a transmit time of our own, */
    memcpy(req + 44, &start, 4);        /* echoed as the originate time */

    for (;;) {
        /* (sendto: -1 EAGAIN while ARP asks for the next hop) */
        sent = clock_us();
        while (sendto(s, req, sizeof req, 0, (struct sockaddr *)&to, sizeof to) < 0) {
            if (errno != EAGAIN || !__net_waiting(start)) goto fail;
            net_poll();
        }
        for (;;) {
            fl = sizeof from;
            n = recvfrom(s, pkt, sizeof pkt, 0, (struct sockaddr *)&from, &fl);
            if (n >= 48 && from.sin_addr.s_addr == ip && from.sin_port == to.sin_port &&
                (pkt[0] & 7) == 4 && (pkt[0] >> 6) != 3 && pkt[1] >= 1 && pkt[1] <= 15 &&
                !memcmp(pkt + 24, req + 40, 8))
                goto answer;
            if (n < 0 && errno != EAGAIN) goto fail;
            if (!__net_waiting(start)) {
                errno = ETIMEDOUT;
                goto fail;
            }
            if (clock_us() - sent >= RESEND_US) break;
        }
    }

answer:
    rtt = clock_us() - sent;
    closesocket(s);
    sec = g32(pkt + 40) - NTP_2000;
    frac = g32(pkt + 44) >> 16;         /* 1/65536 s */
    /* frac * 10^9 / 65536 = frac * 15625 / 1024 * 1000 */
    ns = frac * 15625UL;
    ns = (ns >> 10) * 1000UL + ((ns & 1023) * 1000UL >> 10);
    ns += rtt / 2 * 1000UL;
    while (ns >= 1000000000UL) {
        ns -= 1000000000UL;
        sec++;
    }
    t->tv_sec = (time_t)sec;
    t->tv_nsec = (signed long)ns;
    return 0;

fail:
    n = errno;
    closesocket(s);
    errno = n;
    return -1;
}
