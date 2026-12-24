/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
long __builtin_labs(long x) {
    return x < 0 ? -x : x;
}
