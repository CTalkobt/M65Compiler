/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
#include <string.h>
void *__builtin_memmove(void *dest, const void *src, unsigned int n) {
    return memmove(dest, src, n);
}
