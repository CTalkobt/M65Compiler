/* test_f32cpz_xemu.c — float copies with a base-page side as calls (#1003)
 *
 * A file with enough float copies between the base page and __float_a /
 * __float_b / memory (or within the base page) calls f32cpz.s45's helpers
 * for them, the base-page side one byte after the jsr (ca45 .bpbyte).
 * 1-4: float code whose copies become those calls (results checked);
 * 5-11: each of the seven helpers called by hand on known bytes (forms());
 * 12: Y and Z kept across a call.
 * Each check writes its number at $C0C0 + i; $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B 0C AA
 */

#include <string.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

typedef float real;
real ax[8] = { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0 };
real bx[8];
real g = 3.0;
volatile real one = 1.0;

real f(real x) { return x + one; }
real dist(unsigned char i, unsigned char k) {
    real dx = ax[i] - bx[k], dy = ax[i + 1] - bx[k + 1], dz = ax[i + 2] - bx[k + 2];
    return dx * dx + dy * dy + dz * dz;
}
real poly(real x, real y) {
    return f(x * y + (real)2.0) * f(x - y) + f(x / y) * (x + y);
}
real mix(real a, real b, real c) {
    real s = a * b, t = b * c, u = a * c;
    real v = s + t + u;
    g = v;
    return (s - t) * (u - v) + g * (a + b + c);
}
real chain(real a) {
    real x1 = a + one, x2 = x1 * a, x3 = x2 - x1, x4 = x3 * x3;
    return x4 + x3 + x2 + x1;
}

/* the helpers by hand: base-page bytes $40-$49 (saved and restored) */
unsigned char p1[5] = { 0x11, 0x12, 0x13, 0x14, 0x15 };
unsigned char p2[5] = { 0x21, 0x22, 0x23, 0x24, 0x25 };
unsigned char p3[5] = { 0x31, 0x32, 0x33, 0x34, 0x35 };
unsigned char out[30];
unsigned char sav[10];
__fastcall__ void forms(void);
asm("    .extern __f32ldaz\n    .extern __f32ldbz\n    .extern __f32staz\n    .extern __f32stbz\n"
    "    .extern __f32cpzz\n    .extern __f32cpwz\n    .extern __f32cpzw\n"
    "    .extern __float_a\n    .extern __float_b\n"
    "proc _forms\n"
    "    .func_flags zp_call\n"
    "    .reg_clobbers A, X, Y, Z\n"
    "    .flag_clobbers C, N, Z, V\n"
    "    ldx #9\n"
    "@sv: lda $40,x\n    sta _sav,x\n    dex\n    bpl @sv\n"
    /* p1 -> $40 (cpwz); $40 -> __float_a (ldaz) -> out[0] */
    "    jsr __f32cpwz\n    .word _p1\n    .bpbyte $40, 5\n"
    "    jsr __f32ldaz\n    .bpbyte $40, 5\n"
    "    ldx #4\n@o0: lda __float_a,x\n    sta _out,x\n    dex\n    bpl @o0\n"
    /* $40 -> $45 (cpzz) -> out[5] (cpzw) */
    "    jsr __f32cpzz\n    .bpbyte $40, 5\n    .bpbyte $45, 5\n"
    "    jsr __f32cpzw\n    .bpbyte $45, 5\n    .word _out+5\n"
    /* $45 -> __float_b (ldbz) -> out[10] */
    "    jsr __f32ldbz\n    .bpbyte $45, 5\n"
    "    ldx #4\n@o2: lda __float_b,x\n    sta _out+10,x\n    dex\n    bpl @o2\n"
    /* p2 -> __float_a -> $40 (staz) -> out[15] */
    "    ldx #4\n@a: lda _p2,x\n    sta __float_a,x\n    dex\n    bpl @a\n"
    "    jsr __f32staz\n    .bpbyte $40, 5\n"
    "    jsr __f32cpzw\n    .bpbyte $40, 5\n    .word _out+15\n"
    /* p3 -> __float_b -> $45 (stbz) -> out[20] */
    "    ldx #4\n@b: lda _p3,x\n    sta __float_b,x\n    dex\n    bpl @b\n"
    "    jsr __f32stbz\n    .bpbyte $45, 5\n"
    "    jsr __f32cpzw\n    .bpbyte $45, 5\n    .word _out+20\n"
    /* Y and Z kept */
    "    ldy #$5A\n    ldz #$A5\n"
    "    jsr __f32ldaz\n    .bpbyte $40, 5\n"
    "    sty _out+25\n    stz _out+26\n"
    "    ldx #9\n@rs: lda _sav,x\n    sta $40,x\n    dex\n    bpl @rs\n"
    "    rts\n"
    "endproc\n");

int main(void) {
    bx[0] = 0.0; bx[1] = 0.0; bx[2] = 0.0;
    if (dist(0, 0) == (real)14.0) RESULT(0) = 0x01;       /* 1 + 4 + 9 */
    if (poly(3.0, 1.0) == (real)34.0) RESULT(1) = 0x02;   /* 6 * 3 + 4 * 4 */
    if (mix(1.0, 2.0, 3.0) == (real)98.0 && g == (real)11.0) RESULT(2) = 0x03;
    if (chain(2.0) == (real)21.0) RESULT(3) = 0x04;       /* 9 + 3 + 6 + 3 */

    forms();
    if (memcmp(out, p1, 5) == 0) RESULT(4) = 0x05;        /* cpwz, ldaz */
    if (memcmp(out + 5, p1, 5) == 0) RESULT(5) = 0x06;    /* cpzz, cpzw */
    if (memcmp(out + 10, p1, 5) == 0) RESULT(6) = 0x07;   /* ldbz */
    if (memcmp(out + 15, p2, 5) == 0) RESULT(7) = 0x08;   /* staz */
    if (memcmp(out + 20, p3, 5) == 0) RESULT(8) = 0x09;   /* stbz */
    if (out[25] == 0x5A) RESULT(9) = 0x0A;                /* Y kept */
    if (out[26] == 0xA5) RESULT(10) = 0x0B;               /* Z kept */
    /* the float code again after forms(): its base page given back */
    if (dist(1, 0) == (real)29.0) RESULT(11) = 0x0C;      /* 4 + 9 + 16 */
    RESULT(12) = 0xAA;
    return 0;
}
