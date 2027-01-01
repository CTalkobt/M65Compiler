/* test_unroll_nested_xemu.c — 4 x 4 loops unrolled inner, then outer (at
 * -O2: loops of at most 4 passes), the outer one's copies holding the inner
 * one's: an inner loop is found by a branch back, not by its label
 * (unrolled, its for_cond is a plain branch); &b[x + c] with x + c shared
 * by several elements as &b[x] + c (AES's AddRoundKey and SubBytes, #1345).
 * A do / while inside a for: the for not unrolled around it. Expected
 * values computed outside cc45
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the hash of four rounds' states, the counters and the do / while
 *   [1] the state's first and last bytes
 *   [2] i * 7 + j * 3 stored by the copies
 *   [3] the do / while's sums
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char U8;
typedef unsigned short U16;

typedef U8 st_t[4][4];
static U8 tab[256];
static U8 key[64];
static st_t st;
static U8 cnt[16];
static U8 dw[4];

static void addKey(U8 round, st_t *s, const U8 *k) {
    U8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            (*s)[i][j] ^= k[(round * 16) + (i * 4) + j];
}
static void sub(st_t *s) {
    U8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            (*s)[j][i] = tab[(*s)[j][i]];
}
static void counters(U8 *o, U8 base) {
    U8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            o[i * 4 + j] = (U8)(base + i * 7 + j * 3);
}
static void dowhile(U8 *a) {
    U8 i, k;
    for (i = 0; i < 4; ++i) {
        k = 0;
        do { a[i] = (U8)(a[i] + k + i); k++; } while (k < 3);
    }
}
static U16 run(void) {
    U16 h = 0;
    U8 r, i, j;
    for (i = 0; i < 255; i++) tab[i] = (U8)(i * 7 + 3); tab[255] = 0x5A;
    for (i = 0; i < 64; i++) key[i] = (U8)(i * 13 + 1);
    for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) st[i][j] = (U8)(i * 16 + j * 5);
    for (r = 0; r < 4; r++) {
        addKey(r, &st, key);
        sub(&st);
        for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) h = (U16)(h * 31 + st[i][j]);
    }
    counters(cnt, 9);
    for (i = 0; i < 16; i++) h = (U16)(h * 31 + cnt[i]);
    dw[0] = 1; dw[1] = 2; dw[2] = 3; dw[3] = 4;
    dowhile(dw);
    for (i = 0; i < 4; i++) h = (U16)(h * 31 + dw[i]);
    return h;
}

int main(void) {
    U16 h = run();
    OUT[0] = h == 0x4110;
    OUT[1] = st[0][0] == 0xC0 && st[3][3] == 0xFF;
    OUT[2] = cnt[15] == 0x27 && cnt[0] == 9 && cnt[5] == 19;
    OUT[3] = dw[3] == 0x10 && dw[0] == 4;
    OUT[4] = OUT[5] = OUT[6] = 0;
    OUT[7] = 0xAA;
    return 0;
}
