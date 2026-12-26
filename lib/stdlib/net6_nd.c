/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_nd.c — <net.h>'s IPv6 Neighbor Discovery (#889 step 2; RFC 4861,
 * RFC 4862's duplicate address detection, RFC 3810's MLDv2 reports)
 *
 * A neighbor cache of 4 (an address and its MAC), learnt from neighbor
 * advertisements, from the solicitations for us and the router's
 * advertisement (their link-layer address options); the oldest entry
 * replaced. A next hop not in it is asked for with a neighbor solicitation
 * to its solicited-node group (again after a second) while the sender
 * retries, as IPv4's ARP. Solicitations for one of our addresses (hop limit
 * 255) are answered with an advertisement (solicited, override, our MAC).
 * Duplicate address detection: a solicitation from :: for the address, then
 * a second of net_poll; an advertisement for it, or another host's
 * solicitation from :: for it, is a duplicate (EADDRINUSE). MLDv2: a report
 * of our solicited-node groups (and the groups net_join6 joined) to
 * ff02::16 when an address is taken and when a router asks.
 * ND's frames are built in a buffer of their own (__net_tx may hold a
 * datagram being sent).
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>
#include <time.h>

#define NN 4
static unsigned char nd_ip[NN][16];
static unsigned char nd_mac[NN][6];
static unsigned char nd_n, nd_next;
static unsigned char asked[16];
static clock_t asked_at;
static unsigned char nd_tx[14 + 40 + 8 + 8 + 20 * 7];   /* NS / NA, or an MLD report: 3 groups of ours, 4 joined */

__fastcall__ void __net6_eui64(unsigned char *a) {
    const unsigned char *m = __net_cfg + 16;
    a[8] = m[0] ^ 2;
    a[9] = m[1];
    a[10] = m[2];
    a[11] = 0xFF;
    a[12] = 0xFE;
    a[13] = m[3];
    a[14] = m[4];
    a[15] = m[5];
}

static unsigned char find(const unsigned char *ip) {
    unsigned char i;
    for (i = 0; i < nd_n; ++i)
        if (!memcmp(nd_ip[i], ip, 16)) return i;
    return 0xFF;
}

__fastcall__ void __net6_nd_learn(const unsigned char *ip, const unsigned char *mac) {
    unsigned char i = find(ip);
    if (ip[0] == 0xFF || IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)ip)) return;
    if (i == 0xFF) {
        if (nd_n < NN) i = nd_n++;
        else {
            i = nd_next;
            nd_next = (unsigned char)((nd_next + 1) & (NN - 1));
        }
        memcpy(nd_ip[i], ip, 16);
    }
    memcpy(nd_mac[i], mac, 6);
}

/* a solicitation for target: from :: without an option (DAD) or from us with our MAC */
__fastcall__ void __net6_nd_ns(const unsigned char *target) {
    unsigned char g[16];
    unsigned char *m = nd_tx + 54;
    unsigned int len = 24;
    memset(m, 0, 24);
    m[0] = 135;
    memcpy(m + 8, target, 16);
    if (!__net6_src_any) {
        m[24] = 1;
        m[25] = 1;
        memcpy(m + 26, __net_cfg + 16, 6);
        len = 32;
    }
    __net6_snm(g, target);
    if (__net6_fill(nd_tx, g, NH_ICMP6, len)) __net6_xmit(nd_tx, len, 0);   /* (not __net6_out: it calls us) */
}

__fastcall__ const unsigned char *__net6_nd_mac(const unsigned char *ip) {
    unsigned char i = find(ip);
    if (i != 0xFF) return nd_mac[i];
    if (memcmp(asked, ip, 16) || clock() - asked_at >= CLOCKS_PER_SEC) {
        memcpy(asked, ip, 16);
        asked_at = clock();
        __net6_nd_ns(ip);
    }
    return 0;
}

/* the link-layer address option of type t in a message's options, or 0 */
static const unsigned char *lla(const unsigned char *o, unsigned int n, unsigned char t) {
    unsigned int ol;
    while (n >= 8 && o[1]) {
        ol = (unsigned int)o[1] * 8;
        if (ol > n) break;
        if (o[0] == t) return o + 2;
        o += ol;
        n -= ol;
    }
    return 0;
}

__fastcall__ void __net6_nd_in(const unsigned char *ip6, const unsigned char *icmp, unsigned int len) {
    const unsigned char *target = icmp + 8, *src = ip6 + 8, *mac;
    unsigned char *m = nd_tx + 54;
    unsigned char mine, from_any;
    if (ip6[7] != 255 || icmp[1] || len < 24) return;
    mine = __net6_is_mine(target);
    if (icmp[0] == 136) {                            /* an advertisement */
        if (mine == 2) __net6_dup = 1;
        mac = lla(icmp + 24, len - 24, 2);
        if (!mac && !memcmp(src, target, 16)) mac = __net_rx + 6;
        if (mac) __net6_nd_learn(target, mac);
        return;
    }
    from_any = IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)src);
    if (mine == 2) {                                 /* another host's DAD for our tentative address */
        if (from_any) __net6_dup = 1;
        return;
    }
    if (mine != 1) return;
    mac = lla(icmp + 24, len - 24, 1);
    if (mac && !from_any) __net6_nd_learn(src, mac);
    memset(m, 0, 32);
    m[0] = 136;
    m[4] = from_any ? 0x20 : 0x60;                   /* override (and solicited) */
    memcpy(m + 8, target, 16);
    m[24] = 2;
    m[25] = 1;
    memcpy(m + 26, __net_cfg + 16, 6);
    if (from_any) __net6_out(nd_tx, __net6_allnodes, NH_ICMP6, 32, 0);
    else __net6_out(nd_tx, src, NH_ICMP6, 32, mac ? mac : __net_rx + 6);
}

/* MLDv2's report: one record (CHANGE_TO_EXCLUDE, no sources) for the group */
static unsigned char *record(unsigned char *r, const unsigned char *g) {
    r[0] = 4;
    r[1] = r[2] = r[3] = 0;
    memcpy(r + 4, g, 16);
    return r + 20;
}

__fastcall__ void __net6_mld_report(void) {
    static const unsigned char hbh[8] = { NH_ICMP6, 0, 5, 2, 0, 0, 1, 0 };   /* router alert (MLD), PadN */
    static const unsigned char mldv2[16] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x16 };
    unsigned char g[16], h[16];
    unsigned char *m = nd_tx + 54, *r = m + 16;
    const unsigned char *ll = (const unsigned char *)&__net6_cfg.ll;
    const unsigned char *ga = (const unsigned char *)&__net6_cfg.addr;
    unsigned char n = 0, k, any = IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)ll);
    memcpy(m, hbh, 8);
    memset(m + 8, 0, 8);
    m[8] = 143;
    __net6_snm(g, any ? __net6_tent : ll);
    r = record(r, g);
    ++n;
    if (!IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)ga)) {
        __net6_snm(h, ga);
        if (memcmp(g, h, 16)) { r = record(r, h); ++n; }
    }
    if (!any && !IN6_IS_ADDR_UNSPECIFIED((const struct in6_addr *)__net6_tent)) {
        __net6_snm(h, __net6_tent);
        if (memcmp(g, h, 16)) { r = record(r, h); ++n; }
    }
    k = __net6_mc_records(r);                    /* net_join6's groups (net6_join.c; weak: none) */
    n += k;
    r += (unsigned int)k * 20;
    m[15] = n;
    __net6_src_any = any;
    __net6_out(nd_tx, mldv2, NH_HOPOPT, (unsigned int)(r - m), 0);
    __net6_src_any = 0;
}

__fastcall__ signed char __net6_dad(const unsigned char *a) {
    clock_t t;
    memcpy(__net6_tent, a, 16);
    __net6_dup = 0;
    __net6_mld_report();
    __net6_src_any = 1;
    __net6_nd_ns(a);
    __net6_src_any = 0;
    t = clock();
    while (!__net6_dup && clock() - t < CLOCKS_PER_SEC) net_poll();
    memset(__net6_tent, 0, 16);
    if (!__net6_dup) return 0;
    errno = EADDRINUSE;
    return -1;
}
