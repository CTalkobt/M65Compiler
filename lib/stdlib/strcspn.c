/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* strcspn.c — Length of initial segment not matching reject characters */

#include <stddef.h>

size_t strcspn(const char *s, const char *reject) {
    int count = 0;
    const char *r;
    while (*s) {
        r = reject;
        while (*r) {
            if (*s == *r) return count;
            r++;
        }
        count++;
        s++;
    }
    return count;
}
