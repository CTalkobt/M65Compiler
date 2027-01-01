/* test_div32_small_xemu.c — 32-bit division by divisors below 256 and 65536
 * (the C64's byte and word paths); the C64's byte-parallel 32-bit multiply
 * (#1398)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] unsigned n / d, n % d for 2 <= d < 256: r < d and q * d + r == n
 *       (not 1: the MEGA65's divider is one low there, mega65-core #987,
 *       cc45 -fdiv1-fix)
 *   [1] the same for 256 <= d < 65536
 *   [2] the same for d >= 65536
 *   [3] signed: the quotient toward zero, the remainder the dividend's sign
 *   [4] pi's spigot, 56 digits: carry 2303 (as the benchmark's loop)
 *   [5] a * b (the low 32 bits) against shifts and adds, random and edge values
 *   [6] a / b and a % b of the same operands (one division on the C64):
 *       16 and 32 bits, signed and unsigned, either order
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned long seed = 12345;
static unsigned long rnd(void) { seed = seed * 1103515245UL + 12345UL; return seed; }

volatile unsigned long vn, vd;

static unsigned char check(unsigned long lo, unsigned long span, int n) {
    unsigned long a, d, q, r;
    int i;
    for (i = 0; i < n; i++) {
        a = rnd() ^ (rnd() << 13);
        if (i & 1) a >>= (unsigned char)(rnd() & 31);
        d = lo + rnd() % span;
        if (d == 0) d = 1;
        vn = a; vd = d;
        q = vn / vd;
        r = vn % vd;
        if (r >= d || q * d + r != a) return 2;
    }
    return 1;
}

volatile signed long sa, sb;
static unsigned char signs(void) {
    static const signed long n[6] = {1000000L, -1000000L, 1000000L, -1000000L, 7L, -7L};
    static const signed long d[6] = {7L, 7L, -7L, -7L, 300L, 70000L};
    static const signed long q[6] = {142857L, -142857L, -142857L, 142857L, 0L, 0L};
    static const signed long r[6] = {1L, -1L, 1L, -1L, 7L, -7L};
    unsigned char i;
    for (i = 0; i < 6; i++) {
        sa = n[i]; sb = d[i];
        if (sa / sb != q[i] || sa % sb != r[i]) return 2;
    }
    return 1;
}

signed long arr[57];
static signed long spigot(signed int digits) {
    signed int i, j;
    signed long sum, carry = 0;
    for (i = 0; i <= digits; ++i) arr[i] = 2000;
    for (i = digits; i > 0; i -= 14) {
        sum = 0;
        for (j = i; j > 0; --j) {
            sum = sum * j + 10000 * arr[j];
            arr[j] = sum % (j * 2 - 1);
            sum /= j * 2 - 1;
        }
        carry = sum % 10000;
    }
    return carry;
}

volatile unsigned long ma, mb;
static unsigned long mulref(unsigned long a, unsigned long b) {
    unsigned long p = 0;
    while (b) { if (b & 1) p += a; a += a; b >>= 1; }
    return p;
}
static unsigned char muls(void) {
    static const unsigned long e[6] = {0, 1, 255, 256, 65535UL, 0xFFFFFFFFUL};
    unsigned char i, k;
    int n;
    for (i = 0; i < 6; i++)
        for (k = 0; k < 6; k++) { ma = e[i]; mb = e[k]; if (ma * mb != mulref(e[i], e[k])) return 2; }
    for (n = 0; n < 300; n++) {
        unsigned long a = rnd(), b = rnd();
        if (n & 1) b >>= (unsigned char)(rnd() & 31);
        if (n & 2) a >>= (unsigned char)(rnd() & 31);
        ma = a; mb = b;
        if (ma * mb != mulref(a, b)) return 3;
        if ((signed long)ma * (signed long)mb != (signed long)mulref(a, b)) return 4;
    }
    return 1;
}

volatile signed int s1, s2;
volatile unsigned int u1, u2;
volatile signed long l1, l2;
volatile unsigned long m1, m2;
__attribute__((noinline)) unsigned char qr(void) {
    signed int a = s1, b = s2, q, r;
    unsigned int c = u1, d = u2, uq, ur;
    signed long e = l1, f = l2, lq, lr;
    unsigned long g = m1, h = m2, mq, mr;
    q = a / b; r = a % b;
    if (q != -142 || r != -11) return 2;
    ur = c % d; uq = c / d;
    if (uq != 234 || ur != 56) return 3;
    lr = e % f; lq = e / f;
    if (lq != -1234567L || lr != -89) return 4;
    mq = g / h; mr = g % h;
    if (mq != 98765UL || mr != 4321) return 5;
    return 1;
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    OUT[0] = check(2, 254, 300);
    OUT[1] = check(256, 65280UL, 300);
    OUT[2] = check(65536UL, 0x7FFF0000UL, 300);
    OUT[3] = signs();
    OUT[4] = spigot(56) == 2303 ? 1 : 2;
    OUT[5] = muls();
    s1 = -142 * 77 - 11; s2 = 77;
    u1 = 234u * 100u + 56u; u2 = 100;
    l1 = -1234567L * 300L - 89L; l2 = 300;
    m1 = 98765UL * 10000UL + 4321UL; m2 = 10000;
    OUT[6] = qr();
    OUT[7] = 0xAA;
    return 0;
}
