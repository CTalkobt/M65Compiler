/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* strnlen.c — Length-limited string length */

#include <stddef.h>

size_t strnlen(const char *s, size_t maxlen) {
    int len = 0;
    while (len < maxlen && s[len]) {
        len++;
    }
    return len;
}
