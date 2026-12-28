/* test_matmul_size_xemu.c — matmul's size: an element of a row reached
 * through a pointer, by a for-loop counter, as Y = k * size / lda (p),y
 * (the loop's bound keeping the last byte within (p),255); a loop's
 * preheader reading the counter just set to a constant (&B[0][j] with no
 * multiply); a long built from bytes and taken apart again, each byte read
 * itself; a byte value stored once later computed at the store
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a 20 x 20 matrix multiply (u16), its checksum
 *   +1 u8 and u16 rows through pointers, the counter up to the largest
 *      value that keeps (p),y within 255 (k < 128 of u16, k < 255 of u8),
 *      read, written and an element at an offset (p[k + 1])
 *   +2 a counter whose bound is too large to fold (k < 200 of u16): the
 *      same values, by the address computed in 16 bits
 *   +3 an inner loop starting at 0 and one at 3 (the start pointer's
 *      constant), a loop whose start the outer loop changes
 *   +4 a long built from four bytes (and one with a byte left out, 0),
 *      its bytes read back; one also read whole after (the store kept)
 *   +5 ~a ... ~d computed, stored later in another order
 *   +6 a byte's digits written through a pointer (v / 100, v %= 100: a
 *      16-bit division by a byte divisor, its high byte 0 whatever the
 *      base page holds after it)
 *   +7 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef unsigned int u16;
typedef unsigned long u32;

#define N 20
u16 A[N][N], B[N][N], C[N][N];
u16 W[2][130];
u8 Bt[2][256];
u16 Z[3][200];
volatile u16 seed = 20;
volatile u8 vb[4] = {0x12, 0x34, 0x56, 0x78};
volatile u8 out8[8];

static u16 matmul(void) {
    u8 i, j, k; u16 s; u16 sum = 0;
    for (i = 0; i < N; i++) for (j = 0; j < N; j++) { A[i][j] = i + j + seed; B[i][j] = i * 3 + j; }
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++) {
            s = 0;
            for (k = 0; k < N; k++) s += A[i][k] * B[k][j];
            C[i][j] = s;
        }
    for (i = 0; i < N; i++) for (j = 0; j < N; j++) sum += C[i][j] ^ j;
    return sum;
}

static u16 matmulRef(void) {
    /* the same with int indexes: no byte counter to fold */
    unsigned int i, j, k; u16 s; u16 sum = 0;
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++) {
            s = 0;
            for (k = 0; k < N; k++) s += (u16)(i + k + seed) * (u16)(k * 3 + j);
            sum += s ^ j;
        }
    return sum;
}

static u8 rows(void) {
    u8 r, k; u16 t = 0; u16 *p; u8 *q; u8 ok = 1;
    for (r = 0; r < 2; r++) {
        p = W[r];
        for (k = 0; k < 128; k++) p[k] = k * 5u + r;
        for (k = 0; k < 128; k++) t += p[k];
        for (k = 0; k < 128; k++) p[k + 1] = p[k + 1] + 1;   /* offset 2: last byte 255 */
    }
    /* sum of k*5+r for k < 128, r = 0, 1: 2 * 5 * 8128 + 128 */
    ok &= t == 2u * 5u * 8128u + 128u;
    ok &= W[0][0] == 0 && W[0][1] == 6 && W[0][128] == 1 && W[1][127] == 5u * 127u + 1u + 1u;
    for (r = 0; r < 2; r++) {
        q = Bt[r];
        for (k = 0; k < 255; k++) q[k] = (u8)(k ^ r);
    }
    ok &= Bt[0][254] == 254 && Bt[1][254] == 255 && Bt[1][0] == 1 && Bt[0][255] == 0;
    return ok;
}

static u8 wide(void) {
    u8 r, k; u16 *p; u16 t = 0;
    for (r = 0; r < 3; r++) {
        p = Z[r];
        for (k = 0; k < 200; k++) p[k] = k + r;
        for (k = 0; k < 200; k++) t += p[k];
    }
    /* 3 * (0 + ... + 199) + 200 * (0 + 1 + 2) */
    return t == 3u * 19900u + 600u && Z[2][199] == 201 && Z[1][150] == 151;
}

static u8 starts(void) {
    u8 i, j, k; u16 s1 = 0, s2 = 0, s3 = 0;
    for (i = 0; i < N; i++) for (j = 0; j < N; j++) B[i][j] = i * 7 + j;
    for (j = 0; j < 5; j++) {
        for (k = 0; k < N; k++) s1 += B[k][j];
        for (k = 3; k < N; k++) s2 += B[k][j];
    }
    for (i = 0; i < 4; i++) {
        k = i;
        for (; k < 6; k++) s3 += B[k][i];
    }
    /* s1: sum over j<5, k<20 of 7k+j = 5*7*190 + 20*10; s2: k from 3: 5*7*(190-3) + 17*10
       s3: i<4, k=i..5 of 7k+i: i=0: 7*15 + 0; i=1: 7*15 + 5; i=2: 7*14 + 8; i=3: 7*12 + 9 */
    return s1 == 5u * 7u * 190u + 200u && s2 == 5u * 7u * 187u + 170u &&
           s3 == 105u + 110u + 106u + 93u;
}

static u8 bytes(void) {
    u8 a = vb[0], b = vb[1], c = vb[2], d = vb[3];
    u32 t, t2, t3;
    t = ((u32)(u8)~d << 24) | ((u32)(u8)~c << 16) | ((u32)(u8)~b << 8) | (u8)~a;
    out8[0] = (u8)t; out8[1] = (u8)(t >> 8); out8[2] = (u8)(t >> 16); out8[3] = (u8)(t >> 24);
    t2 = ((u32)d << 24) | ((u32)b << 8) | a;
    out8[4] = (u8)(t2 >> 16); out8[5] = (u8)(t2 >> 24);
    t3 = ((u32)c << 16) | a;
    out8[6] = (u8)(t3 >> 16);
    return out8[0] == 0xED && out8[1] == 0xCB && out8[2] == 0xA9 && out8[3] == 0x87 &&
           out8[4] == 0 && out8[5] == 0x78 && out8[6] == 0x56 && t3 == 0x00560012UL;
}

static u8 later(void) {
    u8 a = vb[0], b = vb[1], c = vb[2], d = vb[3];
    u8 na = ~a, nb = ~b, nc = (u8)(c ^ 0x0F), nd = (u8)(d + 3);
    vb[0] = 0;
    out8[0] = nd; out8[1] = nc; out8[2] = nb; out8[3] = na;
    vb[0] = 0x12;
    return out8[0] == 0x7B && out8[1] == 0x59 && out8[2] == 0xCB && out8[3] == 0xED;
}

static char *put_dec(char *p, unsigned char v) {
    if (v >= 100) { *p++ = '0' + v / 100; v %= 100; *p++ = '0' + v / 10; v %= 10; }
    else if (v >= 10) { *p++ = '0' + v / 10; v %= 10; }
    *p++ = '0' + v;
    return p;
}

static char digbuf[16];

static u8 digits(void) {
    char *p = put_dec(digbuf, 255);
    *p++ = '.';
    p = put_dec(p, 7);
    *p++ = '.';
    p = put_dec(p, 40);
    *p++ = '.';
    p = put_dec(p, 109);
    *p = 0;
    /* "255.7.40.109" */
    return p - digbuf == 12 && digbuf[0] == '2' && digbuf[1] == '5' && digbuf[2] == '5' && digbuf[4] == '7' &&
           digbuf[6] == '4' && digbuf[7] == '0' && digbuf[9] == '1' && digbuf[10] == '0' && digbuf[11] == '9';
}

int main(void) {
    OUT[0] = matmul() == matmulRef();
    OUT[1] = rows();
    OUT[2] = wide();
    OUT[3] = starts();
    OUT[4] = bytes();
    OUT[5] = later();
    OUT[6] = digits();
    OUT[7] = 0xAA;
    return 0;
}
