/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_ping6.c — <net.h>'s ICMPv6 echo ("ping", #889 step 3): net_ping6_send /
 * net_ping6_recv / net_ping6_hops
 *
 * As net_ping.c for IPv4: net_ping6_send builds an echo request (RFC 4443:
 * type 128, the program's identifier, the sequence number, size bytes of
 * data 0, 1, 2 ...) in the stack's frame buffer and sends it with
 * __net6_out (0 while Neighbor Discovery asks for the next hop). The core
 * hands each echo reply whose checksum is right to __net6_icmp_reply (this
 * one, replacing net6_weak.s45's), and the ICMPv6 errors for what we sent
 * whose original is ICMPv6: destination unreachable, packet too big, time
 * exceeded (a router on the way: the request's hop limit, net_ping6_hops,
 * run out; traceroute). One with our identifier is kept until
 * net_ping6_recv takes it (one at a time). The identifier is random.
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>

__fastcall__ unsigned int __net_random(void);
extern unsigned char __net6_hops;

static unsigned int ping_id;
static unsigned char ping_hops;
static unsigned char have;
static net_ping6_reply_t kept;

/* (called from net_poll: an echo reply, or an ICMPv6 error whose original
   is an ICMPv6 message we sent; it must not send) */
__fastcall__ void __net6_icmp_reply(const unsigned char *ip6, const unsigned char *icmp, unsigned int len) {
    const unsigned char *e = icmp;
    if (have || !ping_id) return;
    kept.type = icmp[0];
    kept.code = icmp[1];
    if (icmp[0] != NET_ICMP6_ECHO_REPLY) {
        e = icmp + 48;                  /* our echo request inside the error (no extension headers) */
        if (len < 56 || e[0] != 128) return;
        kept.size = 0;
    } else {
        kept.size = len - 8;
    }
    if (e[4] != (unsigned char)(ping_id >> 8) || e[5] != (unsigned char)ping_id) return;
    kept.seq = ((unsigned int)e[6] << 8) | e[7];
    memcpy(&kept.from, ip6 + 8, 16);
    kept.hops = ip6[7];
    have = 1;
}

__fastcall__ signed int net_ping6_send(const struct in6_addr *to, unsigned int seq, unsigned int size) {
    unsigned char *p = __net_tx + 54;
    unsigned int i;
    signed char r;
    if (size + 62 > NET6_FRAME_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    if (!ping_id) ping_id = __net_random() | 1;
    p[0] = 128;                         /* echo request */
    p[1] = 0;
    p[4] = (unsigned char)(ping_id >> 8);
    p[5] = (unsigned char)ping_id;
    p[6] = (unsigned char)(seq >> 8);
    p[7] = (unsigned char)seq;
    for (i = 0; i < size; i++) p[8 + i] = (unsigned char)i;
    __net6_hops = ping_hops;
    r = __net6_out(__net_tx, to->s6_addr, NH_ICMP6, size + 8, 0);
    __net6_hops = 0;
    return r;
}

__fastcall__ void net_ping6_hops(unsigned char hops) {
    ping_hops = hops;
}

__fastcall__ signed int net_ping6_recv(net_ping6_reply_t *r) {
    net_poll();
    if (!have) return 0;
    *r = kept;
    have = 0;
    return 1;
}
