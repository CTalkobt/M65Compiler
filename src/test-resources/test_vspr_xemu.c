/* test_vspr_xemu.c — <sprites.h>'s multiplexer (#849): vspr_*
 *
 * Two raster functions of the program's (lines 40 and 120) take copies of
 * the hardware sprites' registers: what the multiplexer has loaded by then.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] vspr_init: arguments out of range 0; 16 sprites on hardware
 *       sprites 0-7: 1; nothing shown before the first vspr_update
 *   [1] two rows of 8 (y 70 and 130): none dropped; at line 40 the
 *       hardware sprites have the first row (x, y, colour, the image's
 *       pointer, on), at line 120 the second
 *   [2] vspr_sort: the array in another order, sorted by y, the same rows;
 *       moved: the next frames show the new positions
 *   [3] overflow: 9 on one line, 8 shown and 1 dropped; rows 22 lines
 *       apart (one too few) dropped, 23 not; SPRITE_EXPAND_Y twice that
 *   [4] hidden sprites and negative positions left out (not counted);
 *       hardware sprites 2-4 only: the others as they were
 *   [5] the program's lines and the KERNAL's go on (clock())
 *   [6] vspr_done: its sprites off, nothing loaded any more
 *   [7] shown: hardware sprites 0-3, rows 23 lines apart (the closest),
 *       solid images, the screen blank but text row 7, which only the
 *       second row covers: the sprite-to-foreground collisions are the
 *       second row's ($0F), none with the first row alone
 *   [8] $AA sentinel
 */
#include <sprites.h>
#include <hw_raster.h>
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

typedef struct {
    unsigned char x[8], y[8], col[8], ptr[8], on, xh;
    unsigned int hits;
} snap_t;
static volatile snap_t sa, sb;

static vspr_t v[VSPR_MAX];

#pragma cc45 recurse
static void take(volatile snap_t *s) {
    unsigned char j;
    volatile unsigned char *pt = (volatile unsigned char *)(REG(0xD06C) | (REG(0xD06D) << 8));
    for (j = 0; j < 8; j++) {
        s->x[j] = REG(0xD000 + j * 2);
        s->y[j] = REG(0xD001 + j * 2);
        s->col[j] = REG(0xD027 + j) & 15;
        s->ptr[j] = pt[j * 2];
    }
    s->on = REG(0xD015);
    s->xh = REG(0xD010);
    s->hits++;
}

__interrupt void isr_a(void) { take(&sa); }
__interrupt void isr_b(void) { take(&sb); }

static void frames(unsigned char n) {
    while (n--) hw_raster_wait_vblank();
}

/* a row of 8 at y, sprites k..k+7: x 40 + 30 j, colour and image by k */
static void row(unsigned char k, unsigned char y) {
    unsigned char j;
    for (j = 0; j < 8; j++) {
        v[k + j].x = 40 + 30 * j + k;
        v[k + j].y = y;
        v[k + j].image = 0x100 + k + j;
        v[k + j].color = (k + j) & 15;
        v[k + j].flags = VSPR_VISIBLE;
    }
}

/* the snapshot has row k (y) on hardware sprites 0-7 */
static int has_row(volatile snap_t *s, unsigned char k, unsigned char y) {
    unsigned char j;
    for (j = 0; j < 8; j++) {
        if (s->y[j] != y) return 0;
        /* (which hardware sprite takes which: the one free first) */
    }
    for (j = 0; j < 8; j++) {
        unsigned char m, f = 0;
        for (m = 0; m < 8; m++)
            if (s->x[m] == (unsigned char)(40 + 30 * j + k) && s->col[m] == ((k + j) & 15) &&
                s->ptr[m] == (unsigned char)(k + j))
                f = 1;
        if (!f) return 0;
    }
    return 1;
}

static unsigned char bits(unsigned char m) {
    unsigned char n = 0;
    while (m) {
        n += m & 1;
        m >>= 1;
    }
    return n;
}

int main(void) {
    unsigned char i, d, ok;
    unsigned int h;
    clock_t c0;
    OUT[8] = 0;

    sprite_init();
    hw_raster_init();
    hw_raster_set_isr(40, isr_a);
    hw_raster_set_isr(120, isr_b);

    /* [0] */
    ok = !vspr_init(v, VSPR_MAX + 1, 0, 8) && !vspr_init(v, 16, 4, 5) && !vspr_init(v, 16, 0, 0) &&
         !vspr_init(0, 16, 0, 8);
    row(0, 70);
    row(8, 130);
    ok = ok && vspr_init(v, 16, 0, 8);
    frames(3);
    ok = ok && sa.on == 0 && sb.on == 0 && sa.hits >= 2;
    OUT[0] = ok;

    /* [1] */
    vspr_sort();
    d = vspr_update();
    frames(3);
    OUT[1] = d == 0 && sa.on == 0xFF && sb.on == 0xFF && has_row(&sa, 0, 70) && has_row(&sb, 8, 130);

    /* [2] the rows swapped in the array: sorted, the same on screen */
    row(0, 130);
    row(8, 70);
    vspr_sort();
    d = vspr_update();
    frames(3);
    ok = d == 0 && has_row(&sa, 8, 70) && has_row(&sb, 0, 130);
    for (i = 0; i < 8; i++) vspr_move(&v[i], v[i].x, 150);
    vspr_sort();
    vspr_update();
    frames(3);
    ok = ok && has_row(&sb, 0, 150) && has_row(&sa, 8, 70);
    OUT[2] = ok;

    /* [3] */
    row(0, 70);
    row(8, 200);
    v[8].y = 70;                        /* 9 on line 70 */
    vspr_sort();
    d = vspr_update();
    frames(3);
    ok = d == 1 && sa.on == 0xFF;
    row(8, 70 + 22);                    /* a line too close: all 8 dropped */
    vspr_sort();
    d = vspr_update();
    ok = ok && d == 8;
    row(8, 70 + 23);
    vspr_sort();
    d = vspr_update();
    ok = ok && d == 0;
    for (i = 0; i < 8; i++) v[i].flags |= VSPR_EXPAND_Y;
    vspr_sort();
    d = vspr_update();
    ok = ok && d == 8;
    row(8, 70 + 44);
    vspr_sort();
    d = vspr_update();
    ok = ok && d == 0;
    frames(3);
    ok = ok && has_row(&sb, 8, 70 + 44) && sb.on == 0xFF;
    OUT[3] = ok;

    /* [4] */
    row(0, 70);
    row(8, 130);
    v[0].flags = 0;
    v[1].x = -5;
    v[9].y = -1;
    ok = vspr_init(v, 16, 2, 3);        /* (the last one's sprites off) */
    REG(0xD000) = 0x55;                 /* hardware sprite 0: the program's */
    REG(0xD015) = 0x01;
    vspr_sort();
    d = vspr_update();
    frames(3);
    /* 13 left, 3 of each row shown: 7 dropped */
    ok = ok && d == 7 && (sa.on & 0x1C) == 0x1C && (sa.on & 0xE3) == 0x01 && sa.x[0] == 0x55;
    OUT[4] = ok;

    /* [5] */
    h = sb.hits;
    c0 = clock();
    frames(10);
    OUT[5] = sb.hits - h >= 9 && sb.hits - h <= 11 && clock() != c0;

    /* [6] */
    vspr_done();
    frames(2);
    ok = (REG(0xD015) & 0x1C) == 0 && (sb.on & 0x1C) == 0;
    row(0, 150);
    vspr_update();
    frames(3);
    ok = ok && sb.y[2] != 150 && sb.y[3] != 150 && sb.y[4] != 150;
    OUT[6] = ok;

    /* [7] */
    {
        unsigned char *scr = (unsigned char *)(REG(0xD060) | (REG(0xD061) << 8));
        unsigned int step = REG(0xD058) | (REG(0xD059) << 8), k;
        unsigned char *img = (unsigned char *)0xC200;
        for (k = 0; k < 25 * step; k++) scr[k] = 32;
        for (k = 0; k < step; k++) scr[7 * step + k] = 160;
        for (k = 0; k < 64; k++) img[k] = 0xFF;
        for (i = 0; i < 8; i++) {
            v[i].x = 60 + 30 * (i & 3);
            v[i].y = i < 4 ? 70 : 70 + 23;   /* lines 71-91, 94-114; row 7: 107-114 */
            v[i].image = VSPR_IMAGE(0xC200);
            v[i].color = 1;
            v[i].flags = i < 4 ? VSPR_VISIBLE : 0;
        }
        ok = vspr_init(v, 8, 0, 4);
        vspr_sort();
        d = vspr_update();
        frames(3);
        i = REG(0xD01F);            /* (read: cleared) */
        frames(2);
        ok = ok && d == 0 && REG(0xD01F) == 0;
        for (i = 4; i < 8; i++) v[i].flags = VSPR_VISIBLE;
        vspr_sort();
        d = vspr_update();
        frames(3);
        i = REG(0xD01F);            /* (read: cleared) */
        frames(2);
        ok = ok && d == 0 && REG(0xD01F) == 0x0F;
        vspr_done();
        OUT[7] = ok;
    }

    hw_raster_done();
    sprite_done();
    OUT[8] = 0xAA;
    return 0;
}
