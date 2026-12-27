/* test_loop_count_down_xemu.c — a counted loop whose variable is only its
 * counter, counted down to 0 at the bottom (cc45 LoopCountDown, #1251); the
 * bit test then the same shift on both paths as the shift's carry (ca45);
 * a load after dec of the same byte left out; base-page stores dead after
 * a 16-bit compare left out
 *
 * Results at $C0C0 (01 = pass):
 *   +0 CRC-32 of "123456789" bitwise: $CBF43926 (8-trip bit loop; bit 0
 *      tested, then c >> 1 on both paths)
 *   +1 a counter read after its loop: not counted down (its final value)
 *   +2 a 16-bit counter, 1000 trips; a step of 3 (0, 3, ... 297: 100 trips)
 *   +3 nested counted loops: 7 * 9 passes
 *   +4 a byte shifted right 8 times, bit 0 tested first (the shift's carry)
 *   +5 an insertion sort of 64 words (a[j - 1] > v: the compare, the store)
 *   +6 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static const unsigned char msg[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
volatile unsigned char sinkv;
unsigned int w[64];

static unsigned long crc32(const unsigned char *p, unsigned int n) {
    unsigned long c = 0xFFFFFFFFUL;
    unsigned char b;
    while (n--) {
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
    }
    return ~c;
}

static unsigned char after(void) {
    unsigned char i;
    for (i = 3; i < 17; i++) sinkv = 1;
    return i;                     /* 17: read after the loop */
}

static unsigned int count16(void) {
    unsigned int k, s = 0;
    for (k = 0; k < 1000; k++) s++;
    for (k = 0; k < 300; k += 3) s += 2;
    return s;                     /* 1000 + 200 */
}

static unsigned int nested(void) {
    unsigned char i, j;
    unsigned int s = 0;
    for (i = 0; i < 7; i++)
        for (j = 0; j < 9; j++) s++;
    return s;                     /* 63 */
}

static unsigned char bits(unsigned char v) {
    unsigned char b, ones = 0;
    for (b = 0; b < 8; b++) {
        if (v & 1) { v >>= 1; ones++; }
        else v >>= 1;
    }
    return (unsigned char)(ones * 16 + v);   /* v 0 after 8 shifts */
}

static unsigned char sorted(void) {
    unsigned int i, j, v, x = 12345;
    for (i = 0; i < 64; i++) { x = x * 25173u + 13849u; w[i] = x; }
    for (i = 1; i < 64; i++) {
        v = w[i]; j = i;
        while (j > 0 && w[j - 1] > v) { w[j] = w[j - 1]; j--; }
        w[j] = v;
    }
    for (i = 1; i < 64; i++) if (w[i - 1] > w[i]) return 0;
    return 1;
}

int main(void) {
    OUT[0] = crc32(msg, 9) == 0xCBF43926UL;
    OUT[1] = after() == 17;
    OUT[2] = count16() == 1200;
    OUT[3] = nested() == 63;
    OUT[4] = bits(0xB5) == 5 * 16 && bits(0) == 0 && bits(0xFF) == 8 * 16;
    OUT[5] = sorted();
    OUT[6] = 0xAA;
    return 0;
}
