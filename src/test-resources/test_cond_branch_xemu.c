/* test_cond_branch_xemu.c — loop conditions with && and || branched on
 * directly (#1131): for and do-while, as while and if were, keeping C's
 * order (the right-hand side runs only when the left does not decide)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 for (n = k; n && !(f() & 1); n--): times round, f's calls
 *   +1 for (...; a || b; ...): times round, the right side's calls
 *   +2 do { } while (n-- && f()): times round, f's calls
 *   +3 for (...; !(a && b); ...)
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned char calls, stopAt;
unsigned char f(void) { calls++; return calls == stopAt; }   /* odd (1) at the stopAt-th call */
unsigned char t(unsigned char v) { calls++; return v; }

int main(void) {
    unsigned char n, k, a;

    /* +0: 10 times round without a stop; stopped at f's 4th call */
    calls = 0; stopAt = 0; k = 0;
    for (n = 10; n && !(f() & 1); n--) k++;
    a = k == 10 && calls == 10 && n == 0;
    calls = 0; stopAt = 4; k = 0;
    for (n = 10; n && !(f() & 1); n--) k++;
    OUT[0] = a && k == 3 && calls == 4 && n == 7;

    /* +1: a || t(..): the right side only while n >= 3 fails */
    calls = 0; k = 0;
    for (n = 6; n >= 3 || t(n == 2); n--) k++;   /* 6,5,4,3 by the left; 2 by the right; 1 stops */
    OUT[1] = k == 5 && calls == 2 && n == 1;

    /* +2: n-- && f(): f not called once n is 0 */
    calls = 0; stopAt = 0; k = 0; n = 3;
    do k++; while (n-- && !f());
    a = k == 4 && calls == 3 && n == 255;
    calls = 0; stopAt = 2; k = 0; n = 9;
    do k++; while (n-- && !f());
    OUT[2] = a && k == 2 && calls == 2 && n == 7;

    /* +3: !(n < 5 && t(1)): stops at n == 4, t called once */
    calls = 0; k = 0;
    for (n = 8; !(n < 5 && t(1)); n--) k++;
    OUT[3] = k == 4 && calls == 1 && n == 4;

    OUT[4] = 0xAA;
    return 0;
}
