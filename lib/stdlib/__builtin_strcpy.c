/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
#include <string.h>
char *__builtin_strcpy(char *restrict dest, const char *restrict src) {
    return strcpy(dest, src);
}
