/* test_mulrounds_xemu.c — multiplies by constants and variables (#1368)
 *
 * On the C64 (no multiplier) a constant factor is shifts and adds at -O2/-O3
 * (up to 64 bytes) and the library's __mul16 stops once no multiplier bits
 * are left (__mul16 and __mul32 count rounds up to the multiplier's top
 * byte); on the MEGA65 the hardware multiplier. Each case compares a
 * product with the same value built from shifts and adds, over values
 * 0, 1, 255, 256, 12345 and 65535 (wrapping to 16 bits), and 32-bit
 * values whose top byte is each of the four.
 * Each check writes 1 at $C0C0 + i (0 if wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 01 01 01 01 01 01 01 01 01 01 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

volatile unsigned v[6] = {0, 1, 255, 256, 12345, 65535};
volatile unsigned char vb[6] = {0, 1, 2, 100, 128, 255};
volatile unsigned long vl[6] = {0, 7, 0x1234ul, 0x10000ul, 0x00ABCDEFul, 0xFEDCBA98ul};

static unsigned long mull(unsigned long a, unsigned long b) {
    unsigned long p = 0;
    while (b) {
        if (b & 1) p += a;
        a <<= 1;
        b >>= 1;
    }
    return p;
}

int main(void) {
    unsigned char ok[11], i, j;
    for (i = 0; i < 11; i++) ok[i] = 1;
    for (i = 0; i < 6; i++) {
        unsigned x = v[i];
        if (x * 3u != (unsigned)(x + x + x)) ok[0] = 0;
        if (x * 5u != (unsigned)((x << 2) + x)) ok[1] = 0;
        if (x * 7u != (unsigned)((x << 3) - x)) ok[2] = 0;
        if (x * 100u != (unsigned)((x << 6) + (x << 5) + (x << 2))) ok[3] = 0;
        if (x * 1000u != (unsigned)((x << 10) - (x << 4) - (x << 3))) ok[4] = 0;
        if (x * 40000u != (unsigned)((x << 15) + (x << 12) + (x << 11) + (x << 10) + (x << 6))) ok[5] = 0;
        /* a byte value times a constant */
        if ((unsigned)vb[i] * 37u != (unsigned)(((unsigned)vb[i] << 5) + ((unsigned)vb[i] << 2) + vb[i])) ok[6] = 0;
        for (j = 0; j < 6; j++) {
            /* variable factors (the library's __mul16 on the C64), the
               multiplier with few and with many bits */
            unsigned y = v[j], p = 0, a = x, b = y;
            while (b) {
                if (b & 1) p += a;
                a <<= 1;
                b >>= 1;
            }
            if (x * y != p) ok[7] = 0;
            if (y * x != p) ok[8] = 0;
        }
    }
    /* 32 bits (the library's __mul32 on the C64) */
    for (i = 0; i < 6; i++)
        for (j = 0; j < 6; j++) {
            unsigned long x = vl[i], y = vl[j], p = mull(x, y);
            if (x * y != p) ok[9] = 0;
            if (x * (unsigned long)vb[j] != mull(x, vb[j])) ok[10] = 0;
        }
    for (i = 0; i < 11; i++) RESULT(i) = ok[i];
    RESULT(11) = 0xAA;
    return 0;
}
