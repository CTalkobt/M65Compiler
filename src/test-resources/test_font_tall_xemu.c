/* test_font_tall_xemu.c — 8x16 characters (CHARY16): font45 --charset ... --tall
 * and <font.h>'s font_tall
 *
 * Built with tall.c: font45 convert tiny.txt --charset ascii --tall --name tall
 * (4096 bytes: character c's even rows at c * 8, its odd rows at 2048 + c * 8).
 * Results at $C0C0 (01 = pass):
 *   [0] the machine's character ROM ($FF7E000) saved, and tall copied there:
 *       read back by DMA, all 4096 bytes are tall's
 *   [1] A (65) in it: rows 0, 2, 4 (.##. #### #..#) at 65 * 8 and rows 1, 3
 *       (#..# #..#) at 2048 + 65 * 8
 *   [2] font_tall(1): $D07A bit 4 set, its bits 0-3 and 7 as they were
 *   [3] font_tall(0): bit 4 clear, the rest as they were
 *   [4] the saved character ROM put back: read back, the bytes saved
 *   [5] 01
 *   [6] $AA sentinel
 */
#include <font.h>
#include "tall.h"

#define OUT ((volatile unsigned char *)0xC0C0)
#define D07A (*(volatile unsigned char *)0xD07A)

static unsigned char saved[FONT_TALL_BYTES];
static unsigned char back[FONT_TALL_BYTES];

static unsigned long near_lin(const void *p) { return (unsigned long)(unsigned int)p; }

static void read_rom(void) { font_install(FONT_CHARROM, FONT_TALL_BYTES, near_lin(back)); }

static unsigned char same(const unsigned char *a, const unsigned char *b) {
    unsigned int i;
    for (i = 0; i < FONT_TALL_BYTES; i++)
        if (a[i] != b[i]) return 0;
    return 1;
}

int main(void) {
    unsigned char before, r, ok;
    unsigned int i;

    for (i = 0; i < 7; i++) OUT[i] = 0;

    font_install(FONT_CHARROM, FONT_TALL_BYTES, near_lin(saved));
    font_install(near_lin(tall), FONT_TALL_BYTES, FONT_CHARROM);
    read_rom();
    /* (the ROM's font is not all zero, so a copy that did nothing fails) */
    ok = same(back, tall);
    for (i = 0, r = 0; i < FONT_TALL_BYTES; i++) r |= saved[i];
    OUT[0] = ok && r ? 1 : 0;

    OUT[1] = back[65 * 8] == 0x60 && back[65 * 8 + 1] == 0xF0 && back[65 * 8 + 2] == 0x90 &&
             back[65 * 8 + 3] == 0 && back[2048 + 65 * 8] == 0x90 && back[2048 + 65 * 8 + 1] == 0x90 &&
             back[2048 + 65 * 8 + 2] == 0;

    before = D07A;
    font_tall(1);
    r = D07A;
    OUT[2] = (r & 0x10) && (r & 0x8F) == (before & 0x8F);
    font_tall(0);
    r = D07A;
    OUT[3] = !(r & 0x10) && (r & 0x8F) == (before & 0x8F);

    font_install(near_lin(saved), FONT_TALL_BYTES, FONT_CHARROM);
    read_rom();
    OUT[4] = same(back, saved);

    OUT[5] = 1;
    OUT[6] = 0xAA;
    return 0;
}
