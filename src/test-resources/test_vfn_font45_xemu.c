/* test_vfn_font45_xemu.c — font45 --vfn's files drawn by <tgi.h>
 *
 * Run with a D81 in drive 8 holding three files font45 made, as USR files
 * (tgi_load_vectorfont opens "rb", a USR file):
 *   TINY.VFN  tiny.txt filled with strokes (A, B, I)
 *   BDF.VFN   tiny.bdf filled (A, and j below the baseline)
 *   HER.VFN   tiny.jhf's strokes (H, I, J from code 72; --first 72)
 *   FUTURAL.VFN  the library's futural.vfn (lib/build/fonts, from the Hershey fonts; #1286)
 * and the same two bitmap fonts as <font.h> fonts (1 bpp, fixed, ASCII), the
 * pixels to compare with: tinyf, bdff.
 * Results at $C0C0 (01 = pass):
 *   [0] the three files loaded (tgi_load_vectorfont), their top
 *   [1] TINY.VFN: each glyph drawn at scale 1 is its bitmap, pixel for pixel
 *       (set and clear), as the text cursor's advance its width
 *   [2] BDF.VFN: the same, the descender below the baseline
 *   [3] HER.VFN: "HIJ" — H's two uprights and bar, I and J's upright, the
 *       pixels between them clear; the cursor after the three widths
 *   [4] HER.VFN at text scale 2: H's points twice as far from the cursor
 *   [5] FUTURAL.VFN: loaded, its top 25; "I" — one upright 4 in from the cursor, 21 high
 *       from the baseline, nothing beside it; the cursor after its width, 8
 *   [6] 01
 *   [7] $AA sentinel
 */
#include <tgi.h>
#include <tgi/tgi-kernel.h>
#include "tinyf.h"
#include "bdff.h"

#define OUT ((volatile unsigned char *)0xC0C0)

static const tgi_vectorfont *tiny, *bdf, *her;

static unsigned char t_load(void) {
    tiny = tgi_load_vectorfont("tiny.vfn");
    bdf = tgi_load_vectorfont("bdf.vfn");
    her = tgi_load_vectorfont("her.vfn");
    if (!tiny || !bdf || !her) return 0;
    /* top: the highest point above the baseline (tiny: rows 0-4 above it, so 4) */
    return tiny->top == 4 && her->top == 21;
}

/* the glyph of code c in a <font.h> font (fixed, 1 bpp): pixel (x, r) */
static unsigned char bit(const unsigned char *f, unsigned char c, unsigned char x, unsigned char r) {
    unsigned int at = 12 + (unsigned int)(c - f[5]) * f[3] * f[10] + (unsigned int)r * f[10] + (x >> 3);
    return (f[at] >> (7 - (x & 7))) & 1;
}

/* every glyph of the font drawn at (40, 60) and compared with the bitmap: the
 * bitmap's row r is at y = 60 - baseline + 1 + r (its feet on the baseline,
 * the vector font's y 0) */
static unsigned char same(const tgi_vectorfont *vf, const unsigned char *f) {
    unsigned char c, x, r;
    for (c = f[5]; c <= f[6]; c++) {
        if (c < 0x21 || c > 0x7E || !vf->widths[c - TGI_VF_FIRSTCHAR]) continue;
        tgi_clear();
        tgi_install_vectorfont(vf);
        tgi_settextstyle(0x100, 0x100, TGI_TEXT_HORIZONTAL, TGI_FONT_VECTOR);
        tgi_gotoxy(40, 60);
        tgi_vectorchar(c);
        for (r = 0; r < f[3]; r++)
            for (x = 0; x < f[9] + 2; x++) {
                unsigned char want = x < f[9] ? bit(f, c, x, r) : 0;
                unsigned char got = tgi_getpixel(40 + x, 60 - f[4] + 1 + r) == TGI_COLOR_WHITE;
                if (want != got) return 0;
            }
        /* nothing above or below the glyph's rows */
        for (x = 0; x < f[9]; x++)
            if (tgi_getpixel(40 + x, 60 - f[4]) || tgi_getpixel(40 + x, 60 - f[4] + 1 + f[3])) return 0;
    }
    return 1;
}

static unsigned char t_tiny(void) {
    char s[2] = {0, 0};
    if (!same(tiny, tinyf)) return 0;
    /* the cursor moves by the width: A is 4 wide */
    tgi_install_vectorfont(tiny);
    tgi_settextstyle(0x100, 0x100, TGI_TEXT_HORIZONTAL, TGI_FONT_VECTOR);
    s[0] = 'A';
    tgi_outtextxy(10, 20, s);
    return tgi_curx == 14;
}

static unsigned char t_bdf(void) {
    return same(bdf, bdff);
}

static unsigned char on(int x, int y) {
    return tgi_getpixel(x, y) == TGI_COLOR_WHITE;
}

static unsigned char t_hershey(void) {
    unsigned char i;
    tgi_clear();
    tgi_install_vectorfont(her);
    tgi_settextstyle(0x100, 0x100, TGI_TEXT_HORIZONTAL, TGI_FONT_VECTOR);
    tgi_outtextxy(40, 100, "HIJ");   /* (PETSCII, as ASCII: the font's H I J) */
    /* H: x 41 and 49 from y 79 to 100, the bar at y 89; I at 50 + 4, J at 58 + 4 */
    for (i = 0; i <= 21; i++)
        if (!on(41, 100 - i) || !on(49, 100 - i) || !on(54, 100 - i) || !on(62, 100 - i)) return 0;
    for (i = 41; i <= 49; i++)
        if (!on(i, 89)) return 0;
    if (on(45, 95) || on(45, 80) || on(51, 90) || on(58, 90) || on(41, 101) || on(41, 78)) return 0;
    return tgi_curx == 66;
}

static unsigned char t_scale(void) {
    tgi_clear();
    tgi_install_vectorfont(her);
    tgi_settextstyle(0x200, 0x200, TGI_TEXT_HORIZONTAL, TGI_FONT_VECTOR);
    tgi_outtextxy(40, 150, "H");
    /* (1,21)-(1,0) at 2x: x 42 from y 108 to 150; the bar (1,11)-(9,11): y 128 from x 42 to 58 */
    return on(42, 108) && on(42, 150) && on(58, 108) && on(42, 128) && on(58, 128) && on(50, 128) &&
           !on(50, 140) && tgi_curx == 60;
}

static unsigned char t_shipped(void) {
    unsigned char i;
    const tgi_vectorfont *fut = tgi_load_vectorfont("futural.vfn");
    if (!fut || fut->top != 25) return 0;
    tgi_clear();
    tgi_install_vectorfont(fut);
    tgi_settextstyle(0x100, 0x100, TGI_TEXT_HORIZONTAL, TGI_FONT_VECTOR);
    tgi_outtextxy(40, 100, "I");
    for (i = 0; i <= 21; i++)
        if (!on(44, 100 - i)) return 0;
    if (on(44, 101) || on(44, 78) || on(43, 90) || on(45, 90)) return 0;
    return tgi_curx == 48;
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 7; i++) OUT[i] = 0;
    OUT[7] = 0xAA;
    OUT[0] = t_load();
    if (OUT[0] && tgi_install(tgi_static_stddrv) == TGI_ERR_OK) {
        tgi_init();
        OUT[1] = t_tiny();
        OUT[2] = t_bdf();
        OUT[3] = t_hershey();
        OUT[4] = t_scale();
        OUT[5] = t_shipped();
        tgi_uninstall();
    }
    OUT[6] = 1;
    return 0;
}
