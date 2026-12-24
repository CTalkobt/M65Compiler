/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* asctime.c — asctime and ctime (<time.h>): "Wed Jun 30 21:49:08 2026\n",
 * through strftime (stdlib_asm/strftime.s45; was in stdlib/rtc.c) */
#include <time.h>

static char __asc_buf[26];

char *asctime(struct tm *tm) {
    strftime(__asc_buf, sizeof __asc_buf, "%a %b %e %H:%M:%S %Y\n", tm);
    return __asc_buf;
}

char *ctime(time_t *timer) {
    return asctime(localtime(timer));
}
