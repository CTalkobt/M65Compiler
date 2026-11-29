/* test_bit7_branch_xemu.c — bit 7 / bit 6 tests branch on N / V (#820)
 *
 * x & 0x80 as a condition is lda / bmi (A keeps x), x & 0x40 is bit / bvs,
 * a signed char, int or long against 0 the sign of its top byte. Each is
 * checked against the bit taken by shifting, for both arms; also as values
 * (not branches), the byte used after the test, a volatile byte, and the
 * crc8 loop of c-bench-64 (the CRC from a host computation).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char bytes[7] = {0x00, 0x7F, 0x80, 0xFF, 0x40, 0xC0, 0x3F};
signed int words[5] = {-32768, -1, 0, 1, 32767};
signed long longs[5] = {-2147483647L - 1, -1L, 0L, 1L, 2147483647L};
unsigned char gc, gm;
volatile unsigned char vb;

static unsigned char crc8(const unsigned char *d, unsigned char len) {
    unsigned char crc = 0, j;
    while (len--) {
        crc ^= *d++;
        for (j = 8; j; j--)
            if ((crc & 0x80) != 0) crc = (crc << 1) ^ 0x1d;
            else crc <<= 1;
    }
    return crc;
}

unsigned char data[13] = {0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x80, 0xFF, 0x00, 0x7F};

int main(void) {
    unsigned char i, ok, r;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    /* 1: x & 0x80 as a condition (if / else and !=, == 0) */
    ok = 1;
    for (i = 0; i < 7; i++) {
        unsigned char b7 = (bytes[i] >> 7) & 1;
        gc = bytes[i];
        if (gc & 0x80) gm = 1; else gm = 0;
        if (gm != b7) ok = 0;
        if ((gc & 0x80) != 0) { if (!b7) ok = 0; } else { if (b7) ok = 0; }
        if ((gc & 0x80) == 0) { if (b7) ok = 0; } else { if (!b7) ok = 0; }
    }
    RESULT(0) = ok ? 1 : 0;

    /* 2: x & 0x40 as a condition */
    ok = 1;
    for (i = 0; i < 7; i++) {
        unsigned char b6 = (bytes[i] >> 6) & 1;
        gc = bytes[i];
        if (gc & 0x40) gm = 1; else gm = 0;
        if (gm != b6) ok = 0;
        if ((gc & 0x40) == 0) { if (b6) ok = 0; }
    }
    RESULT(1) = ok ? 2 : 0;

    /* 3: as values, not branches */
    ok = 1;
    for (i = 0; i < 7; i++) {
        gc = bytes[i];
        r = (gc & 0x80) != 0;
        if (r != ((bytes[i] >> 7) & 1)) ok = 0;
        r = gc & 0x40;
        if (r != (bytes[i] & 0x40)) ok = 0;
    }
    RESULT(2) = ok ? 3 : 0;

    /* 4: signed char, int and long against 0, both arms */
    ok = 1;
    for (i = 0; i < 7; i++) {
        signed char s = (signed char)bytes[i];
        unsigned char neg = (bytes[i] >> 7) & 1;
        if (s < 0) { if (!neg) ok = 0; } else { if (neg) ok = 0; }
        if (s >= 0) { if (neg) ok = 0; } else { if (!neg) ok = 0; }
        if (((signed char)bytes[i] < 0) != neg) ok = 0;
    }
    for (i = 0; i < 5; i++) {
        if ((words[i] < 0) != (i < 2)) ok = 0;
        if (words[i] >= 0) { if (i < 2) ok = 0; } else { if (i >= 2) ok = 0; }
        if ((longs[i] < 0) != (i < 2)) ok = 0;
        if (longs[i] >= 0) { if (i < 2) ok = 0; } else { if (i >= 2) ok = 0; }
    }
    RESULT(3) = ok ? 4 : 0;

    /* 5: the byte used after the test (A kept on both arms) */
    ok = 1;
    for (i = 0; i < 7; i++) {
        unsigned char y;
        gc = bytes[i];
        if (gc & 0x80) y = gc + 1; else y = gc + 2;
        if (y != (unsigned char)(bytes[i] + ((bytes[i] & 0x80) ? 1 : 2))) ok = 0;
    }
    RESULT(4) = ok ? 5 : 0;

    /* 6: a volatile byte */
    ok = 1;
    vb = 0x80;
    if (!(vb & 0x80)) ok = 0;
    vb = 0x7F;
    if (vb & 0x80) ok = 0;
    if (!(vb & 0x40)) ok = 0;
    RESULT(5) = ok ? 6 : 0;

    /* 7: crc8 (poly $1D, initial 0): $37 for "123456789", $42 for all 13 */
    RESULT(6) = (crc8(data, 9) == 0x37 && crc8(data, 13) == 0x42) ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
