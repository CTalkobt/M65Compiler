/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_addrs.c — <net.h>'s in6addr_any (::) and in6addr_loopback (::1) (#889):
 * data only, a member of their own */

#include <net.h>

const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;
