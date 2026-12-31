/* test_const_clone_xemu.c — a function other files may call, called here
 * with the same constant: its calls go to a static copy that has the
 * constant (#1345: c-bench-64's sieve(SIZE)); a while loop over a byte
 * array whose index steps by an invariant, tested against that constant (a
 * pointer stepped); loops of at most 4 passes unrolled at -O2
 *
 * Results at $C0C0 (01 = pass):
 *   +0 sieve(8191) through the copy: 1900 primes, the flags right
 *   +1 fill(n) of a byte array: the fill (a DMA job) and n returned
 *   +2 a 4 x 4 state through a table, loops of 4 (unrolled), one of 5
 *   +3 a 3-pass loop with a break, and one whose count is a variable
 *   +4 bit flags through two leaves called twice each (inlined at -O2)
 *   +5 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;

#define SIZE 8191
char flags[SIZE];
u8 big[700];
u8 tab[256];
u8 st[4][4];
volatile u8 vthree = 3;
u8 bits[64];

static u8 bit_get(unsigned int i) { return (bits[i >> 3] & (u8)(1 << (i & 7))) != 0; }
static void bit_clr(unsigned int i) { bits[i >> 3] &= (u8)~(1 << (i & 7)); }

unsigned int sieve(unsigned int n) {
    unsigned int i, prime, k, count;
    unsigned int size = n;
    count = 1;
    for (i = 0; i < size; i++) flags[i] = 1;
    for (i = 0; i < size; i++) {
        if (flags[i]) {
            prime = i + i + 3;
            k = i + prime;
            while (k < size) {
                flags[k] = 0;
                k += prime;
            }
            count++;
        }
    }
    return count;
}

unsigned int fill(unsigned int n) {
    unsigned int i;
    for (i = 0; i < n; i++) big[i] = 0x5c;
    return n;
}

static void sub4(void) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j) st[j][i] = tab[st[j][i]];
}

int main(void) {
    u8 r[5] = {1, 1, 1, 1, 1};
    unsigned int n, c;
    /* +0 */
    if (sieve(SIZE) != 1900) r[0] = 0;
    c = 0;
    for (n = 0; n < SIZE; n++) c += flags[n];
    if (c != 1899 || flags[0] != 1 || flags[1] != 1 || flags[3] != 0) r[0] = 0;   /* (3, 5 prime; 9 not) */
    /* +1 */
    big[650] = 1;
    if (fill(650) != 650) r[1] = 0;
    for (n = 0; n < 650; n++) if (big[n] != 0x5c) r[1] = 0;
    if (big[650] != 1) r[1] = 0;
    /* +2 */
    {
        u8 i, j, s5 = 0;
        for (n = 0; n < 256; n++) tab[n] = (u8)(n * 7 + 1);
        for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) st[i][j] = (u8)(i * 16 + j);
        sub4();
        for (i = 0; i < 4; i++) for (j = 0; j < 4; j++) if (st[i][j] != (u8)((i * 16 + j) * 7 + 1)) r[2] = 0;
        for (i = 0; i < 5; i++) s5 += tab[i];
        if (s5 != (u8)(1 + 8 + 15 + 22 + 29)) r[2] = 0;
    }
    /* +3 */
    {
        u8 i, s = 0;
        for (i = 0; i < 3; i++) { if (i == 2) break; s += 10; }
        if (s != 20) r[3] = 0;
        s = 0;
        for (i = 0; i < vthree; i++) s += i + 1;
        if (s != 6) r[3] = 0;
    }
    /* +4: multiples of 3 cleared, then counted */
    for (n = 0; n < 64; n++) bits[n] = 0xFF;
    for (n = 0; n < 512; n += 3) if (bit_get(n)) bit_clr(n);
    c = 0;
    for (n = 0; n < 512; n++) if (bit_get(n)) c++;
    if (c != 512 - 171) r[4] = 0;
    if (bits[0] != 0xB6 || bits[63] != 0xB6) r[4] = 0;   /* (bits 0, 3, 6 clear; 504, 507, 510) */
    for (n = 0; n < 5; n++) OUT[n] = r[n];
    OUT[5] = 0xAA;
    return 0;
}
