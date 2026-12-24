/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
#include <string.h>
void *__builtin_memset(void *dest, int val, unsigned int n) {
    return memset(dest, val, n);
}
