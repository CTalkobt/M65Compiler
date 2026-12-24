/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* assert_fail.c — Runtime handler for the assert() macro
 *
 * Called by assert() when an assertion fails: prints the condition and
 * location, then halts execution.
 */
#include <stdio.h>

__fastcall__ void assert_fail_abort(void);

void assert_fail(const char *expr, const char *file, int line) {
    printf("Assertion failed: %s (file %s, line %d)\n", expr, file, line);
    assert_fail_abort();
}
