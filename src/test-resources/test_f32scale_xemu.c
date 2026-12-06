/* test_f32scale_xemu.c — a float times or divided by a power of two (#1011)
 *
 * x * 2^k, x / 2^k and 2^k * x (a constant power of two) adjust x's
 * exponent (__f32scale) instead of calling the ROM: the same bytes as the
 * ROM's result, zero kept, underflow 0, overflow the largest float (sign
 * kept), as __float_mul / __float_div give. The ROM's divide by a power of
 * two is exact; its multiply is not always (3.14159 * 0.5 comes out a unit
 * high in the last byte): a product is checked against the divide by the
 * reciprocal, which is exact.
 * 1-6: values against the ROM's divide (the divisor through a volatile, so
 * not a constant); 7: zero; 8: underflow; 9: overflow, both signs.
 * Each check writes its number at $C0C0 + i; $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */

#include <string.h>

#pragma cc45 signed_default

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

typedef float real;
volatile real v_2_23 = 8388608.0, v_2_31 = 2147483648.0, v_2_m16 = 1.0 / 65536.0, v_two = 2.0;
volatile real tiny = 1.0e-38, huge = 1.0e38;
volatile long lx = -1234567;
volatile real rx = 3.14159;

static int same(real a, real b) { return memcmp(&a, &b, 5) == 0; }

int main(void) {
    real x = (real)lx, y = rx, r, z;
    if (same(x / (real)8388608.0, x / v_2_23)) RESULT(0) = 0x01;          /* 2^23 */
    if (same(x * (real)(1.0 / 8388608.0), x / v_2_23)) RESULT(1) = 0x02;  /* * 2^-23 */
    if (same(y / (real)2147483648.0, y / v_2_31)) RESULT(2) = 0x03;       /* 2^31 */
    if (same((real)65536.0 * y, y / v_2_m16)) RESULT(3) = 0x04;           /* 2^16 * y */
    if (same(y * (real)0.5, y / v_two)) RESULT(4) = 0x05;
    if (same(x / (real)1.0, x)) RESULT(5) = 0x06;                         /* 2^0 */
    z = (real)0.0;
    z = z / (real)1024.0;
    if (z == (real)0.0) RESULT(6) = 0x07;
    r = tiny * (real)(1.0 / 1267650600228229401496703205376.0);   /* 2^-100: underflow */
    if (r == (real)0.0) RESULT(7) = 0x08;
    r = huge * (real)1267650600228229401496703205376.0;           /* 2^100: overflow */
    z = -huge * (real)1267650600228229401496703205376.0;
    if (r > (real)1.0e38 && z < (real)-1.0e38 && same(r, -z) && same(r, huge * huge)) RESULT(8) = 0x09;
    RESULT(9) = 0xAA;
    return 0;
}
