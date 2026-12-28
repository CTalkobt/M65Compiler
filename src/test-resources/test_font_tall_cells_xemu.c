/* test_font_tall_cells_xemu.c — 8x16 full-colour and 16x16 nibble-colour
 * glyph sets for CHARY16 (font45 --fcm / --ncm --tall), against the same
 * font's 8-row sets (test_xemu.sh, build/test/fonttc):
 *   segf / segft   font45 --segments 7 --size 16 --bpp 2 --palette 1,3
 *                  --range 48-57 --fcm, and with --tall
 *   segn / segnt   the same, --ncm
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
 *   [5] $AA sentinel
 */
#include <font.h>
#include "segf.h"
#include "segft.h"
#include "segn.h"
#include "segnt.h"

#define OUT ((volatile unsigned char *)0xC0C0)
#define LIN(p) ((unsigned long)(unsigned int)(p))
#define SCREEN 0x40000UL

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

    OUT[5] = 0xAA;
    return 0;
}
