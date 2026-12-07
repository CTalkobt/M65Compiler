/* test_frame_nofsac_xemu.c — stack frames (built with -fno-staticalloc, both
 * conventions): what GTE 20021120-1 and nestfunc-3 found (#1064)
 *
 *   [0] a nested function's trampoline built in a frame: the static link,
 *       loaded from the frame, no longer overwrites the buffer's address
 *       (nestfunc-3's chain: a call through foo to nested_2 → nested_1 →
 *       use(nested_0))
 *   [1] the same, called directly
 *   [2] float locals past frame offset 255 ((fp),y reaches 255): written
 *       and read back without landing on the locals 256 bytes lower
 *       (20021120-1's 32 doubles and 32 floats)
 *   [3] a loop whose body the constant folder removes (while (1) if (0) ;)
 *       compiles: the folder gives it an empty block (it crashed cc45)
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

long foo(long, long, long (*)(long, long));
long use(long (*)(long, long), long, long);

long r_through, r_direct;

void nested_chain(void) {
    long sum = 100;
    long nested_0(long a, long b) { return a > 2 * b ? a - b : b - a; }
    long nested_1(long a, long b) { return use(nested_0, b, a) + sum; }
    long nested_2(long a, long b) { return nested_1(b, a); }
    r_direct = nested_1(2, 9);         /* use(n0, 9, 2) = n0(2, 9) = 7; + 100 */
    r_through = foo(2, 9, nested_2);   /* n1(9, 2) = n0(9, 2) + 100 = 107 */
}

long use(long (*func)(long, long), long a, long b) { return func(b, a); }
long foo(long a, long b, long (*func)(long, long)) { return func(a, b); }

volatile float gf[24];

/* 64 floats (320 bytes of frame): the last 12 past offset 255 */
#define D8(p) p##0, p##1, p##2, p##3, p##4, p##5, p##6, p##7
#define IN8(p, k) p##0 = gf[(k) + 0]; p##1 = gf[(k) + 1]; p##2 = gf[(k) + 2]; p##3 = gf[(k) + 3]; \
                  p##4 = gf[(k) + 4]; p##5 = gf[(k) + 5]; p##6 = gf[(k) + 6]; p##7 = gf[(k) + 7];
unsigned char big_frame(unsigned char n) {
    float D8(a), D8(b), D8(c), D8(d), D8(e), D8(f), D8(g), D8(h);
    unsigned char i, bad = 0;
    for (i = 0; i < n; i++) {
        IN8(a, 0) IN8(b, 8) IN8(c, 16) IN8(d, 0) IN8(e, 8) IN8(f, 16) IN8(g, 0) IN8(h, 8)
    }
    /* each read back: a/d/g hold gf[0..7], b/e/h gf[8..15], c/f gf[16..23]
       (all live to the sum: the frame keeps the 320 bytes, no slot shared) */
    if (a0 != 0 || a7 != 7 || b0 != 8 || c7 != 23 || d3 != 3 || e5 != 13) bad |= 1;
    if (f0 != 16 || f7 != 23 || g0 != 0 || g4 != 4 || h0 != 8 || h7 != 15) bad |= 2;
#define S8(p) (p##0 + p##1 + p##2 + p##3 + p##4 + p##5 + p##6 + p##7)
    if (S8(a) + S8(b) + S8(c) + S8(d) + S8(e) + S8(f) + S8(g) + S8(h) != 3 * 28 + 3 * 92 + 2 * 156) bad |= 4;
    return bad;
}

volatile unsigned char never;

int main(void) {
    unsigned char i;
    for (i = 0; i < 5; i++) OUT[i] = 0;
    nested_chain();
    OUT[0] = r_through == 107 ? 1 : 2;
    OUT[1] = r_direct == 107 ? 1 : 2;
    for (i = 0; i < 24; i++) gf[i] = i;
    i = big_frame(1);
    OUT[2] = i == 0 ? 1 : 0x10 | i;
    if (never) { while (1) if (0) ; }
    OUT[3] = 1;
    OUT[4] = 0xAA;
    return 0;
}
