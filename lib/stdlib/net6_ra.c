/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_ra.c — <net.h>'s IPv6 router advertisements (#889 step 2; RFC 4861
 * 6.3.4, RFC 4862, RFC 8106): linked by net_slaac
 *
 * An advertisement from a link-local address, hop limit 255, code 0: its
 * hop limit (when not 0) taken for what we send; the router as our gateway
 * while its lifetime is not 0 (dropped when it advertises 0); its MAC (the
 * source link-layer address option) into the neighbor cache; the link's
 * MTU (1280 up to the frame's); the first recursive DNS server (RDNSS);
 * and the first prefix with the autonomous flag, 64 bits long and valid,
 * not link-local, kept for net_slaac to make our global address of.
 * Lifetimes are not counted down: an address and a router stay until the
 * program configures again.
 */

#include "net6_int.h"
#include <string.h>

unsigned char __net6_ra_seen;          /* an advertisement came */
unsigned char __net6_ra_pfx;           /* __net6_ra_prefix holds a prefix */
unsigned char __net6_ra_prefix[8];

__fastcall__ void __net6_ra_in(const unsigned char *ip6, const unsigned char *icmp, unsigned int len) {
    const unsigned char *o = icmp + 16, *src = ip6 + 8;
    unsigned int n, ol, mtu;
    if (ip6[7] != 255 || icmp[1] || len < 16 || src[0] != 0xFE || (src[1] & 0xC0) != 0x80) return;
    if (icmp[4]) __net6_cfg.hop_limit = icmp[4];
    if (icmp[6] | icmp[7]) memcpy(&__net6_cfg.gw, src, 16);
    else if (!memcmp(&__net6_cfg.gw, src, 16)) memset(&__net6_cfg.gw, 0, 16);
    n = len - 16;
    while (n >= 8 && o[1]) {
        ol = (unsigned int)o[1] * 8;
        if (ol > n) break;
        if (o[0] == 1) {
            __net6_nd_learn(src, o + 2);
        } else if (o[0] == 3 && ol == 32) {
            if ((o[3] & 0x40) && o[2] == 64 && (o[4] | o[5] | o[6] | o[7]) && !(o[16] == 0xFE && (o[17] & 0xC0) == 0x80) &&
                !__net6_ra_pfx) {
                memcpy(__net6_ra_prefix, o + 16, 8);
                __net6_ra_pfx = 1;
            }
        } else if (o[0] == 5) {
            mtu = ((unsigned int)o[6] << 8) | o[7];
            if (!o[4] && !o[5] && mtu >= 1280 && mtu <= NET6_FRAME_MAX - 14) __net6_cfg.mtu = mtu;
        } else if (o[0] == 25 && ol >= 24 && IN6_IS_ADDR_UNSPECIFIED(&__net6_cfg.dns)) {
            memcpy(&__net6_cfg.dns, o + 8, 16);
        }
        o += ol;
        n -= ol;
    }
    __net6_ra_seen = 1;
}
