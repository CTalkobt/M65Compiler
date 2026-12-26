/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_slaac.c — <net.h>'s net_slaac (#889 step 2; RFC 4862): IPv6 set up
 * from the router's advertisement
 *
 * Our link-local address (fe80:: and the interface identifier made from
 * the MAC, modified EUI-64) after duplicate address detection; router
 * solicitations to ff02::2 (3, 4 s apart: RFC 4861's) until a router
 * advertises (net6_ra.c): its prefix and our identifier our global address
 * (after duplicate address detection too), the router our gateway, its
 * DNS server and MTU. 0 (the global address may be :: when the router
 * offered no prefix: the link-local one alone), -1 with errno EADDRINUSE
 * (an address is another host's), ETIMEDOUT (no router answered: the
 * link-local address is kept).
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>
#include <time.h>

extern unsigned char __net6_ra_seen, __net6_ra_pfx, __net6_ra_prefix[8];
static const unsigned char allrouters[16] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x02 };

__fastcall__ signed int net_slaac(void) {
    unsigned char a[16];
    unsigned char *m = __net_tx + 54;
    unsigned char tries;
    clock_t t;

    __net6_enable();
    memset(a, 0, 16);
    a[0] = 0xFE;
    a[1] = 0x80;
    __net6_eui64(a);
    if (memcmp(a, &__net6_cfg.ll, 16)) {
        memset(&__net6_cfg.ll, 0, 16);
        if (__net6_dad(a)) return -1;
        memcpy(&__net6_cfg.ll, a, 16);
    }
    __net6_ra_seen = __net6_ra_pfx = 0;
    for (tries = 0; tries < 3 && !__net6_ra_seen; ++tries) {
        memset(m, 0, 16);                    /* a router solicitation, our MAC in it */
        m[0] = 133;
        m[8] = 1;
        m[9] = 1;
        memcpy(m + 10, __net_cfg + 16, 6);
        __net6_out(__net_tx, allrouters, NH_ICMP6, 16, 0);
        t = clock();
        while (!__net6_ra_seen && clock() - t < 4 * CLOCKS_PER_SEC) net_poll();
    }
    if (!__net6_ra_seen) {
        errno = ETIMEDOUT;
        return -1;
    }
    if (__net6_ra_pfx) {
        memcpy(a, __net6_ra_prefix, 8);
        if (memcmp(a, &__net6_cfg.addr, 16)) {
            memset(&__net6_cfg.addr, 0, 16);
            if (__net6_dad(a)) return -1;
            memcpy(&__net6_cfg.addr, a, 16);
            __net6_cfg.prefix_len = 64;
            __net6_mld_report();
        }
    }
    return 0;
}
