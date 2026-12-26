/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_core.c — <net.h>'s IPv6 core (#889 step 2): receiving and sending
 *
 * net_poll hands a frame with EtherType 86DD (for our MAC, broadcast or an
 * IPv6 multicast MAC, 33:33:...) to __net6_in. It is taken when it is
 * version 6, its payload length within the frame, its source not multicast
 * and its destination ours: our link-local or global address, all-nodes
 * (ff02::1), the solicited-node group of one of our addresses (or of the
 * one under duplicate address detection), or a group joined (net_join6:
 * __net6_mc_member). Hop-by-hop, routing (no segments left) and
 * destination options headers are passed over; a fragment is dropped (no
 * reassembly). ICMPv6 (its checksum right): echo requests to one of our
 * addresses answered; echo replies, and errors for what we sent (destination
 * unreachable, packet too big, time exceeded, parameter problem) by the
 * original's protocol, to the hooks (ICMPv6: net_ping6's; UDP, TCP: the
 * sockets'); Neighbor Discovery to net6_nd.c, router advertisements to
 * net6_ra.c (linked by net_slaac), MLD queries answered with a report.
 * UDP and TCP to their hooks (weak: net6_weak.s45).
 *
 * __net6_out sends what is at f + 54: the IPv6 header filled in (our
 * link-local address as the source for link-local and link-scope multicast
 * destinations, or while there is no global one; hop limit 255 for
 * Neighbor Discovery, 1 for MLD, else the router's or 64), the ICMPv6 / UDP
 * / TCP checksum made, and the MAC: the one given, a multicast group's
 * (33:33 and its last 32 bits), or the next hop's from Neighbor Discovery
 * (the destination on our link, else the router): 1 sent, 0 while ND asks
 * (an NS sent; send again after net_poll), -1 with errno EMSGSIZE,
 * EHOSTUNREACH (no address or no router), EAGAIN (the controller busy).
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>

net6_info_t __net6_cfg;
unsigned char __net6_on;
unsigned char __net6_tent[16];
unsigned char __net6_dup;
unsigned char __net6_src_any;
unsigned char __net6_hops;             /* the hop limit of what is sent next (0: the router's): net_ping6_hops */
/* __net6_allnodes (ff02::1): net6_weak.s45's, so that the core links the hooks' weak defaults */
static const unsigned char any16[16];

#define ZERO16(a) IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)(a))

__fastcall__ void __net6_snm(unsigned char *group, const unsigned char *a) {
    memset(group, 0, 16);
    group[0] = 0xFF;
    group[1] = 0x02;
    group[11] = 0x01;
    group[12] = 0xFF;
    group[13] = a[13];
    group[14] = a[14];
    group[15] = a[15];
}

__fastcall__ unsigned char __net6_is_mine(const unsigned char *a) {
    if (!ZERO16(&__net6_cfg.ll) && !memcmp(a, &__net6_cfg.ll, 16)) return 1;
    if (!ZERO16(&__net6_cfg.addr) && !memcmp(a, &__net6_cfg.addr, 16)) return 1;
    if (!ZERO16(__net6_tent) && !memcmp(a, __net6_tent, 16)) return 2;
    return 0;
}

/* d one of our solicited-node groups */
static unsigned char is_snm(const unsigned char *d, const unsigned char *a) {
    return !ZERO16(a) && d[13] == a[13] && d[14] == a[14] && d[15] == a[15];
}

static unsigned char take_dst(const unsigned char *d) {
    static const unsigned char snm_head[13] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01, 0xFF };
    if (d[0] != 0xFF) return __net6_is_mine(d) != 0;
    if (!memcmp(d, __net6_allnodes, 16)) return 1;
    if (!memcmp(d, snm_head, 13))
        return is_snm(d, (const unsigned char *)&__net6_cfg.ll) || is_snm(d, (const unsigned char *)&__net6_cfg.addr) ||
               is_snm(d, __net6_tent);
    return __net6_mc_member(d);
}

__fastcall__ void __net6_enable(void) {
    if (!__net6_cfg.hop_limit) __net6_cfg.hop_limit = 64;
    if (!__net6_cfg.mtu) __net6_cfg.mtu = NET6_FRAME_MAX - 14;
    __net6_on = 1;
    *(volatile unsigned char *)0xD6E5 |= 0x20;      /* the controller takes multicast frames */
}

/* an ICMPv6 message for us (its checksum checked) */
static void icmp_in(const unsigned char *ip, unsigned char *m, unsigned int len) {
    unsigned char t = m[0];
    if (len < 8) return;
    if (t == 128) {                                  /* echo request: answered, to a unicast address of ours */
        if (ip[24] == 0xFF || len + 54 > NET6_FRAME_MAX) return;
        memcpy(__net_tx + 54, m, len);
        __net_tx[54] = 129;
        __net6_out(__net_tx, ip + 8, NH_ICMP6, len, __net_rx + 6);
    } else if (t == 129) {
        __net6_icmp_reply(ip, m, len);
    } else if (t >= 1 && t <= 4) {                   /* an error for what we sent (the original's source ours): */
        if (len < 56 || __net6_is_mine(m + 16) != 1) return;   /* by the original's protocol */
        if (m[14] == NH_ICMP6) __net6_icmp_reply(ip, m, len);
        else __net6_icmp_sock(ip, m, len);
    } else if (t == 134) {
        __net6_ra_in(ip, m, len);
    } else if (t == 135 || t == 136) {
        __net6_nd_in(ip, m, len);
    } else if (t == 130) {                           /* an MLD query: our groups reported */
        __net6_mld_report();
    }
}

__fastcall__ void __net6_in(unsigned int len) {
    unsigned char *ip = __net_rx + 14, *p;
    unsigned int plen, hl;
    unsigned char nh;
    unsigned long s;
    if (!__net6_on || len < 54 || (ip[0] >> 4) != 6) return;
    plen = ((unsigned int)ip[4] << 8) | ip[5];
    if (plen > len - 54 || ip[8] == 0xFF || !take_dst(ip + 24)) return;
    nh = ip[6];
    p = ip + 40;
    while (nh == NH_HOPOPT || nh == NH_ROUTE || nh == NH_DSTOPT) {
        if (plen < 8) return;
        hl = ((unsigned int)p[1] + 1) * 8;
        if (hl > plen || (nh == NH_ROUTE && p[3])) return;   /* (a routing header with segments left: not ours to follow) */
        nh = p[0];
        p += hl;
        plen -= hl;
    }
    if (nh == NH_ICMP6) {
        s = __net_csum_add(ip + 8, 32, 0) + plen + NH_ICMP6;
        if (__net_csum(p, plen, s)) return;
        icmp_in(ip, p, plen);
    } else if (nh == NH_UDP) {
        __net6_udp_in(ip, p, plen);
    } else if (nh == NH_TCP) {
        __net6_tcp_in(ip, p, plen);
    }
}

/* dst on our link: link-local, or within our global address's prefix */
static unsigned char on_link(const unsigned char *dst) {
    const unsigned char *a = (const unsigned char *)&__net6_cfg.addr;
    unsigned char bits = __net6_cfg.prefix_len, i = 0;
    if (dst[0] == 0xFE && (dst[1] & 0xC0) == 0x80) return 1;
    if (ZERO16(a) || !bits) return 0;
    while (bits >= 8) {
        if (dst[i] != a[i]) return 0;
        ++i;
        bits -= 8;
    }
    return !bits || !((dst[i] ^ a[i]) & (unsigned char)(0xFF << (8 - bits)));
}

/* the IPv6 header for len bytes at f + 54 to dst, and the upper layer's
   checksum: 1, or 0 with errno (EMSGSIZE, EHOSTUNREACH: no address) */
__fastcall__ unsigned char __net6_fill(unsigned char *f, const unsigned char *dst, unsigned char nh, unsigned int len) {
    unsigned char *ip = f + 14, *u = f + 54;
    const unsigned char *src;
    unsigned char unh = nh, hops = __net6_hops ? __net6_hops : __net6_cfg.hop_limit, off = 0;
    unsigned int ul = len, c;
    unsigned long s;

    if (len + 54 > NET6_FRAME_MAX) {
        errno = EMSGSIZE;
        return 0;
    }
    if (nh == NH_HOPOPT) {                           /* MLD: a hop-by-hop header (router alert) first */
        unh = u[0];
        u += 8;
        ul -= 8;
        hops = 1;
    }
    if (unh == NH_ICMP6 && u[0] >= 133 && u[0] <= 137) hops = 255;
    if (__net6_src_any) src = any16;
    else if ((dst[0] == 0xFE && (dst[1] & 0xC0) == 0x80) || (dst[0] == 0xFF && (dst[1] & 15) <= 2) ||
             ZERO16(&__net6_cfg.addr))
        src = (const unsigned char *)&__net6_cfg.ll;
    else src = (const unsigned char *)&__net6_cfg.addr;
    if (src != any16 && ZERO16(src)) {
        errno = EHOSTUNREACH;
        return 0;
    }
    ip[0] = 0x60;
    ip[1] = ip[2] = ip[3] = 0;
    ip[4] = (unsigned char)(len >> 8);
    ip[5] = (unsigned char)len;
    ip[6] = nh;
    ip[7] = hops;
    memcpy(ip + 8, src, 16);
    memcpy(ip + 24, dst, 16);
    if (unh == NH_ICMP6) off = 2;
    else if (unh == NH_UDP) off = 6;
    else if (unh == NH_TCP) off = 16;
    if (off) {
        u[off] = u[off + 1] = 0;
        s = __net_csum_add(ip + 8, 32, 0) + ul + unh;
        c = __net_csum(u, ul, s);
        if (unh == NH_UDP && !c) c = 0xFFFF;
        u[off] = (unsigned char)(c >> 8);
        u[off + 1] = (unsigned char)c;
    }
    return 1;
}

/* the frame at f (its IPv6 header filled) sent to mac, or (NULL) to its
   multicast destination's MAC: 1, or -1 EAGAIN (the controller busy) */
__fastcall__ signed char __net6_xmit(unsigned char *f, unsigned int len, const unsigned char *mac) {
    if (mac) {
        memcpy(f, mac, 6);
    } else {
        f[0] = f[1] = 0x33;
        memcpy(f + 2, f + 50, 4);
    }
    memcpy(f + 6, __net_cfg + 16, 6);
    f[12] = 0x86;
    f[13] = 0xDD;
    len += 54;
    net_tap_tx(f, len);
    if (__net_drv_send(f, len)) return 1;
    errno = EAGAIN;
    return -1;
}

__fastcall__ signed char __net6_out(unsigned char *f, const unsigned char *dst, unsigned char nh,
                                    unsigned int len, const unsigned char *mac) {
    const unsigned char *hop;
    if (!__net6_fill(f, dst, nh, len)) return -1;
    if (!mac && dst[0] != 0xFF) {
        if (on_link(dst)) hop = dst;
        else if (!ZERO16(&__net6_cfg.gw)) hop = (const unsigned char *)&__net6_cfg.gw;
        else {
            errno = EHOSTUNREACH;
            return -1;
        }
        mac = __net6_nd_mac(hop);
        if (!mac) return 0;
    }
    return __net6_xmit(f, len, mac);
}
