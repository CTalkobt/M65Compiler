/* test_far_float_xemu.c — floats read and written through far pointers (#1010)
 *
 * A float element through a T __far * (as a __bank array's) whose place has
 * an address is copied by a loop (12-13 bytes, not five ldz / lda / sta),
 * and one used once by the next float operation is read straight into
 * __float_a / __float_b (the next element's address computed between).
 * 1: a * b of two elements (into __float_a and __float_b); 2: an element
 * stored to a variable; 3: one kept in a temporary and used twice; 4: an
 * element written from a variable and from a result; 5: p[c] (a constant
 * offset); 6: negated and converted to an integer; 7: in a function with a
 * stack frame (the bytes one by one); 8: a far pointer to bank 0.
 * (Arrays in bank 4 through pointers: a __bank array's data is loaded from
 * the program's overlay file, which a run without a disk does not have.)
 * Each check writes its number at $C0C0 + i; $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 AA
 */

#pragma cc45 signed_default

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

typedef float real;
#define fa_ ((real __far *)0x40000L)
#define fb_ ((real __far *)0x40100L)
real s, t, u;
real near_[4];

static unsigned char n_calls;
#pragma cc45 recurse
static real rec(unsigned char i) {              /* recursive: a stack frame */
    real x = fa_[i];
    n_calls++;
    if (i) x = x + rec(i - 1);
    return x;
}

int main(void) {
    unsigned char i;
    signed int k;
    real __far *p = fa_;
    real __far *q;
    for (i = 0; i < 16; i++) { fa_[i] = (real)i + (real)0.5; fb_[i] = (real)(i * 2); }

    i = 3;
    s = fa_[i] * fb_[i];                         /* 3.5 * 6 */
    if (s == (real)21.0) RESULT(0) = 0x01;
    t = fb_[i + 2];                              /* 10 */
    if (t == (real)10.0) RESULT(1) = 0x02;
    u = fa_[i];                                  /* 3.5, used twice */
    s = u * u + u;
    if (s == (real)15.75) RESULT(2) = 0x03;
    fa_[i + 1] = t;                              /* from a variable */
    fb_[i + 1] = t * (real)3.0 - (real)1.0;      /* from a result */
    if (fa_[4] == (real)10.0 && fb_[4] == (real)29.0) RESULT(3) = 0x04;
    if (p[5] + p[6] == (real)12.0) RESULT(4) = 0x05;   /* 5.5 + 6.5 */
    k = (signed int)-fa_[i + 4];                 /* -7.5 -> -7 */
    if (k == -7) RESULT(5) = 0x06;
    fa_[4] = (real)4.5;
    if (rec(3) == (real)(0.5 + 1.5 + 2.5 + 3.5) && n_calls == 4) RESULT(6) = 0x07;
    near_[2] = (real)-2.25;
    q = (real __far *)near_;
    q[1] = q[2] * (real)2.0;
    if (near_[1] == (real)-4.5 && q[1] == (real)-4.5) RESULT(7) = 0x08;
    RESULT(8) = 0xAA;
    return 0;
}
