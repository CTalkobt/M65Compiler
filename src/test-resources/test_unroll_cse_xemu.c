/* test_unroll_cse_xemu.c — a loop unrolled whose copies index b[k + j] with
 * j a constant in each (&b[k] + j: the copies share &b[k], CSE carrying it
 * from one copy to the next) and the index's arithmetic that does not depend
 * on the counter counted once in the unroll estimate (AES's AddRoundKey,
 * #1345; the expected values computed outside cc45)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] AddRoundKey: (*state)[i][j] ^= key[round * 16 + i * 4 + j], three
 *       rounds, the state's bytes summed and two of them checked
 *   [1] 16-bit elements: w[r * 8 + i * 4 + j] summed over i, j
 *   [2] an index plus a constant used twice (its sum also stored): kept
 *   [3] the copies' counter arithmetic with a call between rounds
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

typedef unsigned char u8;
typedef u8 state_t[4][4];

static u8 key[64];
static state_t st;
static unsigned short w[40];
static unsigned short sink[8];

static void add_round_key(u8 round, state_t *state, const u8 *rk) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            (*state)[i][j] ^= rk[(round * 4 * 4) + (i * 4) + j];
}

static int t0(void) {
    u8 i, j;
    unsigned short s = 0;
    for (i = 0; i < 64; i++) key[i] = (u8)(i * 7 + 3);
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) st[i][j] = (u8)(i * 16 + j);
    add_round_key(0, &st, key);
    add_round_key(2, &st, key);
    add_round_key(3, &st, key);
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) s += st[i][j];
    return s == 2768 && st[0][0] == 179 && st[3][2] == 167;
}

static unsigned short sum_words(u8 r) {
    u8 i, j;
    unsigned short s = 0;
    for (i = 0; i < 2; ++i)
        for (j = 0; j < 4; ++j)
            s += w[(r * 8) + (i * 4) + j];
    return s;
}

static int t1(void) {
    u8 i;
    for (i = 0; i < 40; i++) w[i] = (unsigned short)(i * 300 + 1);
    return sum_words(0) == 8408 && sum_words(3) == 472 && sum_words(4) == 19672U;
}

static unsigned short twice(u8 r) {
    u8 j;
    unsigned short s = 0;
    for (j = 0; j < 4; ++j) {
        unsigned short x = (unsigned short)(r * 4 + j + 1);
        s += key[x];
        sink[j] = x;
    }
    return s;
}

static int t2(void) {
    return twice(1) == 194 && sink[0] == 5 && sink[3] == 8;
}

static void __attribute__((noinline)) bump(void) { key[0]++; }

static int t3(void) {
    u8 r;
    unsigned short s = 0;
    for (r = 0; r < 3; r++) {
        add_round_key(r, &st, key);
        bump();
        s += st[1][1];
    }
    return s == 585 && key[0] == 6;
}

int main(void) {
    u8 i;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    OUT[0] = t0() ? 1 : 0;
    OUT[1] = t1() ? 1 : 0;
    OUT[2] = t2() ? 1 : 0;
    OUT[3] = t3() ? 1 : 0;
    OUT[7] = 0xAA;
    return 0;
}
