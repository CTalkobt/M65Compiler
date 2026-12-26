/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_join.c — <net.h>'s net_join6 (#889 step 7): IPv6 multicast groups
 *
 * The host's groups, up to 4 (not a socket's). A datagram for a joined
 * group (its MAC 33:33 and the group's last 32 bits; the controller takes
 * multicast while IPv6 is on) is taken as one for us: the UDP socket bound
 * to its port gets it. Joining reports the groups to the routers and
 * switches (MLDv2, RFC 3810: net6_nd.c's report, which asks
 * __net6_mc_records for these), as does each MLD query. Sending to a
 * group needs no joining. 0, or -1 with errno EINVAL (not a multicast
 * address), ENOMEM (4 joined); joining a group again is 0.
 */

#include "net6_int.h"
#include <errno.h>
#include <string.h>

unsigned char __net6_groups[4][16];
unsigned char __net6_ngroups;

/* (net6_core.c's) a group joined */
__fastcall__ unsigned char __net6_mc_member(const unsigned char *group) {
    unsigned char i;
    for (i = 0; i < __net6_ngroups; ++i)
        if (!memcmp(__net6_groups[i], group, 16)) return 1;
    return 0;
}

/* (net6_nd.c's report) a record for each group at r: their count */
__fastcall__ unsigned char __net6_mc_records(unsigned char *r) {
    unsigned char i;
    for (i = 0; i < __net6_ngroups; ++i) {
        r[0] = 4;                                /* CHANGE_TO_EXCLUDE, no sources: joined */
        r[1] = r[2] = r[3] = 0;
        memcpy(r + 4, __net6_groups[i], 16);
        r += 20;
    }
    return __net6_ngroups;
}

__fastcall__ signed int net_join6(const struct in6_addr *group) {
    if (!IN6_IS_ADDR_MULTICAST(group)) {
        errno = EINVAL;
        return -1;
    }
    if (__net6_mc_member(group->s6_addr)) return 0;
    if (__net6_ngroups == 4) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(__net6_groups[__net6_ngroups++], group->s6_addr, 16);
    __net6_mld_report();
    return 0;
}
