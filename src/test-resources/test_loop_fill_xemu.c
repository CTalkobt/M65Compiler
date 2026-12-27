/* test_loop_fill_xemu.c — a counted loop filling a byte array with a constant
 * is one memset (#1244): the bytes filled, those beside them untouched, the
 * loop variable's final value kept
 *
 * Results at $C0C0 (01 = pass):
 *   [0] for (i = 0; i <= 8190; i++) g[i] = 1 (16-bit, <=), twice with
 *       different values; g[8191] untouched
 *   [1] a start that isn't 0 and < (i = 100; i < 300): g[99] and g[300]
 *       untouched, i == 300 afterwards
 *   [2] an 8-bit variable (unsigned char k = 3; k < 250), k == 250 after
 *   [3] a loop of fewer than 16 (left a loop), and one of exactly 16, in an
 *       array of 300 (one of 256 bytes or fewer is filled by sta g,x)
 *   [4] a function that made no calls before (now calls memset), its
 *       variables still right; a fill of 0
 *   [5] a signed int variable (signed int s = 10; s <= 60)
 *   [6] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef unsigned int u16;

#define SIZE 8190
u8 g[SIZE + 2];
u8 h[400];
u8 small[300];
volatile u8 seed = 7;

#define NI __attribute__((noinline))

NI static u8 big(void) {
    u16 i, bad = 0;
    g[SIZE + 1] = 0x5A;
    for (i = 0; i <= SIZE; i++) g[i] = 1;
    for (i = 0; i <= SIZE; i++) if (g[i] != 1) bad++;
    for (i = 0; i <= SIZE; i++) g[i] = 0xC3;
    for (i = 0; i <= SIZE; i++) if (g[i] != 0xC3) bad++;
    return bad == 0 && g[SIZE + 1] == 0x5A;
}

NI static u8 offset(void) {
    u16 i, bad = 0;
    for (i = 0; i < 400; i++) h[i] = (u8)(i + seed);
    for (i = 100; i < 300; i++) h[i] = 0x77;
    if (i != 300) return 0;
    for (i = 0; i < 400; i++) {
        u8 want = (i >= 100 && i < 300) ? 0x77 : (u8)(i + seed);
        if (h[i] != want) bad++;
    }
    return bad == 0;
}

NI static u8 bytevar(void) {
    u8 k; u16 i, bad = 0;
    for (i = 0; i < 256; i++) g[i] = 0x11;
    for (k = 3; k < 250; k++) g[k] = 0x22;
    if (k != 250) return 0;
    for (i = 0; i < 256; i++) if (g[i] != ((i >= 3 && i < 250) ? 0x22 : 0x11)) bad++;
    return bad == 0;
}

NI static u8 sizes(void) {
    u8 i, bad = 0;
    for (i = 0; i < 40; i++) small[i] = 0xEE;
    for (i = 2; i < 12; i++) small[i] = 0x01;    /* 10: a loop */
    for (i = 20; i < 36; i++) small[i] = 0x02;   /* 16: a fill */
    for (i = 0; i < 40; i++) {
        u8 want = (i >= 2 && i < 12) ? 0x01 : (i >= 20 && i < 36) ? 0x02 : 0xEE;
        if (small[i] != want) bad++;
    }
    return bad == 0 && i == 40;
}

NI static u16 leaf(u16 a, u16 b) {
    u16 i, x = a * 3, y = b ^ 0x5555;
    for (i = 10; i < 210; i++) h[i] = 0;
    return x + y + i + h[9] + h[10] + h[209];
}

NI static u8 signedvar(void) {
    signed int s; u16 i, bad = 0;
    for (i = 0; i < 100; i++) small[i % 40] = 0;
    for (i = 0; i < 100; i++) h[i] = 0x33;
    for (s = 10; s <= 60; s++) h[s] = 0x44;
    if (s != 61) return 0;
    for (i = 0; i < 100; i++) if (h[i] != ((i >= 10 && i <= 60) ? 0x44 : 0x33)) bad++;
    return bad == 0;
}

int main(void) {
    u16 i;
    OUT[0] = big();
    OUT[1] = offset();
    OUT[2] = bytevar();
    OUT[3] = sizes();
    for (i = 0; i < 400; i++) h[i] = 9;
    OUT[4] = leaf((u16)seed * 100, 0x1234) == (u16)(2100 + (0x1234 ^ 0x5555) + 210 + 9 + 0 + 0);
    OUT[5] = signedvar();
    OUT[6] = 0xAA;
    return 0;
}
