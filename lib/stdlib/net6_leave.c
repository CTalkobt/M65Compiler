/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_leave.c — <net.h>'s net_leave6 (#889 step 7): a group left
 *
 * The group dropped from net6_join.c's, and an MLDv2 report saying so (a
 * CHANGE_TO_INCLUDE record with no sources) to ff02::16. 0, or -1 EINVAL
 * (not joined).
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>

extern unsigned char __net6_groups[4][16];
extern unsigned char __net6_ngroups;

static unsigned char lv_tx[14 + 40 + 8 + 8 + 20];

__fastcall__ signed int net_leave6(const struct in6_addr *group) {
    static const unsigned char hbh[8] = { NH_ICMP6, 0, 5, 2, 0, 0, 1, 0 };
    static const unsigned char mldv2[16] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x16 };
    unsigned char *m = lv_tx + 54;
    unsigned char i;
    for (i = 0; i < __net6_ngroups; ++i)
        if (!memcmp(__net6_groups[i], group->s6_addr, 16)) break;
    if (i == __net6_ngroups) {
        errno = EINVAL;
        return -1;
    }
    --__net6_ngroups;
    memmove(__net6_groups[i], __net6_groups[i + 1], (unsigned int)(__net6_ngroups - i) * 16);
    memcpy(m, hbh, 8);
    memset(m + 8, 0, 12);
    m[8] = 143;
    m[15] = 1;
    m[16] = 3;                                   /* CHANGE_TO_INCLUDE, no sources: left */
    memcpy(m + 20, group->s6_addr, 16);
    if (__net6_fill(lv_tx, mldv2, NH_HOPOPT, 36)) __net6_xmit(lv_tx, 36, 0);
    return 0;
}
