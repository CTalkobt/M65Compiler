/* test_yindex_2d_xemu.c — an element of a 2D array reached through a
 * pointer, (*p)[j][i] by two byte for-loop counters, as Y = j * row + i *
 * size / lda (p),y where the loops' bounds keep the access within (p),255;
 * a row address hoisted before the inner loop (a temporary) as the base of
 * (p),y (#1338)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a 4 x 4 byte state through a pointer: each byte replaced by a table's
 *      (AES's SubBytes), read and written as (*s)[j][i]
 *   +1 a 4 x 8 array of u16 through a pointer: written, read back, summed
 *   +2 a 16 x 16 byte array through a pointer: the last byte at (p),255
 *   +3 a 17 x 16 byte array (272 bytes): too large to fold, the same values
 *      by the address computed in 16 bits
 *   +4 (*s)[i][j] ^= k[i * 4 + j]: the row (*s)[i] hoisted before the j
 *      loop (AES's AddRoundKey)
 *   +5 an 8 x 16 array of u16 (256 bytes): the last byte at (p),255
 *   +6 a loop counter starting at 1 and one whose bound is a <=
 *   +7 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef unsigned int u16;

typedef u8 st4[4][4];
typedef u16 w48[4][8];
typedef u8 b16[16][16];
typedef u8 b17[17][16];
typedef u16 w816[8][16];

st4 S;
w48 W;
b16 B;
b17 C;
w816 V;
u8 tab[256];
u8 key[16];

void sub_bytes(st4 *s) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            (*s)[j][i] = tab[(*s)[j][i]];
}

void fill_w(w48 *w) {
    u8 j, i;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 8; i++)
            (*w)[j][i] = j * 1000u + i * 7u + 3u;
}

u16 sum_w(w48 *w) {
    u8 j, i;
    u16 s = 0;
    for (j = 0; j < 4; j++)
        for (i = 0; i < 8; i++)
            s += (*w)[j][i];
    return s;
}

void fill_b(b16 *b) {
    u8 j, i;
    for (j = 0; j < 16; j++)
        for (i = 0; i < 16; i++)
            (*b)[j][i] = (u8)(j * 16 + i) ^ 0x3C;
}

void fill_c(b17 *c) {
    u8 j, i;
    for (j = 0; j < 17; j++)
        for (i = 0; i < 16; i++)
            (*c)[j][i] = (u8)(j * 16 + i) ^ 0xC3;
}

void add_key(st4 *s, const u8 *k) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            (*s)[i][j] ^= k[i * 4 + j];
}

void fill_v(w816 *v) {
    u8 j, i;
    for (j = 0; j < 8; j++)
        for (i = 0; i < 16; i++)
            (*v)[j][i] = 0x8000u ^ (j * 256u + i);
}

void odd_loops(st4 *s) {
    u8 j, i;
    for (j = 1; j <= 3; j++)
        for (i = 0; i <= 3; i++)
            (*s)[j][i] += j + i;
}

int main(void) {
    volatile u8 vj, vi;
    u8 ok;
    u16 n;
    const u8 *f;

    for (n = 0; n < 256; n++) tab[n] = (u8)n ^ 0x5A;
    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++) S[vj][vi] = vj * 16 + vi;
    sub_bytes(&S);
    ok = 1;
    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++)
            if (S[vj][vi] != (u8)((vj * 16 + vi) ^ 0x5A)) ok = 0;
    OUT[0] = ok;

    fill_w(&W);
    ok = W[3][7] == 3052u && W[0][0] == 3u && W[2][5] == 2038u;
    /* sum: 8 * (0+1000+2000+3000) + 4 * 7 * (0+...+7) + 32 * 3 */
    OUT[1] = ok && sum_w(&W) == 48000u + 784u + 96u;

    fill_b(&B);
    f = &B[0][0];
    ok = 1;
    for (n = 0; n < 256; n++) if (f[n] != ((u8)n ^ 0x3C)) ok = 0;
    OUT[2] = ok;

    fill_c(&C);
    f = &C[0][0];
    ok = 1;
    for (n = 0; n < 272; n++) if (f[n] != ((u8)n ^ 0xC3)) ok = 0;
    OUT[3] = ok;

    for (vj = 0; vj < 16; vj++) key[vj] = vj * 17;
    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++) S[vj][vi] = 0xF0 | vi;
    add_key(&S, key);
    ok = 1;
    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++)
            if (S[vj][vi] != (u8)((0xF0 | vi) ^ ((vj * 4 + vi) * 17))) ok = 0;
    OUT[4] = ok;

    fill_v(&V);
    ok = 1;
    for (vj = 0; vj < 8; vj++)
        for (vi = 0; vi < 16; vi++)
            if (V[vj][vi] != (0x8000u ^ (vj * 256u + vi))) ok = 0;
    OUT[5] = ok;

    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++) S[vj][vi] = 100;
    odd_loops(&S);
    ok = 1;
    for (vj = 0; vj < 4; vj++)
        for (vi = 0; vi < 4; vi++)
            if (S[vj][vi] != (u8)(vj ? 100 + vj + vi : 100)) ok = 0;
    OUT[6] = ok;

    OUT[7] = 0xAA;
    return 0;
}
