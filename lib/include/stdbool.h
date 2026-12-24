/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* stdbool.h — Boolean type support (C99)
 *
 * Provides standard boolean type and constants.
 * In C99, _Bool is a built-in keyword, and this header provides
 * the user-friendly names bool, true, and false (keywords in C23 and cc45).
 */

#pragma once

/* ============================================================================
 * BOOLEAN TYPE AND CONSTANTS
 * ============================================================================ */

/* bool, true and false are cc45 keywords (C23, #799): bool is _Bool, true
 * and false are (_Bool)1 and (_Bool)0, and 1 and 0 in #if. The macros name
 * the keywords themselves, so they give the same results (and #ifdef bool
 * still finds them); a program's own definitions come first. */
#ifndef bool
#define bool            bool
#endif
#ifndef true
#define true            true
#endif
#ifndef false
#define false           false
#endif

/* Indicates that bool, true, false are defined */
#define __bool_true_false_are_defined   1
