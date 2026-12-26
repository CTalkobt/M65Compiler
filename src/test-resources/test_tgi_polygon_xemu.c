/* test_tgi_polygon_xemu.c — tgi_polygon (<tgi.h>, #848)
 *
 * Each shape drawn in colour 5 on a cleared screen, then every pixel of a
 * box around it compared with what should be filled (wrong() counts the
 * pixels that differ).
 *
 * Results at $C0C0 (01 = pass):
 *   [0] a rectangle: tgi_bar's pixels, both ends in
 *   [1] a triangle: each row x0 - d .. x0 + d (its sides at 45 degrees)
 *   [2] a U (not convex): the notch empty, the row of its bottom edge and
 *       the polygon's last row filled
 *   [3] clipped: corners off the screen; one wholly off draws nothing;
 *       coordinates of 30000
 *   [4] none and 33 points: TGI_ERR_INV_ARG, nothing drawn; one point: a
 *       pixel; two on a row: that row's span
 *   [5] a pentagram (self-crossing): its centre empty (even-odd), its
 *       points filled
 *   [6] 640x200 (nibbles): the triangle again; a pattern (tgi_setpattern)
 *       over a polygon: the pattern's pixels
 *   [7] $AA sentinel
 */
#pragma cc45 signed_default

#include <tgi.h>

#define OUT ((volatile unsigned char *)0xC0C0)

typedef int (*inside_t)(int x, int y);

static unsigned char pat[64];

/* the pixels of the box that are not 5 where inside, 0 elsewhere */
static unsigned int wrong(int x1, int y1, int x2, int y2, inside_t in) {
    int x, y;
    unsigned int n = 0;
    for (y = y1; y <= y2; y++)
        for (x = x1; x <= x2; x++)
            if (tgi_getpixel(x, y) != (in(x, y) ? 5 : 0)) n++;
    return n;
}

static int in_rect(int x, int y) { return x >= 10 && x <= 50 && y >= 10 && y <= 30; }
static int in_tri(int x, int y) {
    int d = y - 10;
    return y >= 10 && y <= 50 && x >= 100 - d && x <= 100 + d;
}
static int in_u(int x, int y) {
    if (x < 10 || x > 50 || y < 60 || y > 100) return 0;
    return !(x > 20 && x < 40 && y < 90);
}
static int in_clip(int x, int y) { return x <= 30 && y <= 20; }
static int in_none(int x, int y) { return 0; }
static int in_dot(int x, int y) { return x == 200 && y == 100; }
static int in_row(int x, int y) { return y == 120 && x >= 180 && x <= 230; }

static void clear(void) {
    tgi_setcolor(0);
    tgi_bar(0, 0, (int)tgi_getmaxx(), (int)tgi_getmaxy());
    tgi_setcolor(5);
}

int main(void) {
    static const int rect[] = { 10, 10, 50, 10, 50, 30, 10, 30 };
    static const int tri[] = { 100, 10, 140, 50, 60, 50 };
    static const int u[] = { 10, 60, 20, 60, 20, 90, 40, 90, 40, 60, 50, 60, 50, 100, 10, 100 };
    static const int clip[] = { -50, -50, 30, -50, 30, 20, -50, 20 };
    static const int off[] = { -50, -50, -10, -50, -10, -5 };
    static const int big[] = { -30000, 150, 30000, 150, 30000, 152, -30000, 152 };
    static const int dot[] = { 200, 100 };
    static const int row2[] = { 230, 120, 180, 120 };
    /* a pentagram around (250, 100), radius 40: every second point of a pentagon */
    static const int star[] = { 250, 60, 274, 132, 212, 88, 288, 88, 226, 132 };
    unsigned char i;
    int ok, x;
    OUT[7] = 0;

    ok = tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();

    clear();
    tgi_polygon(rect, 4);
    OUT[0] = ok && wrong(0, 0, 60, 40, in_rect) == 0;

    clear();
    tgi_polygon(tri, 3);
    OUT[1] = wrong(50, 0, 150, 60, in_tri) == 0;

    clear();
    tgi_polygon(u, 8);
    OUT[2] = wrong(0, 55, 60, 110, in_u) == 0;

    clear();
    tgi_polygon(clip, 4);
    ok = wrong(0, 0, 40, 30, in_clip) == 0;
    clear();
    tgi_polygon(off, 3);
    ok = ok && wrong(0, 0, 20, 20, in_none) == 0;
    tgi_polygon(big, 4);
    for (x = 0, i = 0; x <= (int)tgi_getmaxx(); x += 7)
        if (tgi_getpixel(x, 149) != 0 || tgi_getpixel(x, 150) != 5 || tgi_getpixel(x, 152) != 5 ||
            tgi_getpixel(x, 153) != 0)
            i++;
    OUT[3] = ok && i == 0;

    clear();
    tgi_geterror();
    tgi_polygon(rect, 0);
    ok = tgi_geterror() == TGI_ERR_INV_ARG;
    tgi_polygon(rect, TGI_POLYGON_MAX + 1);
    ok = ok && tgi_geterror() == TGI_ERR_INV_ARG && wrong(0, 0, 60, 40, in_none) == 0;
    tgi_polygon(dot, 1);
    ok = ok && tgi_geterror() == TGI_ERR_OK && wrong(190, 90, 210, 110, in_dot) == 0;
    tgi_polygon(row2, 2);
    OUT[4] = ok && wrong(170, 115, 240, 125, in_row) == 0;

    clear();
    tgi_polygon(star, 5);
    OUT[5] = tgi_getpixel(250, 100) == 0 && tgi_getpixel(250, 66) == 5 && tgi_getpixel(282, 90) == 5 &&
             tgi_getpixel(218, 90) == 5 && tgi_getpixel(270, 126) == 5 && tgi_getpixel(230, 126) == 5 &&
             tgi_getpixel(250, 140) == 0;
    tgi_done();
    tgi_uninstall();

    ok = tgi_install(tgi_static_ncm640) == TGI_ERR_OK;
    tgi_init();
    clear();
    tgi_polygon(tri, 3);
    ok = ok && wrong(50, 0, 150, 60, in_tri) == 0;
    for (i = 0; i < 64; i++) pat[i] = (unsigned char)(1 + (i & 7));
    tgi_setpattern(pat, TGI_TRANSPARENT);
    tgi_polygon(rect, 4);
    tgi_setsolid();
    ok = ok && tgi_getpixel(10, 10) == pat[(10 & 7) * 8 + (10 & 7)] && tgi_getpixel(23, 17) == pat[(17 & 7) * 8 + (23 & 7)] &&
         tgi_getpixel(50, 30) == pat[(30 & 7) * 8 + (50 & 7)] && tgi_getpixel(51, 30) == 0;
    OUT[6] = (unsigned char)ok;
    tgi_done();
    tgi_uninstall();

    OUT[7] = 0xAA;
    return 0;
}
