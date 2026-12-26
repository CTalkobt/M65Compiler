/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_config.c — <net.h>'s net_config6 (#889 step 2): a fixed IPv6 address
 *
 * Our link-local address made from the MAC (as net_slaac's) when there is
 * none yet, and addr (NULL or :: none) with its prefix length, each after
 * duplicate address detection; gw (the router, best its link-local
 * address) and dns (NULL: none). 0, or -1 EADDRINUSE (the address is
 * another host's: not taken).
 */

#include "net6_int.h"
#include <string.h>

__fastcall__ signed int net_config6(const struct in6_addr *addr, unsigned char prefix_len,
                                    const struct in6_addr *gw, const struct in6_addr *dns) {
    unsigned char a[16];
    __net6_enable();
    if (IN6_IS_ADDR_UNSPECIFIED(&__net6_cfg.ll)) {
        memset(a, 0, 16);
        a[0] = 0xFE;
        a[1] = 0x80;
        __net6_eui64(a);
        if (__net6_dad(a)) return -1;
        memcpy(&__net6_cfg.ll, a, 16);
    }
    memset(&__net6_cfg.addr, 0, 16);
    __net6_cfg.prefix_len = 0;
    if (addr && !IN6_IS_ADDR_UNSPECIFIED(addr)) {
        if (__net6_dad(addr->s6_addr)) return -1;
        __net6_cfg.addr = *addr;
        __net6_cfg.prefix_len = prefix_len;
    }
    if (gw) __net6_cfg.gw = *gw;
    else memset(&__net6_cfg.gw, 0, 16);
    if (dns) __net6_cfg.dns = *dns;
    else memset(&__net6_cfg.dns, 0, 16);
    __net6_mld_report();
    return 0;
}
