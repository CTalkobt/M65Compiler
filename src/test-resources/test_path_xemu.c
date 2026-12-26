/* test_path_xemu.c — <path.h> (#847)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] path_lines, an L of 100 + 100 pixels, step 10: every point exact
 *       (21 of them, the corner and the end included)
 *   [1] path_lines, a closed square (PATH_LOOP): 40 points, no repeat of the
 *       start; a step of 7 (not a divisor): consecutive points 7 apart
 *       along the outline, the open path's end added
 *   [2] path_catmull through 5 points: consecutive points step (+-1.5) apart,
 *       the first a control point, the last the end, each control point
 *       within step / 2 + 1 of a baked point (the curve goes through them)
 *   [3] path_bezier, two segments: the ends exact, points step (+-1.5) apart,
 *       B(1/2) of the first segment near a baked point; straight control
 *       points: every point on the line
 *   [4] limits: max cuts the path (the count max), n 0 / max 0 give 0, one
 *       point gives that point, step 0 is 1, coordinates of +-30000
 *   [5] path_step: speed 1.5 points, the offset added, 1 then 0 at the end
 *       (the last point); PATH_LOOP wraps round and never ends; an empty
 *       path gives 0 and the offset
 *   [6] path_heading: the L's legs 0 (right) then 192 (down); the square's
 *       four sides 0, 192, 128, 64; a diagonal 32; at an open path's end
 *       the last leg's
 *   [7] path_catmull with PATH_LOOP: points step (+-1.5) apart all round, the
 *       seam (last to first) included
 *   [8] $AA sentinel
 */
#pragma cc45 signed_default

#include <path.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static path_pt_t buf[400];
static path_t p;
static path_follow_t f;

static signed long d2(const path_pt_t *a, const path_pt_t *b) {
    signed long dx = (signed long)a->x - b->x, dy = (signed long)a->y - b->y;
    return dx * dx + dy * dy;
}

/* consecutive points step (+-1.5: each is rounded to pixels, up to
 * 0.71 off) apart; the last one may be nearer (open path) or the seam may
 * be checked too (loop) */
static unsigned char spaced(unsigned char step, unsigned char loop) {
    unsigned int i;
    signed long lo = (2L * step - 3) * (2L * step - 3), hi = (2L * step + 3) * (2L * step + 3), d;
    if (step < 2) lo = 0;
    for (i = 1; i < p.count; i++) {
        d = 4 * d2(&p.pts[i - 1], &p.pts[i]);
        if (d > hi || (d < lo && (loop || i + 1 != p.count))) return 0;
    }
    if (loop) {
        d = 4 * d2(&p.pts[p.count - 1], &p.pts[0]);
        if (d > hi) return 0;
    }
    return 1;
}

/* the nearest baked point within r of q */
static unsigned char near(const path_pt_t *q, unsigned char r) {
    unsigned int i;
    for (i = 0; i < p.count; i++)
        if (d2(&p.pts[i], q) <= (signed long)r * r) return 1;
    return 0;
}

static unsigned char at(unsigned int i, signed int x, signed int y) {
    return p.pts[i].x == x && p.pts[i].y == y;
}

int main(void) {
    static const path_pt_t ell[] = { { 0, 0 }, { 100, 0 }, { 100, 100 } };
    static const path_pt_t sq[] = { { 0, 0 }, { 100, 0 }, { 100, 100 }, { 0, 100 } };
    static const path_pt_t cr[] = { { 10, 100 }, { 60, 20 }, { 140, 150 }, { 220, 40 }, { 300, 120 } };
    static const path_pt_t bz[] = { { 0, 0 }, { 0, 120 }, { 160, 120 }, { 160, 0 }, { 160, -60 }, { 260, -60 }, { 300, 40 } };
    static const path_pt_t bl[] = { { 0, 0 }, { 30, 15 }, { 70, 35 }, { 100, 50 } };
    static const path_pt_t big[] = { { -30000, -30000 }, { 30000, 30000 } };
    path_pt_t m;
    unsigned int i, n;
    unsigned char ok, r;
    signed int x, y;
    OUT[8] = 0;

    /* [0] */
    p.flags = 0;
    n = path_lines(&p, ell, 3, 10, buf, 400);
    ok = n == 21 && p.count == 21 && p.pts == buf;
    for (i = 0; ok && i < 21; i++)
        ok = i <= 10 ? at(i, (signed int)(i * 10), 0) : at(i, 100, (signed int)((i - 10) * 10));
    OUT[0] = ok;

    /* [1] */
    p.flags = PATH_LOOP;
    n = path_lines(&p, sq, 4, 10, buf, 400);
    ok = n == 40 && at(0, 0, 0) && at(10, 100, 0) && at(20, 100, 100) && at(30, 0, 100) && at(39, 0, 10);
    p.flags = 0;
    n = path_lines(&p, sq, 4, 7, buf, 400);     /* 300 pixels: 43 points, then the end */
    ok = ok && n == 44 && at(0, 0, 0) && at(14, 98, 0) && at(15, 100, 5) && at(42, 6, 100) && at(43, 0, 100);
    OUT[1] = ok;

    /* [2] */
    p.flags = 0;
    n = path_catmull(&p, cr, 5, 4, buf, 400);
    ok = n > 50 && spaced(4, 0) && at(0, 10, 100) && at(n - 1, 300, 120);
    for (i = 0; ok && i < 5; i++) ok = near(&cr[i], 3);
    OUT[2] = ok;

    /* [3] */
    n = path_bezier(&p, bz, 7, 5, buf, 400);
    m.x = (0 + 3 * 0 + 3 * 160 + 160) / 8;
    m.y = (0 + 3 * 120 + 3 * 120 + 0) / 8;
    ok = n > 40 && spaced(5, 0) && at(0, 0, 0) && at(n - 1, 300, 40) && near(&m, 3) && near(&bz[3], 3);
    n = path_bezier(&p, bl, 4, 5, buf, 400);    /* along y = x / 2 */
    for (i = 0; ok && i < n; i++) {
        y = p.pts[i].y * 2 - p.pts[i].x;
        ok = y >= -2 && y <= 2;
    }
    ok = ok && n >= 22 && n <= 24 && at(n - 1, 100, 50);
    OUT[3] = ok;

    /* [4] */
    n = path_lines(&p, ell, 3, 10, buf, 5);
    ok = n == 5 && p.count == 5 && at(4, 40, 0);
    ok = ok && path_lines(&p, ell, 0, 10, buf, 400) == 0 && p.count == 0;
    ok = ok && path_catmull(&p, ell, 3, 10, buf, 0) == 0 && path_bezier(&p, ell, 0, 10, buf, 400) == 0;
    ok = ok && path_catmull(&p, cr, 1, 10, buf, 400) == 1 && at(0, 10, 100);
    ok = ok && path_lines(&p, bl, 2, 0, buf, 400) == 35 && spaced(1, 0) && at(34, 30, 15);  /* 33.5 pixels */
    n = path_lines(&p, big, 2, 255, buf, 400);  /* 84853 pixels: 333 points, then the end */
    ok = ok && n == 334 && at(0, -30000, -30000) && at(333, 30000, 30000) && spaced(255, 0);
    OUT[4] = ok;

    /* [5] */
    p.flags = 0;
    path_lines(&p, ell, 3, 10, buf, 400);       /* 21 points */
    path_start(&f, &p, 0x0180, 1000, -1000);
    ok = path_step(&f, &x, &y) && x == 1000 && y == -1000;
    ok = ok && path_step(&f, &x, &y) && x == 1010 && y == -1000;    /* 1.5: point 1 */
    ok = ok && path_step(&f, &x, &y) && x == 1030 && y == -1000;    /* 3.0: point 3 */
    for (i = 3; ok && i < 14; i++) ok = path_step(&f, &x, &y);      /* up to 19.5: point 19 */
    ok = ok && x == 1100 && y == -910;
    r = path_step(&f, &x, &y);                  /* 21.0: past the end */
    ok = ok && !r && x == 1100 && y == -900 && !path_step(&f, &x, &y) && x == 1100 && y == -900;
    p.flags = PATH_LOOP;
    path_lines(&p, sq, 4, 10, buf, 400);        /* 40 points */
    path_start(&f, &p, 0x0300, 0, 0);
    for (i = 0; ok && i < 14; i++) ok = path_step(&f, &x, &y);      /* 0, 3, ..., 39 */
    ok = ok && x == 0 && y == 10;
    ok = ok && path_step(&f, &x, &y) && x == 20 && y == 0;          /* 42: 2 */
    for (i = 0; ok && i < 500; i++) ok = path_step(&f, &x, &y);
    p.count = 0;
    path_start(&f, &p, 0x0100, 7, 8);
    ok = ok && !path_step(&f, &x, &y) && x == 7 && y == 8;
    OUT[5] = ok;

    /* [6] */
    p.flags = 0;
    path_lines(&p, ell, 3, 10, buf, 400);
    path_start(&f, &p, 0x0100, 0, 0);
    ok = path_heading(&f) == 0;
    for (i = 0; i < 12; i++) path_step(&f, &x, &y);                 /* returned point 11: down */
    ok = ok && path_heading(&f) == 192;
    for (i = 0; i < 20; i++) path_step(&f, &x, &y);                 /* at the end */
    ok = ok && path_heading(&f) == 192;
    p.flags = PATH_LOOP;
    path_lines(&p, sq, 4, 10, buf, 400);
    path_start(&f, &p, 0x0A00, 0, 0);           /* 10 points: a side a step */
    path_step(&f, &x, &y);
    ok = ok && path_heading(&f) == 0;
    path_step(&f, &x, &y);
    ok = ok && path_heading(&f) == 192;
    path_step(&f, &x, &y);
    ok = ok && path_heading(&f) == 128;
    path_step(&f, &x, &y);
    ok = ok && path_heading(&f) == 64;
    path_step(&f, &x, &y);                      /* round again */
    ok = ok && path_heading(&f) == 0;
    {
        static const path_pt_t dg[] = { { 0, 100 }, { 100, 0 } };
        p.flags = 0;
        path_lines(&p, dg, 2, 3, buf, 400);
        path_start(&f, &p, 0x0100, 0, 0);
        ok = ok && path_heading(&f) == 32;
    }
    OUT[6] = ok;

    /* [7] */
    p.flags = PATH_LOOP;
    n = path_catmull(&p, cr, 5, 3, buf, 400);
    ok = n > 100 && spaced(3, 1) && at(0, 10, 100);
    for (i = 0; ok && i < 5; i++) ok = near(&cr[i], 3);
    OUT[7] = ok;

    OUT[8] = 0xAA;
    return 0;
}
