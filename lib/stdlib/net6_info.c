/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_info.c — <net.h>'s net_info6 (#889 step 2): the IPv6 configuration */

#include "net6_int.h"

__fastcall__ const net6_info_t *net_info6(void) {
    return &__net6_cfg;
}
