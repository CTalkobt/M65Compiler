/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* atol.c — Convert string to long integer */

#include <stdlib.h>

long atol(char *s) {
    return strtol(s, (char **)0, 10);
}
