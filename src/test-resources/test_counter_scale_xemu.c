/* test_counter_scale_xemu.c — a byte for-loop counter times a power of
 * two, its test keeping the product a byte: the row's address by asl (an
 * addr_elem's stride, the code generator) and shl i8 for k << c (the IR),
 * AES's AddRoundKey; loops whose product passes 255 keep 16 bits (#1345)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 AES's AddRoundKey, (*state)[i][j] ^= key[round * 16 + i * 4 + j]
 *   +1 rows of 4 bytes: i < 64 (252 a byte), and i < 65 (256: not)
 *   +2 k << 3 as an index: k < 32 (248), and k < 40 (312: not)
 *   +3 a row of 2-byte elements: i < 128 (254), and i < 129 (258: not)
 *   +4 AES's xtime, (x << 1) ^ (((x >> 7) & 1) * 0x1b): asl / bcc / eor #$1b,
 *      every byte against a branch's result; and one whose x is used after
 *   +5 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef u8 state_t[4][4];

u8 key[240];
state_t st;
u8 flat[16];
u8 rows[65][4];
u8 big[320];
unsigned int words[129];
u8 xt_out[256];
volatile u8 vsink;

static u8 xtime(u8 x) { return (u8)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }
/* (other files may call it: x read again after the xtime) */
u8 xtime_keep(u8 x) { u8 t = xtime(x); vsink = x; return (u8)(t + x); }

void ark(u8 round, state_t *state, const u8 *rk) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j) (*state)[i][j] ^= rk[(round * 4 * 4) + (i * 4) + j];
}

/* (not inlined: other files may call them) */
unsigned int rowsum64(void) {
    unsigned int s = 0;
    u8 i;
    for (i = 0; i < 64; i++) s += rows[i][0] + rows[i][3];
    return s;
}
unsigned int rowsum65(void) {
    unsigned int s = 0;
    u8 i;
    for (i = 0; i < 65; i++) s += rows[i][0] + rows[i][3];
    return s;
}
unsigned int shl32(void) {
    unsigned int s = 0;
    u8 k;
    for (k = 0; k < 32; k++) s += big[k << 3];
    return s;
}
unsigned int shl40(void) {
    unsigned int s = 0;
    u8 k;
    for (k = 0; k < 40; k++) s += big[k << 3];
    return s;
}
unsigned int words128(void) {
    unsigned int s = 0;
    u8 i;
    for (i = 0; i < 128; i++) s += words[i];
    return s;
}
unsigned int words129(void) {
    unsigned int s = 0;
    u8 i;
    for (i = 0; i < 129; i++) s += words[i];
    return s;
}

int main(void) {
    unsigned int n, s, e;
    u8 r, ok;

    /* +0: three rounds against a flat copy */
    for (n = 0; n < 240; n++) key[n] = (u8)(n * 7 + 1);
    for (n = 0; n < 16; n++) { st[n >> 2][n & 3] = (u8)(n * 13); flat[n] = (u8)(n * 13); }
    ok = 1;
    for (r = 0; r < 14; r += 5) {
        ark(r, &st, key);
        for (n = 0; n < 16; n++) flat[n] ^= key[r * 16 + n];
    }
    for (n = 0; n < 16; n++) if (st[n >> 2][n & 3] != flat[n]) ok = 0;
    OUT[0] = ok;

    /* +1 */
    e = 0;
    for (n = 0; n < 65; n++) {
        rows[n][0] = (u8)(n + 1);
        rows[n][3] = (u8)(n * 3);
        if (n < 64) e += (u8)(n + 1) + (u8)(n * 3);
    }
    s = rowsum64();
    ok = s == e;
    e += 65 + (u8)(64 * 3);
    OUT[1] = ok && rowsum65() == e;

    /* +2 */
    e = 0;
    for (n = 0; n < 320; n++) big[n] = (u8)(n ^ 0x5A);
    for (n = 0; n < 40; n++) {
        if (n == 32) ok = shl32() == e;
        e += (u8)((n << 3) ^ 0x5A);
    }
    OUT[2] = ok && shl40() == e;

    /* +3 */
    e = 0;
    for (n = 0; n < 129; n++) {
        words[n] = n * 300u;
        if (n < 128) e += n * 300u;
    }
    ok = words128() == e;
    e += 128 * 300u;
    OUT[3] = ok && words129() == e;

    /* +4 */
    ok = 1;
    n = 0;
    do {
        u8 x = (u8)n, want = (u8)(x << 1);
        if (x & 0x80) want ^= 0x1b;
        xt_out[n] = xtime(x);
        if (xt_out[n] != want) ok = 0;
        if (xtime_keep(x) != (u8)(want + x) || vsink != x) ok = 0;
    } while (++n < 256);
    OUT[4] = ok;

    OUT[5] = 0xAA;
    for (;;) {}
    return 0;
}
