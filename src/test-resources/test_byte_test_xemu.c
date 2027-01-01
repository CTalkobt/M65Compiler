/* test_byte_test_xemu.c — x & C == 0 / != 0 with C's bits in one byte of a
 * long or an int: the compare tests that byte (lda; and #c), the AND not
 * computed (CRC32's crc & 0x80000000, #1345; expected values computed
 * outside cc45)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] each byte of a long, branched on (if)
 *   [1] each byte of an int, and a mask with bits in two bytes (kept)
 *   [2] the result as a value (stored), == and !=
 *   [3] a CRC-32 (CKSUM's polynomial, MSB first) of 64 bytes
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static volatile unsigned long vl = 0x81402010UL;
static volatile unsigned int vi = 0x8001U;
static unsigned char data[64];
static unsigned char res[8];

static unsigned char longbits(unsigned long x) {
    unsigned char r = 0;
    if ((x & 0x80000000UL) != 0) r |= 1;
    if ((x & 0x00400000UL) != 0) r |= 2;
    if ((x & 0x00002000UL) != 0) r |= 4;
    if ((x & 0x00000010UL) != 0) r |= 8;
    if ((x & 0x01000000UL) == 0) r |= 16;
    if ((x & 0x00000001UL) == 0) r |= 32;
    return r;
}

static unsigned char intbits(unsigned int x) {
    unsigned char r = 0;
    if ((x & 0x8000U) != 0) r |= 1;
    if ((x & 0x0001U) != 0) r |= 2;
    if ((x & 0x4000U) == 0) r |= 4;
    if ((x & 0x0180U) != 0) r |= 8;   /* two bytes: the AND kept */
    return r;
}

static void values(unsigned long x) {
    res[0] = (x & 0x80000000UL) != 0;
    res[1] = (x & 0x00010000UL) == 0;
    res[2] = (x & 0x00000200UL) != 0;
    res[3] = (x & 0x00000004UL) == 0;
}

static unsigned long crc32(const unsigned char *d, unsigned int n) {
    unsigned long crc = 0;
    unsigned int i;
    unsigned char j;
    for (i = 0; i < n; i++) {
        crc ^= ((unsigned long)d[i]) << 24;
        for (j = 8; j; j--) {
            if ((crc & 0x80000000UL) != 0) { crc <<= 1; crc ^= 0x04c11db7UL; }
            else crc <<= 1;
        }
    }
    return ~crc;
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    OUT[0] = longbits(vl) == 47 && longbits(0x01000001UL) == 0 && longbits(0x00400000UL) == 50;
    OUT[1] = intbits(vi) == 7 && intbits(0x4100U) == 8 && intbits(0x4000U) == 0;
    values(vl);
    OUT[2] = res[0] == 1 && res[1] == 1 && res[2] == 0 && res[3] == 1;
    for (i = 0; i < 64; i++) data[i] = (unsigned char)(i * 37 + 11);
    OUT[3] = crc32(data, 64) == 0xCB79BB19UL;
    OUT[7] = 0xAA;
    return 0;
}
