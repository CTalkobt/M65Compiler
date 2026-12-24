/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* font_tgi.c — <font.h>'s font_draw_tgi (#656): a string on the installed
 * <tgi.h> screen
 *
 * Each glyph is drawn by font_draw_bitmap into a buffer here (its cell's
 * width a row, as many rows as fit at a time: a tall glyph in strips, the
 * clip moved to the strip), on a background value no coverage level gives
 * (font_ramp's first entry - 1), then put on the screen a row at a time:
 * the bitplane drivers' __tgi_bp_run (tgi_bp.s45: the row's run combined
 * into the planes' bytes) when one is installed, else a pixel at a time
 * (tgi_setcolor, tgi_setpixel). The weak __tgi_bp_run here does nothing, so
 * a program without the bitplane drivers does not link them.
 */

#include <font.h>
#include <tgi.h>
#include <string.h>

extern unsigned char _font_rampv;       /* font.s45: font_ramp's first entry */
extern signed int _font_clipv[4];       /* font_clip's x0, y0, x1, y1 */

#define BUF 1024
static unsigned char buf[BUF];

/* the bitplane drivers' run (tgi_bp.s45, linked with them): 1 when drawn */
#pragma weak __tgi_bp_run
__fastcall__ unsigned char __tgi_bp_run(signed int x, signed int y, const unsigned char *p, unsigned char n,
                                        unsigned char bg) {
    (void)x; (void)y; (void)p; (void)n; (void)bg;
    return 0;
}

signed int font_draw_tgi(const font_t *f, signed int x, signed int y, const char *s) {
    signed int clip[4], cx0, cy0, cx1, cy1;
    unsigned char colour, bg, w, k, r0, rr, h;
    char one[2];
    if (f->flags & (FONT_FCM | FONT_NCM)) return x;
    memcpy(clip, _font_clipv, sizeof clip);
    colour = tgi_getcolor();
    bg = (unsigned char)(_font_rampv - 1);
    /* the clip on the screen */
    cx0 = clip[0] > 0 ? clip[0] : 0;
    cy0 = clip[1] > 0 ? clip[1] : 0;
    cx1 = clip[2] < (signed int)tgi_getmaxx() ? clip[2] : (signed int)tgi_getmaxx();
    cy1 = clip[3] < (signed int)tgi_getmaxy() ? clip[3] : (signed int)tgi_getmaxy();
    w = f->cellw;
    h = f->height;
    k = w ? (unsigned char)(BUF / w > h ? h : BUF / w) : 1;   /* rows a strip */
    one[1] = 0;
    while ((one[0] = *s++) != 0) {
        signed int adv = 0;
        for (r0 = 0; r0 < h; r0 = (unsigned char)(r0 + k)) {
            unsigned char n = (unsigned char)(h - r0 < k ? h - r0 : k);
            memset(buf, bg, (unsigned int)w * n);
            font_clip(0, 0, w - 1, n - 1);
            adv = font_draw_bitmap(f, (unsigned long)(unsigned int)buf, w, 0, -(signed int)r0, one);
            for (rr = 0; rr < n; rr++) {
                signed int py = y + r0 + rr, px0 = x, px1 = x + w - 1;
                const unsigned char *row = buf + (unsigned int)rr * w;
                if (py < cy0 || py > cy1) continue;
                if (px0 < cx0) {
                    row += cx0 - px0;
                    px0 = cx0;
                }
                if (px1 > cx1) px1 = cx1;
                if (px0 > px1) continue;
                if (!__tgi_bp_run(px0, py, row, (unsigned char)(px1 - px0 + 1), bg)) {
                    signed int px;
                    for (px = px0; px <= px1; px++, row++)
                        if (*row != bg) {
                            tgi_setcolor(*row);
                            tgi_setpixel(px, py);
                        }
                }
            }
        }
        if (!h) adv = font_draw_bitmap(f, (unsigned long)(unsigned int)buf, w, 0, 0, one);
        x += adv;
    }
    font_clip(clip[0], clip[1], clip[2], clip[3]);
    tgi_setcolor(colour);
    return x;
}
