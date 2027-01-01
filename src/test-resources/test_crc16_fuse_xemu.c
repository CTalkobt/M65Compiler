/* test_crc16_fuse_xemu.c — an int's (x << 1) ^ K a byte at a time, a byte
 * widened into its high byte, a bit branch's label in the flag tracking
 * (#1396)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] CRC-16/CCITT-FALSE of "123456789": 0x29B1 expected
 *   [1] CRC-16 of 256 bytes against a reference with no fused forms
 *   [2] x |= b << 8 and x ^= b << 8 over every byte value, low byte kept
 *   [3] (x << 1) ^ K with the value also used after: both results right
 *   [4] a loop on a bit test with A live after it: A's value kept
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned int crc16(const unsigned char *d, unsigned int n) {
    unsigned int crc = 0xFFFF, i;
    unsigned char j;
    for (i = 0; i < n; i++) {
        crc ^= (unsigned int)d[i] << 8;
        for (j = 8; j; j--) {
            if ((crc & 0x8000) != 0) crc = (crc << 1) ^ 0x1021;
            else crc <<= 1;
        }
    }
    return crc;
}

volatile unsigned int vk = 0x1021;
volatile unsigned char v8 = 8;

/* the same with the constant and the shift count read from volatiles */
static unsigned int crc16ref(const unsigned char *d, unsigned int n) {
    unsigned int crc = 0xFFFF, i, t;
    unsigned char j;
    for (i = 0; i < n; i++) {
        t = d[i];
        for (j = v8; j; j--) t = t + t;
        crc = crc ^ t;
        for (j = 8; j; j--) {
            t = crc;
            crc = crc + crc;
            if (t >= 0x8000) crc = crc ^ vk;
        }
    }
    return crc;
}

__attribute__((noinline)) unsigned int orhi(unsigned int x, unsigned char b) { x |= (unsigned int)b << 8; return x; }
__attribute__((noinline)) unsigned int xorhi(unsigned int x, unsigned char b) { x ^= (unsigned int)b << 8; return x; }

unsigned int sink;
__attribute__((noinline)) unsigned int shx(unsigned int x) {
    unsigned int y = (x << 1) ^ 0xA5C3;
    sink = x;
    return y;
}

volatile unsigned char flags = 0x80;
__attribute__((noinline)) unsigned char bitloop(unsigned char a, unsigned char n) {
    unsigned char c = 0;
    while (n) {
        if (flags & 0x80) c += a; else c -= a;
        n--;
        if (n == 3) flags = 0;
    }
    return c + a;
}

int main(void) {
    static unsigned char buf[256];
    static const unsigned char s[9] = {'1','2','3','4','5','6','7','8','9'};
    unsigned int k, ok;
    unsigned char i;
    for (i = 0; i < 6; i++) OUT[i] = 0;
    OUT[0] = crc16(s, 9) == 0x29B1 ? 1 : 2;
    for (k = 0; k < 256; k++) buf[k] = (unsigned char)(k * 73 + 5);
    OUT[1] = crc16(buf, 256) == crc16ref(buf, 256) ? 1 : 2;
    ok = 1;
    for (k = 0; k < 256; k++) {
        unsigned int x = 0x5A00u + (k ^ 0x33);
        if (orhi(x, (unsigned char)k) != (((x >> 8) | k) << 8 | (x & 0xFF))) ok = 0;
        if (xorhi(x, (unsigned char)k) != (((x >> 8) ^ k) << 8 | (x & 0xFF))) ok = 0;
    }
    OUT[2] = ok ? 1 : 2;
    OUT[3] = (shx(0x8123) == (unsigned int)(0x0246 ^ 0xA5C3) && sink == 0x8123) ? 1 : 2;
    OUT[4] = bitloop(5, 7) == (unsigned char)(5 * 4 - 5 * 3 + 5) ? 1 : 2;
    OUT[5] = 0xAA;
    return 0;
}
