/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* lcm.c — Least common multiple for cc45 / MEGA65 */

__fastcall__ int abs(int value);
int gcd(int a, int b);

int lcm(int a, int b) {
    if (a == 0 || b == 0) return 0;
    int g = gcd(a, b);
    int result = a / g * b;
    return abs(result);
}
