/* test_videomode_xemu.c — <conio.h>'s videomode and the far heap keeping the
 * KERNAL's 80 x 50 screen ($40000-$41FFF) while it is shown, and the
 * regions the KERNAL's masks show in use
 *
 * Results at $C0C0 (01 = pass):
 *   [0] videomode(VIDEOMODE_80x50): the mode before (80 x 25, the start-up
 *       screen), 80 columns and 50 rows (screensize), cputs at the home
 *       position (the KERNAL's mask $02A5 is not checked: xemu's ROM,
 *       V920413, predates it; the far heap keeps the screen regardless)
 *   [1] far_malloc in bank 4: nothing in $40000-$41FFF however much is
 *       taken (4 KB blocks: 14, $42000-$4FFFF); the screen's characters still there after the blocks are
 *       filled by DMA
 *   [2] a region the KERNAL marks in use (graphics_alloc5 bit 3: $56000-
 *       $57FFF, set before the bank's first use) not given out in bank 5
 *   [3] videomode(VIDEOMODE_40x25) / (VIDEOMODE_80x25): the mode before,
 *       the size; the same mode again: nothing done, the mode returned; out
 *       of 80 x 50 the screen's 8 KB given back to the far heap (two more
 *       4 KB blocks, in $40000-$41FFF)
 *   [4] another mode: VIDEOMODE_ERROR, the screen unchanged
 *   [5] $AA sentinel
 */
#include <conio.h>
#include <far_ptr.h>
#include <dma.h>
#include <stdio.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

static unsigned char size_is(unsigned char w, unsigned char h) {
    unsigned char x, y;
    screensize(&x, &y);
    return x == w && y == h;
}

static unsigned char outside(unsigned long a, unsigned long n, unsigned long first, unsigned long last) {
    return a + n - 1 < first || a > last;
}

int main(void) {
    unsigned char ok, i;
    far_ptr_t p;
    unsigned long a;

    /* [0] */
    REG(0x02AE) |= 0x08;                /* graphics_alloc5: $56000-$57FFF (for [2]) */
    ok = videomode(VIDEOMODE_80x50) == VIDEOMODE_80x25;
    ok = ok && size_is(80, 50) && REG(0xD07B) == 49;
    ok = ok && wherex() == 0 && wherey() == 0;
    cputs("80X50");
    ok = ok && cpeekc() == ' ' && wherex() == 5;
    OUT[0] = ok;

    /* [1] bank 4 taken in 4 KB blocks until it is full */
    ok = 1;
    for (i = 0; i < 40; i++) {
        p = far_malloc(4096, BANK4);
        if (far_is_null(p)) break;
        a = far_to_linear(p);
        if (!outside(a, 4096, 0x40000UL, 0x41FFFUL)) ok = 0;
        dma_fill_far(a, 4096, 0x55);
    }
    ok = ok && i == 14;                 /* 56 KB: 64 less the screen's 8 */
    gotoxy(0, 0);
    ok = ok && cpeekc() == '8';
    OUT[1] = ok;

    /* [2] bank 5: the region marked in use kept */
    ok = 1;
    for (i = 0; i < 40; i++) {
        p = far_malloc(4096, BANK5);
        if (far_is_null(p)) break;
        a = far_to_linear(p);
        if (!outside(a, 4096, 0x56000UL, 0x57FFFUL)) ok = 0;
    }
    ok = ok && i >= 10;
    OUT[2] = ok;

    /* [3] */
    ok = videomode(VIDEOMODE_40x25) == VIDEOMODE_80x50 && size_is(40, 25);
    ok = ok && videomode(VIDEOMODE_40COL) == VIDEOMODE_40x25 && size_is(40, 25);
    ok = ok && videomode(VIDEOMODE_80x25) == VIDEOMODE_40x25 && size_is(80, 25);
    for (i = 0; i < 3; i++) {
        p = far_malloc(4096, BANK4);
        if (far_is_null(p)) break;
        if (outside(far_to_linear(p), 4096, 0x40000UL, 0x41FFFUL)) ok = 0;
    }
    ok = ok && i == 1;                  /* 8 KB less the heap's first page: one 4 KB block and the rest */
    OUT[3] = ok;

    /* [4] */
    cputsxy(0, 0, "KEPT");
    ok = videomode(0x42) == VIDEOMODE_ERROR && size_is(80, 25);
    gotoxy(0, 0);
    ok = ok && cpeekc() == 'K';
    OUT[4] = ok;

    OUT[5] = 0xAA;
    return 0;
}
