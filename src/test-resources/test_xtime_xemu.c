/* test_xtime_xemu.c — a byte's top bit times a constant, ((x >> 7) & 1) * K
 * (AES's xtime), computed as the byte's sign mask and K; a signed byte
 * shifted right by 7, its sign mask without shifts (#1338)
 *
 * Results at $C0C0 (01 = pass), each for every byte x:
 *   +0 (x << 1) ^ (((x >> 7) & 1) * 0x1b): AES's xtime
 *   +1 (x >> 7) * 0x1b, without the & 1
 *   +2 the constants 0x8d (top bit set) and 1
 *   +3 (signed char)x >> 7 as a signed char: 0 or -1
 *   +4 the product kept in an int (not narrowed): 0 or 0x11b
 *   +5 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;

static u8 xtime(u8 x) { return (x << 1) ^ (((x >> 7) & 1) * 0x1b); }
static u8 top27(u8 x) { return (x >> 7) * 0x1b; }
static u8 top8d(u8 x) { return ((x >> 7) & 1) * 0x8d; }
static u8 top1(u8 x) { return ((x >> 7) & 1) * 1; }
static signed char sgn(signed char x) { return x >> 7; }
static unsigned int wide(u8 x) { return ((x >> 7) & 1) * 0x11b; }

volatile u8 vx;

int main(void) {
    u8 r[5] = {1, 1, 1, 1, 1};
    unsigned int n;
    for (n = 0; n < 256; n++) {
        u8 x, hi;
        vx = (u8)n;
        x = vx;
        hi = (x & 0x80) != 0;
        if (xtime(x) != (u8)(hi ? (u8)(x << 1) ^ 0x1b : (u8)(x << 1))) r[0] = 0;
        if (top27(x) != (hi ? 0x1b : 0)) r[1] = 0;
        if (top8d(x) != (hi ? 0x8d : 0) || top1(x) != hi) r[2] = 0;
        if (sgn((signed char)x) != (hi ? -1 : 0)) r[3] = 0;
        if (wide(x) != (hi ? 0x11bu : 0u)) r[4] = 0;
    }
    for (n = 0; n < 5; n++) OUT[n] = r[n];
    OUT[5] = 0xAA;
    return 0;
}
