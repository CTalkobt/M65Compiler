/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi_polygon.c — tgi_polygon (<tgi.h>, #848): a filled polygon, convex or
 * not (even-odd), drawn a column at a time.
 *
 * Columns, not rows: on the 320x200 drivers a column's pixels are 8 bytes
 * apart from the top of the screen to its bottom, so a column of any
 * length is one DMA fill (tgi_vfill.s45: about 4.5 us; a row crosses a
 * character column every 8 pixels). Other drivers, and a pattern, get
 * tgi_bar a column at a time.
 *
 * A polygon whose outline turns in x only twice (once at its left, once at
 * its right: any convex one, tgi3d's faces) has two crossings a column: its
 * two sides are walked from the left (mono), each an edge at a time, and
 * the columns between two vertices are one call of __tgi_f_vrun (the
 * column loop in assembly: the y's stepped, clipped, a DMA job a column).
 *
 * Other polygons: an edge table. Each edge that is not vertical, its left
 * column, its right column, its y at the column being filled (16.16, half
 * a pixel added: rounded by the shift) and its step a column. A column's
 * crossings are the edges whose columns hold it, the left one in, the right
 * one out but at the polygon's last column (so the right edge and a vertex
 * at the right are filled too); sorted, each pair is a span, both ends in.
 * Columns off the screen are not walked.
 *
 * A vertical edge crosses no column, and its column can be another edge's
 * right one (left out): the U's left wall, (20, 60)..(20, 90) in its test.
 * The outline's own pixels are filled, so each vertical edge is drawn as a
 * column of its own afterwards. */

#include <tgi.h>
#include <tgi/tgi-kernel.h>

extern unsigned char __tgi_mode;        /* 0: a 320x200 driver (tgi_vars.s45) */
__fastcall__ void __tgi_f_vspan(int x, int y1, int y2);   /* tgi_vfill.s45 */
__fastcall__ void __tgi_f_vrun(int x1, int x2);
extern signed long __tgi_vya, __tgi_vsa, __tgi_vyb, __tgi_vsb;

/* a pattern set (tgi_pattern.s45's, linked with tgi_setpattern) */
#pragma weak __tgi_pon
unsigned char __tgi_pon(void) { return 0; }

static unsigned char fast;              /* the DMA's columns */

/* column x (on the screen), rows a..b */
static void col(signed int x, signed int a, signed int b) {
    if (fast) {
        __tgi_f_vspan(x, a, b);
        return;
    }
    if (b < 0 || a > (signed int)tgi_ymax) return;
    if (a < 0) a = 0;
    if (b > (signed int)tgi_ymax) b = (signed int)tgi_ymax;
    tgi_bar(x, a, x, b);
}

/* columns x1..x2 between __tgi_vya and __tgi_vyb */
static void run(signed int x1, signed int x2) {
    signed int ya, yb;
    if (fast) {
        __tgi_f_vrun(x1, x2);
        return;
    }
    for (; x1 <= x2; x1++) {
        ya = (signed int)(__tgi_vya >> 16);
        yb = (signed int)(__tgi_vyb >> 16);
        if (ya <= yb) col(x1, ya, yb);
        else col(x1, yb, ya);
        __tgi_vya += __tgi_vsa;
        __tgi_vyb += __tgi_vsb;
    }
}

/* one side of a monotone polygon: its edge from vertex p to q */
typedef struct {
    signed char d;                      /* the way round: +1 or -1 */
    unsigned char q;
    signed int xl, xr;                  /* the edge's columns */
    signed long y, s;                   /* y at the column (16.16, + 0.5), its step */
} side_t;

static const signed int *pv;
static unsigned char pn;
static signed int pxmax;

/* the side on its next edge, y at column x */
static void next(side_t *e, signed int x) {
    unsigned char p = e->q;
    signed int y0 = pv[2 * p + 1];
    e->q = (unsigned char)(e->d > 0 ? (p + 1 == pn ? 0 : p + 1) : (p ? p - 1 : pn - 1));
    e->xl = pv[2 * p];
    e->xr = pv[2 * e->q];
    e->s = e->xr == e->xl ? 0 : ((signed long)pv[2 * e->q + 1] - y0) * 65536L / ((signed long)e->xr - e->xl);
    e->y = (signed long)y0 * 65536L + 0x8000L + e->s * ((signed long)x - e->xl);
}

/* the edge holds column x: its left column in, its right one out but the last */
#define HOLDS(e, x) (((e).xl <= (x) && (x) < (e).xr) || ((x) == pxmax && (e).xr == pxmax && (e).xl < (e).xr))

static void side(side_t *e, signed int x) {
    unsigned char k;
    for (k = 0; k < pn && !HOLDS(*e, x); k++) next(e, x);
}

/* the last column the side's edge holds */
static signed int last(const side_t *e) {
    return e->xr == pxmax ? pxmax : e->xr - 1;
}

static void mono(unsigned char left, signed int xmin, signed int xmax) {
    side_t a, b;
    signed int x, xhi, xe, t;
    pxmax = xmax;
    a.d = 1;
    b.d = -1;
    a.q = b.q = left;
    x = xmin < 0 ? 0 : xmin;
    xhi = xmax > (signed int)tgi_xmax ? (signed int)tgi_xmax : xmax;
    next(&a, x);
    next(&b, x);
    while (x <= xhi) {
        side(&a, x);
        side(&b, x);
        xe = last(&a);                  /* to the first vertex either side meets */
        t = last(&b);
        if (t < xe) xe = t;
        if (xhi < xe) xe = xhi;
        __tgi_vya = a.y;
        __tgi_vsa = a.s;
        __tgi_vyb = b.y;
        __tgi_vsb = b.s;
        run(x, xe);
        a.y = __tgi_vya;
        b.y = __tgi_vyb;
        x = xe + 1;
    }
}

static signed int eleft[TGI_POLYGON_MAX], eright[TGI_POLYGON_MAX];
static signed long ey[TGI_POLYGON_MAX], es[TGI_POLYGON_MAX];
static signed int ys[TGI_POLYGON_MAX];

static void table(unsigned char ne, signed int xmin, signed int xmax);

__fastcall__ void tgi_polygon(const signed int *xy, unsigned char n) {
    unsigned char i, j, ne = 0, left = 0, turns = 0;
    signed char sg, prev = 0, first = 0;
    signed int x0, y0, x1, y1, t;
    signed int ymin = 0x7FFF, ymax = -0x7FFF - 1, xmin = 0x7FFF, xmax = -0x7FFF - 1;
    if (!tgi_drv) return;
    if (!n || n > TGI_POLYGON_MAX) {
        tgi_error = TGI_ERR_INV_ARG;
        return;
    }
    for (i = 0; i < n; i++) {
        x0 = xy[2 * i];
        y0 = xy[2 * i + 1];
        if (x0 < xmin) xmin = x0, left = i;
        if (x0 > xmax) xmax = x0;
        if (y0 < ymin) ymin = y0;
        if (y0 > ymax) ymax = y0;
        j = (unsigned char)(i + 1 == n ? 0 : i + 1);
        x1 = xy[2 * j];
        y1 = xy[2 * j + 1];
        if (x0 == x1) continue;
        sg = x1 > x0 ? 1 : -1;          /* (the turns in x) */
        if (!first) first = sg;
        else if (sg != prev) turns++;
        prev = sg;
        if (x0 > x1) {
            t = x0; x0 = x1; x1 = t;
            t = y0; y0 = y1; y1 = t;
        }
        eleft[ne] = x0;
        eright[ne] = x1;
        es[ne] = ((signed long)y1 - y0) * 65536L / ((signed long)x1 - x0);
        ey[ne] = (signed long)y0 * 65536L + 0x8000L;
        ne++;
    }
    if (xmax < 0 || xmin > (signed int)tgi_xmax) return;
    fast = !__tgi_mode && !__tgi_pon();
    if (!ne) {                          /* all in one column */
        col(xmin, ymin, ymax);
        return;
    }
    if (prev != first) turns++;         /* (round to the first edge) */
    if (turns == 2) {
        pv = xy;
        pn = n;
        mono(left, xmin, xmax);
    } else
        table(ne, xmin, xmax);
    for (i = 0; i < n; i++) {           /* (the vertical edges: see above) */
        j = (unsigned char)(i + 1 == n ? 0 : i + 1);
        x0 = xy[2 * i];
        if (x0 != xy[2 * j] || x0 < 0 || x0 > (signed int)tgi_xmax) continue;
        y0 = xy[2 * i + 1];
        y1 = xy[2 * j + 1];
        if (y0 <= y1) col(x0, y0, y1);
        else col(x0, y1, y0);
    }
}

/* the edge table's columns */
static void table(unsigned char ne, signed int xmin, signed int xmax) {
    unsigned char j, k, m;
    signed int x, xlo, xhi, yv;
    xlo = xmin < 0 ? 0 : xmin;
    xhi = xmax > (signed int)tgi_xmax ? (signed int)tgi_xmax : xmax;
    for (k = 0; k < ne; k++)            /* (edges starting left of the screen) */
        if (eleft[k] < xlo) {
            ey[k] += es[k] * ((signed long)xlo - eleft[k]);
            eleft[k] = xlo;
        }
    for (x = xlo; x <= xhi; x++) {
        m = 0;
        for (k = 0; k < ne; k++) {
            if (x < eleft[k] || x > eright[k] || (x == eright[k] && x != xmax)) continue;
            yv = (signed int)(ey[k] >> 16);
            ey[k] += es[k];
            for (j = m; j && ys[j - 1] > yv; j--) ys[j] = ys[j - 1];
            ys[j] = yv;
            m++;
        }
        for (k = 0; k + 1 < m; k += 2) col(x, ys[k], ys[k + 1]);
    }
}
