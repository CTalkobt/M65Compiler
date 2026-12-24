/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* memchr.c — Find byte in memory for cc45 / MEGA65 */

#include <stddef.h>

void *memchr(const void *s, int c, size_t n) {
    const char *p = (const char *)s;
    char uc = (char)c;
    int i;
    for (i = 0; i < n; i++) {
        if (p[i] == uc)
            return (void *)(p + i);
    }
    return (void *)0;
}
