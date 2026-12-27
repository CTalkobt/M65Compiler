/* test_cond32_xemu.c — 32-bit conditionals and in-place long operations
 * (#1243): x & K tested as a condition with K a byte's mask (the low byte's
 * and, bbr / bbs), a long and a constant or a zero-extended byte worked on
 * in its own base-page bytes (bytes the operand leaves alone skipped, and
 * &= clearing the rest), a shift's result going on the long's bytes before
 * the xor stored there
 *
 * Results at $C0C0 (01 = pass):
 *   [0] if (x & 1), (x & $80), (x & $FF), (x & $100: not one byte), the
 *       and's value used too (not narrowed); while (x & $40)
 *   [1] x ^= b, x |= b, x &= b for a byte b (the high bytes cleared)
 *   [2] x ^= K, x |= K, x &= K for constants with $00 and $FF bytes
 *   [3] x = (x >> 1) ^ K and x = (x >> 2) + K in both arms of ?:
 *   [4] the byte in the long's own bytes: x ^= (u8)x, x &= (u8)(x >> 8)
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define NI __attribute__((noinline))
typedef unsigned char u8;
typedef unsigned int u16;
typedef unsigned long u32;

volatile u32 vin = 0x89ABCDEFUL;
volatile u8 vb = 0xC3;

NI static u8 tests(u32 x) {
    u8 n = 0; u32 m;
    if (x & 1) n |= 1;
    if (x & 0x80) n |= 2;
    if (x & 0xFF) n |= 4;
    if (x & 0x100) n |= 8;
    if (x & 0x10) n |= 16;
    m = x & 0x0F;
    if (m) n += (u8)m;
    while (x & 0x40) { x >>= 1; n += 32; }
    return n;
}

NI static u32 bytes(u32 x, u8 b) {
    u32 a = x, c = x, d = x;
    a ^= b; c |= b; d &= b;
    return a + (c << 1) + (d << 3);
}

NI static u32 consts(u32 x) {
    u32 a = x, c = x, d = x;
    a ^= 0x00FF0012UL; c |= 0xFF000080UL; d &= 0x00FFFF0FUL;
    a ^= 0xFFUL; c |= 0x0000FF00UL; d &= 0xFFFFFF00UL;
    return a ^ (c >> 4) ^ (d << 2);
}

NI static u32 arms(u32 x, u8 n) {
    u32 a = x; u8 i;
    for (i = 0; i < n; i++)
        a = (a & 1) ? (a >> 1) ^ 0xEDB88320UL : (a >> 2) + 0x01234567UL;
    return a;
}

NI static u32 own(u32 x) {
    u32 a = x;
    a ^= (u8)a;
    a |= (u8)(a >> 16);
    a &= (u8)(a >> 8) | 0xFFFFFF00UL;
    return a;
}

int main(void) {
    u32 x = vin;
    OUT[0] = tests(x) == 126 && tests(0x00000140UL) == 44 && tests(0x7FFFFF7EUL) == 74;
    OUT[1] = bytes(x, vb) == 0x9D036F22UL && bytes(0xFFFFFFFFUL, 0) == 0xFFFFFFFDUL;
    OUT[2] = consts(x) == 0x840146FCUL && consts(0) == 0x0F0F0F15UL;
    OUT[3] = arms(x, 12) == 0x10FB3760UL;
    OUT[4] = own(x) == 0x89ABCD89UL && own(0x12345678UL) == 0x12345614UL;
    OUT[5] = 0xAA;
    return 0;
}
