/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_sock.c — <net.h>'s sockets over IPv6 (#889 steps 4 and 5): the IPv4
 * sockets, UDP and TCP, carry IPv6 peers through tokens
 *
 * The sockets (net_sock.s45, net_tcp.s45) keep a peer as a 4-byte IPv4
 * address. An IPv6 peer is given one of the class E addresses 240.0.0.0 -
 * 240.0.0.15, never used on a network: a token for an entry of this table
 * of 16 IPv6 addresses, the one used longest ago replaced when a new
 * address needs one (a peer silent while 16 others come and go can lose
 * its entry). Through it the sockets' code is IPv6's too:
 *   - sockaddr_in6 in: __net6_addr_of (net_sock.s45's for family AF_INET6)
 *     gives the port and the address's token; an IPv4-mapped address
 *     (::ffff:a.b.c.d) gives the IPv4 address itself (sent as IPv4).
 *   - out: __net6_fill_addr (net_sock.s45's for a token) writes the
 *     sockaddr_in6 for recvfrom and accept (28 bytes; cut to the length
 *     given, which is set to 28).
 *   - sending: __net_ip_send (net_core.s45) hands a datagram for a token to
 *     __net6_ip_send: it is moved 20 bytes on (after IPv6's longer header),
 *     a TCP SYN's MSS option lowered to what fits, and sent by __net6_out
 *     (which makes the checksum again over IPv6's pseudo-header).
 *   - receiving: UDP and TCP for us from net6_core.c, checksums checked
 *     (UDP's is required in IPv6), go to the IPv4 hooks (__net_udp_in,
 *     __net_tcp_in: the sockets' when linked, else net_weak.s45's) with an
 *     IPv4 header made up for them: the sender's token, our IPv4 address;
 *     a SYN's MSS option lowered as above.
 *   - ICMPv6 destination unreachable for what a socket sent goes to
 *     __net_icmp_sock as IPv4's (port unreachable ECONNREFUSED, the others
 *     EHOSTUNREACH); packet too big and time exceeded are passed over.
 * Linked with IPv6's core (it calls __net6_udp_in / __net6_tcp_in).
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>

#define NT 16
static unsigned char tk_addr[NT][16];
static unsigned char tk_age[NT];
static unsigned char tk_n, tk_clock;
static unsigned char fake[20 + 8 + 20 + 8];      /* an IPv4 header made up (or an ICMPv4 error) */

extern unsigned char __net_pa[];                 /* net_sock.s45's port and address (6 bytes) */
__fastcall__ void __net_udp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len);
__fastcall__ void __net_tcp_in(const unsigned char *ip, const unsigned char *tcp, unsigned int len);
__fastcall__ void __net_icmp_sock(const unsigned char *icmp, unsigned int len);

/* the token of a (an entry made when there is none) */
static unsigned char token(const unsigned char *a) {
    unsigned char i, old = 0;
    ++tk_clock;
    for (i = 0; i < tk_n; ++i)
        if (!memcmp(tk_addr[i], a, 16)) goto found;
    if (tk_n < NT) {
        i = tk_n++;
    } else {
        for (i = 1; i < NT; ++i)                 /* the one used longest ago */
            if ((unsigned char)(tk_clock - tk_age[i]) > (unsigned char)(tk_clock - tk_age[old])) old = i;
        i = old;
    }
    memcpy(tk_addr[i], a, 16);
found:
    tk_age[i] = tk_clock;
    return i;
}

/* the IPv6 address of a token (240.0.0.n), or 0 */
static const unsigned char *addr_of(const unsigned char *v4) {
    if (v4[0] != 240 || v4[1] || v4[2] || v4[3] >= tk_n) return 0;
    tk_age[v4[3]] = ++tk_clock;
    return tk_addr[v4[3]];
}

/* an IPv4 header for the hooks: from the token of src, to our IPv4 address */
static void fake_ip(unsigned char *h, const unsigned char *src, unsigned char proto) {
    memset(h, 0, 20);
    h[0] = 0x45;
    h[8] = 64;
    h[9] = proto;
    h[12] = 240;
    h[15] = token(src);
    memcpy(h + 16, __net_cfg, 4);
}

/* a TCP segment's MSS option (in a SYN) lowered to what fits IPv6 */
static void clamp_mss(unsigned char *tcp, unsigned int len) {
    unsigned int hl = (unsigned int)(tcp[12] >> 4) * 4, i = 20, mss, max = NET6_FRAME_MAX - 74;
    if (!(tcp[13] & 0x02) || hl > len) return;
    while (i + 4 <= hl) {
        if (tcp[i] == 0) break;
        if (tcp[i] == 1) { ++i; continue; }
        if (tcp[i] == 2 && tcp[i + 1] == 4) {
            mss = ((unsigned int)tcp[i + 2] << 8) | tcp[i + 3];
            if (mss > max) {
                tcp[i + 2] = (unsigned char)(max >> 8);
                tcp[i + 3] = (unsigned char)max;
            }
            return;
        }
        if (tcp[i + 1] < 2) break;
        i += tcp[i + 1];
    }
}

static unsigned char sum_ok(const unsigned char *ip6, const unsigned char *u, unsigned int len, unsigned char nh) {
    return !__net_csum(u, len, __net_csum_add(ip6 + 8, 32, 0) + len + nh);
}

__fastcall__ void __net6_udp_in(const unsigned char *ip6, const unsigned char *udp, unsigned int len) {
    unsigned int ul;
    if (len < 8) return;
    ul = ((unsigned int)udp[4] << 8) | udp[5];
    if (ul < 8 || ul > len || !(udp[6] | udp[7]) || !sum_ok(ip6, udp, ul, NH_UDP)) return;
    fake_ip(fake, ip6 + 8, NH_UDP);
    __net_udp_in(fake, udp, ul);
}

__fastcall__ void __net6_tcp_in(const unsigned char *ip6, const unsigned char *tcp, unsigned int len) {
    if (len < 20 || ip6[24] == 0xFF || !sum_ok(ip6, tcp, len, NH_TCP)) return;
    clamp_mss((unsigned char *)tcp, len);
    fake_ip(fake, ip6 + 8, NH_TCP);
    __net_tcp_in(fake, tcp, len);
}

/* an ICMPv6 error for a UDP datagram or TCP segment we sent, as IPv4's */
__fastcall__ void __net6_icmp_sock(const unsigned char *ip6, const unsigned char *icmp, unsigned int len) {
    const unsigned char *orig = icmp + 8;
    unsigned char *h = fake + 8;
    (void)ip6;
    if (icmp[0] != NET_ICMP6_UNREACH || len < 56) return;
    memset(fake, 0, 8);
    fake[0] = 3;
    fake[1] = icmp[1] == NET_UNREACH6_PORT ? 3 : 1;   /* port: ECONNREFUSED; else host */
    memset(h, 0, 20);
    h[0] = 0x45;
    h[9] = orig[6];
    memcpy(h + 12, __net_cfg, 4);
    h[16] = 240;
    h[19] = token(orig + 24);
    memcpy(h + 20, orig + 40, 8);
    __net_icmp_sock(fake, 36);
}

/* (net_core.s45's __net_ip_send for a token) the datagram of len bytes at
   __net_tx + 34 sent to the token's IPv6 address: as __net_ip_send */
__fastcall__ signed char __net6_ip_send(const unsigned char *dst, unsigned char proto, unsigned int len) {
    const unsigned char *a = addr_of(dst);
    if (!a) {
        errno = EHOSTUNREACH;
        return -1;
    }
    if (len + 54 > NET6_FRAME_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    memmove(__net_tx + 54, __net_tx + 34, len);
    if (proto == NH_TCP) clamp_mss(__net_tx + 54, len);
    return __net6_out(__net_tx, a, proto, len, 0);
}

/* (net_sock.s45's, for a sockaddr of family AF_INET6) its port and address
   (a token, or an IPv4-mapped address's IPv4 one) into net_sock.s45's
   __net_pa: 0, or the errno (EINVAL: shorter than a sockaddr_in6) */
__fastcall__ unsigned char __net6_addr_of(const struct sockaddr_in6 *sa, socklen_t len) {
    const unsigned char *a = sa->sin6_addr.s6_addr;
    if (len < sizeof(struct sockaddr_in6)) return EINVAL;
    memcpy(__net_pa, &sa->sin6_port, 2);
    if (IN6_IS_ADDR_V4MAPPED(&sa->sin6_addr)) {
        memcpy(__net_pa + 2, a + 12, 4);
    } else {
        __net_pa[2] = 240;
        __net_pa[3] = __net_pa[4] = 0;
        __net_pa[5] = token(a);
    }
    return 0;
}

/* (net_sock.s45's, when __net_pa's address is a token) a sockaddr_in6 of
   __net_pa's port and the token's address, cut to *len bytes; *len 28 */
__fastcall__ void __net6_fill_addr(struct sockaddr_in6 *sa, socklen_t *len) {
    struct sockaddr_in6 s;
    const unsigned char *a = addr_of(__net_pa + 2);
    socklen_t n = *len;
    memset(&s, 0, sizeof s);
    s.sin6_family = AF_INET6;
    memcpy(&s.sin6_port, __net_pa, 2);
    if (a) memcpy(s.sin6_addr.s6_addr, a, 16);
    if (n > sizeof s) n = sizeof s;
    memcpy(sa, &s, n);
    *len = sizeof s;
}
