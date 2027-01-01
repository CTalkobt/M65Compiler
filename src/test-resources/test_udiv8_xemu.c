/* test_udiv8_xemu.c — 16-bit division with both operands below 256 (#1390)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] unsigned a / b and a % b below 256 (every b for every 7th a, every a for 10 b)
 *   [1] signed: -a / b, a / -b, -a % b for a few values (Dhrystone's 9 / 7)
 *   [2] a dividend or divisor of 256 or more (the 16-bit rounds)
 *   [3] q * b + r == a and r < b for every byte dividend by 251, 17 and 1 (division by 0
 *       is undefined: the C64 library gives $FFFF, the MEGA65's divider its last result)
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

volatile unsigned int va, vb;
volatile signed int sa, sb;   /* (plain int is unsigned without -fsigned-default) */

int main(void) {
    unsigned int a, b, q, r, rq, rr;
    unsigned char ok = 1, i;
    for (i = 0; i < 5; i++) OUT[i] = 0;

    /* every divisor for every 7th dividend, every dividend for 10 divisors;
       the reference a bit at a time */
    for (a = 0; a < 256 && ok; a++)
        for (b = 1; b < 256; b++) {
            unsigned char bit;
            if (a % 7 != 0 && b != 1 && b != 2 && b != 3 && b != 7 && b != 16 && b != 127 &&
                b != 128 && b != 129 && b != 200 && b != 255) continue;
            va = a; vb = b;
            q = va / vb; r = va % vb;
            rq = 0; rr = 0;
            for (bit = 8; bit--; ) {
                rr = (rr << 1) | ((a >> bit) & 1);
                rq <<= 1;
                if (rr >= b) { rr -= b; rq |= 1; }
            }
            if (q != rq || r != rr) { ok = 0; break; }
        }
    OUT[0] = ok;

    sa = 9; sb = 7;
    ok = sa / sb == 1 && sa % sb == 2;
    sa = -9; ok = ok && sa / sb == -1 && sa % sb == -2;
    sa = 9; sb = -7; ok = ok && sa / sb == -1 && sa % sb == 2;
    sa = -200; sb = -3; ok = ok && sa / sb == 66 && sa % sb == -2;
    sa = 255; sb = 255; ok = ok && sa / sb == 1 && sa % sb == 0;
    OUT[1] = ok;

    va = 60000u; vb = 7; ok = va / vb == 8571u && va % vb == 3;
    va = 200; vb = 300; ok = ok && va / vb == 0 && va % vb == 200;
    va = 65535u; vb = 256; ok = ok && va / vb == 255 && va % vb == 255;
    va = 1000; vb = 255; ok = ok && va / vb == 3 && va % vb == 235;
    OUT[2] = ok;

    ok = 1;
    for (a = 0; a < 256; a++) {
        va = a;
        vb = 251; q = va / vb; r = va % vb; if (q * 251u + r != a || r >= 251u) ok = 0;
        vb = 17;  q = va / vb; r = va % vb; if (q * 17u + r != a || r >= 17u) ok = 0;
        vb = 1;   q = va / vb; r = va % vb; if (q != a || r != 0) ok = 0;
    }
    OUT[3] = ok;

    OUT[4] = 0xAA;
    return 0;
}
