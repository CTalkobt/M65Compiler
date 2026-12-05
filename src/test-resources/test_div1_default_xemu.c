/* test_div1_default_xemu.c — 32-bit / and % by 1 without -fdiv1-fix, the
 * default (#795). The MEGA65's hardware divider gives one less than the
 * quotient for a divisor of 1 and a dividend over $88000000 (a known issue
 * of the core, mega65-core #987; xemu models it). cc45 reads the dividend
 * for a constant divisor of 1; a divisor of 1 known only at run time is the
 * divider's, unless the program is built with -fdiv1-fix
 * (test_divmod_sweep_xemu.c checks that).
 *
 * Results at $C0C0 (01 = pass):
 *   [0] constant divisor 1, unsigned: $FFFFFFFF / 1, % 1, and $88000001
 *   [1] constant divisor 1, signed: -2^31 / 1 and % 1
 *   [2] a run-time divisor of 1 with dividends up to $87FFFFFF: exact
 *   [3] other run-time divisors with large dividends: exact
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static volatile unsigned long one = 1, two = 2, three = 3;
static volatile unsigned long big = 0xFFFFFFFFUL, mid = 0x88000001UL;
static volatile signed long smin = (-2147483647L - 1);

int main(void) {
    unsigned long b = big, m = mid;
    signed long s = smin;
    static const unsigned long low[] = { 0, 1, 255, 65535, 0x12345678UL, 0x7FFFFFFFUL, 0x87FFFFFFUL };
    unsigned char i, ok;

    OUT[0] = b / 1 == 0xFFFFFFFFUL && b % 1 == 0 && m / 1 == 0x88000001UL && m % 1 == 0;
    OUT[1] = s / 1 == (-2147483647L - 1) && s % 1 == 0;
    ok = 1;
    for (i = 0; i < sizeof low / sizeof low[0]; i++) {
        volatile unsigned long v = low[i];
        if (v / one != low[i] || v % one != 0) ok = 0;
    }
    OUT[2] = ok;
    OUT[3] = big / two == 0x7FFFFFFFUL && big % two == 1 && big / three == 0x55555555UL && big % three == 0;
    OUT[4] = 0xAA;
    return 0;
}
