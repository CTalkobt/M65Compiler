/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* strspn.c — Length of initial segment matching accept characters */

#include <stddef.h>

size_t strspn(const char *s, const char *accept) {
    int count = 0;
    const char *a;
    int found;
    while (*s) {
        found = 0;
        a = accept;
        while (*a) {
            if (*s == *a) { found = 1; break; }
            a++;
        }
        if (!found) return count;
        count++;
        s++;
    }
    return count;
}
