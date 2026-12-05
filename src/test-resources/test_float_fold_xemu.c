/* test_float_fold_xemu.c — float constant expressions folded (#1002)
 *
 * + - * / and the comparisons of two constants (one a float, an integer one
 * converted), a cast of the result to a float or an integer type and a
 * negated float constant are computed by the compiler: (real)(1.0 / 4096.0)
 * is one constant, not __float_div at run time (test_compiler.sh checks the
 * calls); here the values.
 * Each check writes its number at $C0C0 + i; $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
#define TICKS_PER_DAY 1440

typedef float real;
volatile real s = 8192.0;
real day = (real)(1.0 / TICKS_PER_DAY);          /* a static initializer too */

int main(void) {
    real a = s * (real)(1.0 / 4096.0);
    real b = s * (real)(1.0 / 16);
    real c = s * -(2.0 * 3 + 1);
    signed int n = (signed int)(-7.5 * 2);
    unsigned int u = (unsigned int)(225.0 / 32.0 * 1000);
    unsigned char lt = 1.5 < 2, eq = (1.0 / 4) == 0.25;
    if (a == 2.0) RESULT(0) = 0x01;
    if (b == 512.0) RESULT(1) = 0x02;
    if (c == -57344.0) RESULT(2) = 0x03;
    if (n == -15) RESULT(3) = 0x04;
    if (u == 7031) RESULT(4) = 0x05;                 /* 7031.25 truncated */
    if (lt == 1 && eq == 1) RESULT(5) = 0x06;
    if (day * (real)TICKS_PER_DAY > (real)0.9999 && day * (real)TICKS_PER_DAY < (real)1.0001) RESULT(6) = 0x07;
    RESULT(7) = 0xAA;
    return 0;
}
