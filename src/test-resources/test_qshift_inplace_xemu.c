/* test_qshift_inplace_xemu.c — a long local of a leaf function shifted left
 * by 1..3 and stored back (x <<= k): aslq on its bytes in the base page, no
 * temporary copied over (CRC32's crc <<= 1, #1345; expected values computed
 * outside cc45)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] x <<= 1, 2, 3 in a loop, the value read after each
 *   [1] x <<= 1 then x ^= K in one arm of an if (CRC-32 over 32 bytes)
 *   [2] y = x << 1 with x read after it (x unchanged), and x <<= 4 (not 1..3)
 *   [3] a shift into the sign bit and out of it (carry dropped)
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static volatile unsigned long seed = 0x12345679UL;
static unsigned char buf[32];

static unsigned long shifts(void) {
    unsigned long x = seed, s = 0;
    unsigned char i;
    for (i = 0; i < 5; i++) {
        x <<= 1;
        s += x;
        x <<= 2;
        s ^= x;
        x <<= 3;
        s += x >> 7;
        x |= i;
    }
    return s;
}

static unsigned long crc(const unsigned char *d, unsigned char n) {
    unsigned long c = 0xFFFFFFFFUL;
    unsigned char i, j;
    for (i = 0; i < n; i++) {
        c ^= ((unsigned long)d[i]) << 24;
        for (j = 0; j < 8; j++) {
            if (c & 0x80000000UL) { c <<= 1; c ^= 0x04c11db7UL; }
            else c <<= 1;
        }
    }
    return c;
}

static unsigned long keep(unsigned long *out) {
    unsigned long x = seed, y;
    y = x << 1;
    *out = x;
    x <<= 4;
    return x ^ y;
}

static unsigned long edge(void) {
    unsigned long x = 0x40000001UL + (seed & 0);
    x <<= 1;            /* into the sign bit */
    x <<= 2;            /* out of it: the top bits dropped */
    return x;
}

int main(void) {
    unsigned char i;
    unsigned long o = 0, r;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    OUT[0] = shifts() == 0x168F53F4UL;
    for (i = 0; i < 32; i++) buf[i] = (unsigned char)(i * 29 + 5);
    OUT[1] = crc(buf, 32) == 0x6A324AD3UL;
    r = keep(&o);
    OUT[2] = r == 0x072DCB62UL && o == 0x12345679UL;
    OUT[3] = edge() == 0x00000008UL;
    OUT[7] = 0xAA;
    return 0;
}
