/* test_width_narrowing_xemu.c — operations done at the width their known
 * and demanded bits allow (Issue #1352, the KnownBits pass) give the
 * full-width results at the edges where a narrower operation would differ:
 * carries and borrows out of a byte or a word, shift counts of 0, 15, 16 and
 * 31, signed values, masks. Built at -O0, -O2, -Os and with -fsigned-default;
 * the expected values are written out, not computed by the same compiler.
 *
 * Results at $C0C0 (01 = pass, else the number of the first check failed):
 *   [0] puff2's bits(): (int)(val & ((1L << need) - 1)), need 0, 1, 15, 16, 20
 *   [1] (unsigned)(x << n), n a variable: 0, 15, 16, 31; x << 20 as 16 bits,
 *       x << 4 as 8; 0xFF00u >> ((x & 7) + 1) (a byte count of a word shift)
 *   [2] carries: (unsigned char)(a + b), (unsigned)(a + b), and the full sum
 *       returned as a long (not narrowed)
 *   [3] signed: (int)(a * b) of negative longs; signed comparisons of masked
 *       values, two that a byte or word comparison would get wrong
 *   [4] x >> k, k a constant, read as 16 and 8 bits
 *   [5] masks: (x & 0xFF) & 0x1FF; (x & 0x7F) | 0x80 compared
 *   [6] borrows: (unsigned)(a - b), (unsigned char)(a - 1)
 *   [7] (unsigned)(a * b) of longs: a 32-bit product's low word
 *   [8] x >> n, n a variable, of a value that fits 16 bits, as a long
 *   [9] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

static volatile unsigned long vin[8];
static volatile unsigned char vn[8];

N int bits(long val, int need) { return (int)(val & ((1L << need) - 1)); }
N unsigned shl16(unsigned long x, unsigned char n) { return (unsigned)(x << n); }
N unsigned shl20(unsigned long x) { return (unsigned)(x << 20); }
N unsigned char shl4b(unsigned long x) { return (unsigned char)(x << 4); }
N unsigned char rmask(unsigned x2) { return (unsigned char)(0xFF00u >> ((x2 & 7) + 1)); }
N unsigned char add8(unsigned long a, unsigned long b) { return (unsigned char)(a + b); }
N unsigned add16(unsigned long a, unsigned long b) { return (unsigned)(a + b); }
N unsigned long add32(unsigned long a, unsigned long b) { return a + b; }
N int mulsig(signed long a, signed long b) { return (int)(a * b); }
N int ltmask(signed long a) { return (a & 0x7F) < 100; }
N int gtneg(signed long a) { return (a & 0xFF) > -1; }   /* true for every a */
N int ltneg(signed long a) { return (signed long)(a & 0xFFFF) < (signed long)0xFFFF8000L; }   /* never */
N unsigned shr16(unsigned long x) { return (unsigned)(x >> 3); }
N unsigned char shr8(unsigned long x) { return (unsigned char)(x >> 4); }
N unsigned mask2(unsigned long x) { return (unsigned)((x & 0xFF) & 0x1FF); }
N int maskor(unsigned long x) { return ((x & 0x7F) | 0x80) == 0xFF; }
N unsigned sub16(unsigned long a, unsigned long b) { return (unsigned)(a - b); }
N unsigned char sub8(unsigned long a) { return (unsigned char)(a - 1); }
N unsigned mul16(unsigned long a, unsigned long b) { return (unsigned)(a * b); }
N unsigned long shrvar(unsigned x, unsigned char n) { return (unsigned long)x >> n; }

static unsigned char r;
N static void chk(unsigned char n, int ok) { if (!ok && r == 1) r = n; }

int main(void) {
    vin[0] = 0x12345UL; vin[1] = 0x8001; vin[2] = 0xFF; vin[3] = 1; vin[4] = 0xFFFF;
    vin[5] = 0x12345678UL; vin[6] = 0x10000UL; vin[7] = 0x100;
    vn[0] = 0; vn[1] = 1; vn[2] = 15; vn[3] = 16; vn[4] = 20; vn[5] = 31; vn[6] = 4;

    r = 1;
    chk(2, bits(vin[0], vn[0]) == 0);
    chk(3, bits(vin[0], vn[1]) == 1);
    chk(4, bits(vin[0], vn[2]) == 0x2345);
    chk(5, bits(vin[0], vn[3]) == 0x2345);
    chk(6, bits(vin[0], vn[4]) == 0x2345);
    chk(7, bits(-1L, vn[2]) == 0x7FFF);
    OUT[0] = r;

    r = 1;
    chk(2, shl16(vin[1], vn[0]) == 0x8001);
    chk(3, shl16(vin[1], vn[2]) == 0x8000);
    chk(4, shl16(vin[1], vn[3]) == 0);
    chk(5, shl16(vin[1], vn[5]) == 0);
    chk(6, shl16(vin[0], vn[1]) == 0x468A);
    chk(7, shl20(vin[0]) == 0);
    chk(8, shl4b(vin[0]) == 0x50);
    chk(9, rmask((unsigned)vin[3] * 7) == 0xFF);   /* a byte count of a 16-bit shift */
    chk(10, rmask((unsigned)vin[3] - 1) == 0x80);
    OUT[1] = r;

    r = 1;
    chk(2, add8(vin[2], vin[3]) == 0);
    chk(3, add16(vin[4], vin[3]) == 0);
    chk(4, add32(vin[4], vin[3]) == 0x10000UL);
    chk(5, add8(vin[0], vin[2]) == 0x44);
    OUT[2] = r;

    r = 1;
    chk(2, mulsig(-3L, (signed long)vin[3] * 1000) == -3000);
    chk(3, mulsig(-300L, -300L) == 0x5F90);   /* 90000 = 0x15F90 */
    chk(4, ltmask(-1L) == 0);                 /* 0x7F = 127 */
    chk(5, ltmask(50L) == 1);
    chk(6, gtneg((signed long)vin[2]) == 1);
    chk(7, gtneg(-1L) == 1);
    chk(8, ltneg(-1L) == 0);
    OUT[3] = r;

    r = 1;
    chk(2, shr16(vin[5]) == 0x8ACF);
    chk(3, shr8(vin[5]) == 0x67);
    chk(4, shr16(vin[4]) == 0x1FFF);
    OUT[4] = r;

    r = 1;
    chk(2, mask2(0x1234 + vin[3] - 1) == 0x34);
    chk(3, maskor(vin[2]) == 1);
    chk(4, maskor(vin[3]) == 0);
    OUT[5] = r;

    r = 1;
    chk(2, sub16(vin[6], vin[3]) == 0xFFFF);
    chk(3, sub8(vin[7]) == 0xFF);
    chk(4, sub16(vin[3], vin[6]) == 1);
    OUT[6] = r;

    r = 1;
    chk(2, mul16(vin[0], 0x10001UL + vin[3] - 1) == 0x2345);
    chk(3, mul16(vin[4], vin[4]) == 1);   /* 0xFFFE0001 */
    OUT[7] = r;

    r = 1;
    chk(2, shrvar(0xF000 + (unsigned)vin[3] - 1, vn[6]) == 0x0F00UL);
    chk(3, shrvar(0xF000 + (unsigned)vin[3] - 1, vn[3]) == 0);
    chk(4, shrvar(0xF000 + (unsigned)vin[3] - 1, vn[0]) == 0xF000UL);
    OUT[8] = r;

    OUT[9] = 0xAA;
    return 0;
}
