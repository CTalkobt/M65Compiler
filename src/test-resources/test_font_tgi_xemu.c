/* test_font_tgi_xemu.c — <font.h>'s font_draw_tgi (#656) with fonts font45
 * made from src/test-resources/font45/tiny.txt (test_xemu.sh: tiny.c, a
 * proportional 1-bit font, tiny2.c, a 2-bit one)
 *
 * What font_draw_tgi puts on the screen is compared, pixel by pixel over the
 * text's box, with what font_draw_bitmap (tested on its own) draws into a
 * buffer: each pixel the reference's colour, or 0 where it has none or the
 * clip / the screen's edge leaves it out.
 *   [0] mega65-bp320.tgi (the planes written a run at a time): "ABIA",
 *       font_ramp(0xA5, 1) (a colour on every other plane), the x returned
 *   [1] the 2-bit font, font_ramp(16, 3): three colours
 *   [2] font_clip: a rectangle inside the text; the TGI colour and the clip
 *       as they were after it
 *   [3] the screen's edges: x past the right edge, a negative x and y
 *   [4] mega65-fcm.tgi (tgi_setpixel a pixel at a time): the same as [0]
 *   [5] mega65-bp640.tgi: 4 planes, x past 320
 *   [6] a glyph set (FONT_FCM) is not drawn
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */
#include <font.h>
#include <tgi.h>
#include <string.h>
#include "tiny.h"
#include "tiny2.h"

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
#define LIN(a) ((unsigned long)(unsigned int)(a))
#define W 64
#define H 8

extern signed int _font_clipv[4];

static font_t f, f2;
static unsigned char ref[W * H];

/* what font_draw_tgi(fn, x, y, s) should leave in the box (x, y)-(x+W-1,
 * y+H-1) inside (cx0, cy0)-(cx1, cy1): 1 when it does */
static unsigned char same(const font_t *fn, signed int x, signed int y, const char *s,
                          signed int cx0, signed int cy0, signed int cx1, signed int cy1) {
    signed int i, j, mx = (signed int)tgi_getmaxx(), my = (signed int)tgi_getmaxy();
    memset(ref, 0, sizeof ref);
    font_draw_bitmap(fn, LIN(ref), W, 0, 0, s);
    for (j = 0; j < H; j++)
        for (i = 0; i < W; i++) {
            signed int px = x + i, py = y + j;
            unsigned char want;
            if (px < 0 || py < 0 || px > mx || py > my) continue;
            want = (px >= cx0 && px <= cx1 && py >= cy0 && py <= cy1) ? ref[j * W + i] : 0;
            if (tgi_getpixel(px, py) != want) return 0;
        }
    return 1;
}

int main(void) {
    unsigned char i, ok;
    signed int r;
    for (i = 0; i < 8; i++) RESULT(i) = 0;
    font_from(&f, LIN(tiny));
    font_from(&f2, LIN(tiny2));

    /* [0] */
    tgi_install(tgi_static_bp320);
    tgi_init();
    tgi_setcolor(7);
    font_ramp(0xA5, 1);
    r = font_draw_tgi(&f, 10, 20, "ABIA");
    ok = r == 10 + (signed int)font_width(&f, "ABIA") && same(&f, 10, 20, "ABIA", 0, 0, 319, 199) &&
         tgi_getcolor() == 7;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    tgi_clear();
    font_ramp(16, 3);
    font_draw_tgi(&f2, 30, 40, "\xC1\xC1");
    ok = same(&f2, 30, 40, "\xC1\xC1", 0, 0, 319, 199);
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    tgi_clear();
    font_ramp(0xA5, 1);
    font_clip(12, 21, 17, 23);
    font_draw_tgi(&f, 10, 20, "ABIA");
    ok = _font_clipv[0] == 12 && _font_clipv[3] == 23 && tgi_getcolor() == 7;
    font_clip(0, 0, 32767, 32767);
    ok = ok && same(&f, 10, 20, "ABIA", 12, 21, 17, 23);
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    tgi_clear();
    font_draw_tgi(&f, 313, 197, "ABIA");
    font_draw_tgi(&f, -3, -2, "ABIA");
    ok = same(&f, 313, 197, "ABIA", 0, 0, 319, 199) && same(&f, -3, -2, "ABIA", 0, 0, 319, 199);
    tgi_done();
    tgi_uninstall();
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    tgi_install(tgi_static_stddrv);
    tgi_init();
    tgi_clear();
    tgi_setcolor(7);
    r = font_draw_tgi(&f, 10, 20, "ABIA");
    ok = r == 10 + (signed int)font_width(&f, "ABIA") && same(&f, 10, 20, "ABIA", 0, 0, 319, 199) &&
         tgi_getcolor() == 7;
    tgi_done();
    tgi_uninstall();
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    tgi_install(tgi_static_bp640);
    tgi_init();
    font_ramp(9, 1);
    font_draw_tgi(&f, 600, 100, "ABIA");
    ok = same(&f, 600, 100, "ABIA", 0, 0, 639, 199);
    tgi_done();
    tgi_uninstall();
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    {
        font_t g = f;
        g.flags |= FONT_FCM;
        ok = font_draw_tgi(&g, 5, 6, "AB") == 5;
    }
    RESULT(6) = ok ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
