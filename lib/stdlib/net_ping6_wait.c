/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_ping6_wait.c — <net.h>'s net_ping6 (#889 step 3): an ICMPv6 echo
 * request sent and its reply waited for, the round trip timed (clock_us)
 *
 * As net_ping_wait.c: the request (a sequence number of its own) is sent
 * again while Neighbor Discovery asks for the next hop; replies are taken
 * until the one for it comes. Both waits end at net_timeout (frames, from
 * the call; 0: for ever): -1, errno ETIMEDOUT.
 */

#include <net.h>
#include <errno.h>
#include <time.h>

__fastcall__ unsigned char __net_waiting(unsigned long t);

static unsigned int seq;

__fastcall__ signed long net_ping6(const struct in6_addr *to, unsigned int size, net_ping6_reply_t *reply) {
    clock_t start = clock();
    unsigned long t0;
    signed int r;
    net_ping6_reply_t rep;
    seq++;
    while ((r = net_ping6_send(to, seq, size)) == 0) {
        net_poll();
        if (!__net_waiting(start)) {
            errno = ETIMEDOUT;
            return -1;
        }
    }
    if (r < 0) return -1;
    t0 = clock_us();
    for (;;) {
        if (net_ping6_recv(&rep) && rep.seq == seq) {
            t0 = clock_us() - t0;
            if (reply) *reply = rep;
            return (signed long)t0;
        }
        if (!__net_waiting(start)) {
            errno = ETIMEDOUT;
            return -1;
        }
    }
}
