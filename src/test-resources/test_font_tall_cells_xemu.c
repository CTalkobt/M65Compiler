/* test_font_tall_cells_xemu.c — 8x16 full-colour and 16x16 nibble-colour
 * glyph sets for CHARY16 (font45 --fcm / --ncm --tall), against the same
 * font's 8-row sets (test_xemu.sh, build/test/fonttc):
 *   segf / segft   font45 --segments 7 --size 16 --bpp 2 --palette 1,3
 *                  --range 48-57 --fcm, and with --tall
 *   segn / segnt   the same, --ncm
 *   segb           the same font for drawing (--bpp 2, no glyph set)
 * A tall set's cell is two characters, its even rows then its odd rows (the
 * VIC-IV takes the next glyph on a row's second raster line with CHARY16).
 *
 * Results at $C0C0 (01 = pass):
 *   [0] font_from of a tall FCM set: FONT_TALL, 16 rows, 2 x 1 cells
 *   [1] font_put_cells: each cell's first character, two apart, the
 *       glyph after per * 2 characters on; the column after
 *   [2] the FCM characters: cell character 2k + p, row r = the 8-row set's
 *       pixel row 2r + p (every digit, both columns)
 *   [3] the same for NCM (16 pixels a row, nibbles)
 *   [4] font_put_cells with a tall NCM set: one character a glyph, two apart
 *   [5] font_draw_fcm with font_draw_tall(1), numbered down the columns,
 *       y 3 (two cell rows): every pixel as the 8-row drawing's
 *   [6] font_draw_ncm the same, numbered along the rows; font_draw_tall(0)
 *       back to the 8-row layout
 *   [7] $AA sentinel
 */
#include <font.h>
#include "segf.h"
#include "segft.h"
#include "segn.h"
#include "segnt.h"
#include "segb.h"
#include <dma.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define LIN(p) ((unsigned long)(unsigned int)(p))
#define SCREEN 0x40000UL
#define CH 0x41000UL             /* 8-row characters */
#define CT 0x42000UL             /* tall ones */
#define CT2 0x43000UL

static unsigned char at(unsigned long a) { return *(const unsigned char __far *)a; }
static unsigned int at16(unsigned long a) { return at(a) | ((unsigned int)at(a + 1) << 8); }

/* the tall set's character pixel rows against the plain set's: rowBytes a
 * row (8 FCM, 8 NCM: 16 nibbles), cols characters across a glyph */
static unsigned char same(const font_t *p, const font_t *t, unsigned char rowBytes) {
    unsigned char c, cx, r, half, b;
    unsigned int pg = p->cols * p->rows, tg = t->cols * t->rows * 2;   /* characters a glyph */
    for (c = 0; c <= p->last - p->first; c++)
        for (cx = 0; cx < p->cols; cx++)
            for (half = 0; half < 2; half++)
                for (r = 0; r < 8; r++) {
                    unsigned char y = r * 2 + half;                    /* the pixel row */
                    /* plain: column cx's characters down, y / 8 of them, row y % 8 */
                    unsigned long pa = p->glyphs + ((unsigned long)(c * pg + cx * p->rows + (y >> 3)) << 6) + (y & 7) * rowBytes;
                    unsigned long ta = t->glyphs + ((unsigned long)(c * tg + cx * 2 + half) << 6) + r * rowBytes;
                    for (b = 0; b < rowBytes; b++)
                        if (at(pa + b) != at(ta + b)) return 0;
                }
    return 1;
}

/* a pixel of an FCM (ncm 0) or NCM drawing: the character, its byte */
static unsigned char px(unsigned long chars, unsigned int ch, unsigned char row, unsigned char x, unsigned char ncm) {
    unsigned char b = at(chars + ((unsigned long)ch << 6) + row * 8 + (ncm ? (x & 15) >> 1 : x & 7));
    return ncm ? ((x & 1) ? b >> 4 : b & 15) : b;
}

/* the 8-row drawing against the tall one, 32 x 32 pixels: down the columns
 * (strip8 / stript characters a column) or along the rows (-strip) */
static unsigned char samedraw(unsigned char ncm, signed int strip8, signed int stript) {
    unsigned char x, y, cw = ncm ? 16 : 8;
    unsigned int lit = 0;
    unsigned int c8, ct;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 32; x++) {
            unsigned char cx = x / cw, a, b;
            if (strip8 > 0) {
                c8 = cx * strip8 + (y >> 3);
                ct = cx * stript + (y >> 4) * 2 + (y & 1);
            } else {
                c8 = (y >> 3) * -strip8 + cx;
                ct = (y >> 4) * -stript + cx * 2 + (y & 1);
            }
            a = px(CH, c8, y & 7, x, ncm);
            b = px(CT, ct, (y >> 1) & 7, x, ncm);
            if (a != b) return 0;
            if (a) lit++;
        }
    return lit > 20;      /* (something drawn) */
}

int main(void) {
    font_t f, ft, n, nt;
    unsigned char ok, col;
    unsigned int base;
    unsigned char i;
    for (i = 0; i < 8; i++) OUT[i] = 0;

    /* [0] */
    ok = font_from(&ft, LIN(segft)) && font_from(&f, LIN(segf)) &&
         (ft.flags & FONT_TALL) && !(f.flags & FONT_TALL) && (ft.flags & FONT_FCM) &&
         ft.height == 16 && ft.cols == 2 && ft.rows == 1 && f.cols == 2 && f.rows == 2;
    OUT[0] = ok;

    /* [1] "01" at column 3, row 1 of an 80-column 16-bit screen */
    base = (unsigned int)(ft.glyphs >> 6);
    col = font_put_cells(&ft, SCREEN, 160, 3, 1, "01");
    ok = col == 7 &&
         at16(SCREEN + 160 + 6) == base && at16(SCREEN + 160 + 8) == base + 2 &&
         at16(SCREEN + 160 + 10) == base + 4 && at16(SCREEN + 160 + 12) == base + 6 &&
         at16(SCREEN + 320 + 6) != base + 1;          /* (one screen row a cell) */
    OUT[1] = ok;

    /* [2] */
    OUT[2] = same(&f, &ft, 8);

    /* [3] */
    ok = font_from(&nt, LIN(segnt)) && font_from(&n, LIN(segn)) && (nt.flags & FONT_TALL) && (nt.flags & FONT_NCM) &&
         nt.cols == 1 && nt.rows == 1 && n.rows == 2 && same(&n, &nt, 8);
    OUT[3] = ok;

    /* [4] */
    base = (unsigned int)(nt.glyphs >> 6);
    col = font_put_cells(&nt, SCREEN, 160, 0, 4, "908");
    ok = col == 3 && at16(SCREEN + 640) == base + 18 && at16(SCREEN + 642) == base && at16(SCREEN + 644) == base + 16;
    OUT[4] = ok;

    /* [5] '8' at x 3, y 3 (rows 3-18: both cell rows), 4 characters a column (8-row) / 4 (tall: 2 cells) */
    font_from(&f, LIN(segb));
    dma_fill_far(CH, 0x1000, 0);
    dma_fill_far(CT, 0x1000, 0);
    font_draw_fcm(&f, CH, 4, 3, 3, "8");
    font_draw_tall(1);
    font_draw_fcm(&f, CT, 4, 3, 3, "8");
    font_draw_tall(0);
    OUT[5] = samedraw(0, 4, 4);

    /* [6] NCM along the rows: 2 characters a row (8-row), 4 (tall: 2 cells) */
    dma_fill_far(CH, 0x1000, 0);
    dma_fill_far(CT, 0x1000, 0);
    dma_fill_far(CT2, 0x1000, 0);
    font_draw_ncm(&f, CH, -2, 5, 3, "4");
    font_draw_tall(1);
    font_draw_ncm(&f, CT, -4, 5, 3, "4");
    font_draw_tall(0);
    font_draw_ncm(&f, CT2, -2, 5, 3, "4");      /* (off again: as CH) */
    ok = samedraw(1, -2, -4);
    for (i = 0; i < 255 && ok; i++)
        if (at(CH + i) != at(CT2 + i)) ok = 0;
    OUT[6] = ok;

    OUT[7] = 0xAA;
    return 0;
}
