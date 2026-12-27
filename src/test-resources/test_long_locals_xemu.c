/* test_long_locals_xemu.c — long locals kept in the base page (#1242): a
 * leaf function's long in the register pool, the values stored into it
 * computed on its bytes, and/or/xor with a base-page operand as andq / orq /
 * eorq, shifts by 1-3 on its own bytes as aslq / lsrq / asrq
 *
 * Results at $C0C0 (01 = pass):
 *   [0] crc32 over 256 bytes, bitwise (x = (x & 1) ? (x >> 1) ^ K : x >> 1)
 *   [1] x op= y for and, or, xor, +, -, ~, -, >> 1..3, << 1..3, signed >>
 *   [2] a value defined in both arms of ?: and stored into the long; an arm
 *       that reads the long after computing the new value
 *   [3] the long read between a value's definition and its store into it
 *       (t = x + 5; y = x ^ t; x = t): the old value seen
 *   [4] the long as the right operand (x = y - x, x = K >> x's count), a
 *       shift by a variable count
 *   [5] a function that makes calls, its longs kept over them
 *   [6] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef unsigned int u16;
typedef unsigned long u32;
typedef signed long s32;

volatile u16 seed = 20;
volatile u32 vin = 0x12345678UL;
u8 buf[256];

#define NI __attribute__((noinline))
NI static u32 crc32(const u8 *p, u16 n) {
    u32 c = 0xFFFFFFFFUL; u8 b;
    while (n--) {
        c ^= *p++;
        for (b = 0; b < 8; b++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
    }
    return ~c;
}

NI static u32 ops(u32 x, u32 y) {
    u32 a = x; u8 i;
    for (i = 0; i < 5; i++) {
        a ^= y; a += 0x01010101UL; a &= 0xF7FFFFFEUL; a |= 0x00100001UL;
        a -= y >> 3; a >>= 1; a <<= 2; a >>= 3; a <<= 1; a = ~a; a += i;
    }
    a = -a;
    return a;
}

NI static s32 sops(s32 x) {
    s32 a = x; u8 i;
    for (i = 0; i < 3; i++) { a >>= 1; a -= 0x10000000L; a >>= 3; a >>= 2; }
    return a;
}

NI static u32 arms(u32 x, u8 n) {
    u32 a = x; u8 i;
    for (i = 0; i < n; i++)
        a = (i & 1) ? (a >> 2) ^ 0xA5A5A5A5UL : (a << 1) + a;
    return a;
}

NI static u32 between(u32 x, u32 *py) {
    u32 a = x, y, t;
    t = a + 5;
    y = a ^ t;
    a = t;
    *py = y;
    return a;
}

NI static u32 rightop(u32 x, u32 y, u8 n) {
    u32 a = x;
    a = y - a;
    a = a >> n;
    a = 0x80000000UL >> (u8)(a & 7);
    a = (y << n) - a;
    return a;
}

NI static u32 helper(u32 v) { return v * 3 + 1; }

NI static u32 caller(u32 x) {
    u32 a = x, b = x ^ 0xFFFF0000UL;
    a = helper(a);
    b ^= a;
    a = helper(b) + a;
    return a ^ b;
}

int main(void) {
    u16 i; u32 y;
    for (i = 0; i < 256; i++) buf[i] = (u8)(i * 7 + seed);
    OUT[0] = crc32(buf, 256) == 0x11EA6F83UL;
    OUT[1] = ops(vin, 0x0F0F1234UL) == 0x1F6EB033UL && sops((s32)vin | 0x80000000L) == (s32)0xFF7DDC8DUL;
    OUT[2] = arms(vin, 9) == 0x9C66F6C5UL;
    OUT[3] = between(vin, &y) == 0x1234567DUL && y == 0x00000005UL;
    OUT[4] = rightop(vin, 0x01000000UL, (u8)(seed - 15)) == 0x18000000UL;
    OUT[5] = caller(vin) == 0x13F6578CUL;
    OUT[6] = 0xAA;
    return 0;
}
