/* test_shl_xor_xemu.c — x = (x << 1) ^ K on a long, one pass a byte (#1383)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] CRC-32 (the benchmark's loop) of 64 bytes: 0x348644E6 expected
 *   [1] K with zero bytes (0x00010000, 0x80000000): those bytes only shifted
 *   [2] the shift's carry out: (x << 1) ^ K for x with bit 31 set
 *   [3] x ^= K after x <<= 1 of another variable (no fusion: y = x << 1; y ^= K)
 *   [4] a long in memory (static), not the base page: the same values
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned long crc32(const unsigned char *d, unsigned int n) {
    unsigned long crc = 0;
    unsigned int i;
    unsigned char j;
    for (i = 0; i < n; i++) {
        crc ^= ((unsigned long)d[i]) << 24;
        for (j = 8; j; j--) {
            if ((crc & 0x80000000) != 0) { crc <<= 1; crc ^= 0x04c11db7; }
            else crc <<= 1;
        }
    }
    return crc;
}

static unsigned long ref(unsigned long x, unsigned long k) {
    /* (x << 1) ^ k, a byte at a time by hand */
    unsigned char b[4], c = 0, i;
    for (i = 0; i < 4; i++) {
        unsigned char v = (unsigned char)(x >> (8 * i));
        unsigned char o = (unsigned char)((v << 1) | c);
        c = v >> 7;
        b[i] = o ^ (unsigned char)(k >> (8 * i));
    }
    return (unsigned long)b[0] | ((unsigned long)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
}

__attribute__((noinline)) unsigned long sx1(unsigned long x) { x <<= 1; x ^= 0x00010000; return x; }
__attribute__((noinline)) unsigned long sx2(unsigned long x) { x <<= 1; x ^= 0x80000000; return x; }
__attribute__((noinline)) unsigned long sx3(unsigned long x) { x <<= 1; x ^= 0x04c11db7; return x; }
__attribute__((noinline)) unsigned long other(unsigned long x) { unsigned long y = x << 1; y ^= 0x12345678; return y + (x & 1); }

static unsigned long g;

int main(void) {
    static unsigned char buf[64];
    unsigned char i, ok;
    for (i = 0; i < 64; i++) buf[i] = (unsigned char)(i * 37 + 11);
    for (i = 0; i < 6; i++) OUT[i] = 0;

    OUT[0] = crc32(buf, 64) == 0x348644E6UL;

    ok = sx1(0x12345678UL) == ref(0x12345678UL, 0x00010000UL) &&
         sx2(0x00000001UL) == ref(0x00000001UL, 0x80000000UL) &&
         sx2(0x40000000UL) == 0x00000000UL;
    OUT[1] = ok;

    ok = sx3(0x80000001UL) == ref(0x80000001UL, 0x04c11db7UL) &&
         sx3(0xFFFFFFFFUL) == ref(0xFFFFFFFFUL, 0x04c11db7UL) &&
         sx3(0x7F7F7F7FUL) == ref(0x7F7F7F7FUL, 0x04c11db7UL);
    OUT[2] = ok;

    OUT[3] = other(0x87654321UL) == ref(0x87654321UL, 0x12345678UL) + 1;

    g = 0xC0FFEE11UL; g <<= 1; g ^= 0x04c11db7;
    OUT[4] = g == ref(0xC0FFEE11UL, 0x04c11db7UL);

    OUT[5] = 0xAA;
    return 0;
}
