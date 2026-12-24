/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
int __builtin_abs(int x) {
    return x < 0 ? -x : x;
}
