/* test_sign_shift_xemu.c — a sign test as the shift's carry, a loop's
 * transfer before its label, dead stores to locals (#1388, #1390)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] CRC-8 (poly $1D) of 64 bytes: 0xA3 expected
 *   [1] c & 0x80 ? (c << 1) ^ K : c << 1 over every byte value vs a table-free reference
 *   [2] the same with the result stored elsewhere and the value used after the loop
 *   [3] a local set again before it is read: the other locals' values intact
 *   [4] a local read after the loop: its last value kept
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char crc8(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, j; unsigned int i;
    for (i = 0; i < n; i++) {
        c ^= d[i];
        for (j = 8; j; j--) { if (c & 0x80) c = (c << 1) ^ 0x1d; else c <<= 1; }
    }
    return c;
}

__attribute__((noinline)) unsigned char step(unsigned char c) {
    if ((c & 0x80) != 0) c = (unsigned char)((c << 1) ^ 0x1d); else c = (unsigned char)(c << 1);
    return c;
}

static unsigned char ref(unsigned char c) {
    unsigned char hi = c >= 128;
    c = (unsigned char)(c + c);
    return hi ? (unsigned char)(c ^ 0x1d) : c;
}

unsigned char sink[4];

__attribute__((noinline)) unsigned char steps(unsigned char c, unsigned char n) {
    unsigned char out = 0;
    while (n--) { if (c & 0x80) { c = (c << 1) ^ 0x07; } else { c <<= 1; } out += c; }
    sink[0] = c;
    return out;
}

int g;
__attribute__((noinline)) int dead(int n) {
    int a, b = 0, i;
    for (i = 0; i < n; i++) { a = 3; b = a * g + i; g = b + 1; a = 7 * (b - n) - i; }
    return b;
}
__attribute__((noinline)) int live(int n) {
    int a = 0, i;
    for (i = 0; i < n; i++) { a = 7 * (g - n) - i; g++; }
    return a;
}

int main(void) {
    static unsigned char buf[64];
    unsigned char i, ok;
    unsigned int k;
    for (i = 0; i < 64; i++) buf[i] = (unsigned char)(i * 37 + 11);
    for (i = 0; i < 6; i++) OUT[i] = 0;

    OUT[0] = crc8(buf, 64) == 0xA3;

    ok = 1;
    for (k = 0; k < 256; k++) if (step((unsigned char)k) != ref((unsigned char)k)) ok = 0;
    OUT[1] = ok;

    {   /* reference for steps */
        unsigned char c = 0xC3, n = 9, out = 0, t;
        while (n--) { t = (unsigned char)(c + c); c = c >= 128 ? (unsigned char)(t ^ 0x07) : t; out = (unsigned char)(out + c); }
        OUT[2] = steps(0xC3, 9) == out && sink[0] == c;
    }

    g = 5;
    {   /* dead(4) by hand: b = 3 * g + i; g = b + 1 */
        int gg = 5, b = 0, j;
        for (j = 0; j < 4; j++) { b = 3 * gg + j; gg = b + 1; }
        g = 5;
        OUT[3] = dead(4) == b && g == gg;
    }

    g = 10;
    OUT[4] = live(3) == 7 * (12 - 3) - 2 && g == 13;

    OUT[5] = 0xAA;
    return 0;
}
