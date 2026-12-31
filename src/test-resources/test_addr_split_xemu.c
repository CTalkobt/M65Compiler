/* test_addr_split_xemu.c — b[x + j] in a loop where b and x do not change
 * and j does: (b + x)[j], b + x computed before the loop (#1338); a byte j
 * then the Y index
 *
 * Results at $C0C0 (01 = pass):
 *   +0 k[r * 16 + i * 4 + j] through a pointer, three loops (AES's
 *      AddRoundKey): every byte of 15 round keys
 *   +1 an array of u16 through a pointer, w[r * 8 + j]
 *   +2 a global array of 300 bytes, g[x + j] with x past 255
 *   +3 a negative x: p[x + j] with p in the middle of an array
 *   +4 x + j crossing a page: (b + 250)[x + j]
 *   +5 j changed in the loop after its use: the value read is the old j's
 *   +6 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef unsigned int u16;

u8 key[240];
u16 words[128];
u8 g[300];
u8 buf[600];
volatile u8 vone = 1;

static u16 add_key(u8 st[4][4], const u8 *k, u8 round) {
    u8 i, j;
    u16 s = 0;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j) { st[i][j] ^= k[(round * 16) + (i * 4) + j]; s += st[i][j]; }
    return s;
}

static u16 sum_words(const u16 *w, u8 r) {
    u8 j;
    u16 s = 0;
    for (j = 0; j < 8; j++) s += w[r * 8 + j];
    return s;
}

int main(void) {
    u8 r[6] = {1, 1, 1, 1, 1, 1};
    u16 n, x;
    u8 j, st[4][4];
    for (n = 0; n < 240; n++) key[n] = (u8)(n * 7 + 3);
    for (n = 0; n < 128; n++) words[n] = n * 300u + 1;
    for (n = 0; n < 300; n++) g[n] = (u8)(n ^ 0x5a);
    for (n = 0; n < 600; n++) buf[n] = (u8)(n * 13);

    /* +0 */
    for (n = 0; n < 15; n++) {
        u16 want = 0, got;
        u8 i, jj;
        for (i = 0; i < 4; i++) for (jj = 0; jj < 4; jj++) st[i][jj] = (u8)(i * 4 + jj);
        got = add_key(st, key, (u8)n);
        for (i = 0; i < 4; i++)
            for (jj = 0; jj < 4; jj++) {
                u8 e = (u8)((i * 4 + jj) ^ key[n * 16 + i * 4 + jj]);
                if (st[i][jj] != e) r[0] = 0;
                want += e;
            }
        if (got != want) r[0] = 0;
    }
    /* +1 */
    for (n = 0; n < 16; n++) {
        u16 want = 0, k;
        for (k = 0; k < 8; k++) want += n * 8 * 300u + k * 300u + 1;
        if (sum_words(words, (u8)n) != want) r[1] = 0;
    }
    /* +2 */
    for (x = 0; x < 290; x += 17)
        for (j = 0; j < 10; j++)
            if (g[x + j] != (u8)((x + j) ^ 0x5a)) r[2] = 0;
    /* +3 */
    {
        u8 *p = buf + 300;
        int xs;
        for (xs = -40; xs < 40; xs += vone * 9)
            for (j = 0; j < 12; j++)
                if (p[xs + j] != (u8)((300 + xs + j) * 13)) r[3] = 0;
    }
    /* +4 */
    {
        u8 *b = buf + 250;
        for (x = 0; x < 8; x++)
            for (j = 0; j < 20; j++)
                if (b[x + j] != (u8)((250 + x + j) * 13)) r[4] = 0;
    }
    /* +5 */
    {
        u8 want, got;
        for (x = 0; x < 100; x += 33)
            for (j = 0; j < 30; ) {
                want = (u8)((x + j) * 13);
                got = buf[x + j];
                j += vone * 3;
                if (got != want) r[5] = 0;
            }
    }
    for (n = 0; n < 6; n++) OUT[n] = r[n];
    OUT[6] = 0xAA;
    return 0;
}
