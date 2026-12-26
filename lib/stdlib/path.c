/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* path.c — <path.h>'s baking: path_lines, path_catmull, path_bezier (#847)
 *
 * Every segment is a cubic Bezier in 1/16 pixels: a Bezier path's own, a
 * Catmull-Rom segment from P1 to P2 as the Bezier P1, P1 + (P2 - P0) / 6,
 * P2 - (P3 - P1) / 6, P2 (the same curve), a line with its two inner points
 * at its thirds. seg() evaluates it at k values of t (Horner's rule on its
 * polynomial, t 0..256: P0 + 3 (P1 - P0) t + 3 (P0 - 2 P1 + P2) t^2 + (P3 -
 * P0 + 3 (P1 - P2)) t^3; k about a point every 4 pixels of its control
 * polygon, a line one every 32, 2 to 255: a short piece keeps to()'s
 * fraction of it precise), a fine polyline in 8.8; to() walks it,
 * emitting a point every step pixels of its length (the point that far
 * along the piece, rounded to pixels). A piece's length is the integer
 * square root of dx^2 + dy^2 (both halved until they fit). Products go
 * through <fixed.h>'s __fx32_mul / __fx32_div (the hardware multiplier and
 * divider, wide in between), so coordinates to +-32767 do not overflow. */

#include <path.h>
#include <fixed.h>

static path_pt_t *out;                  /* the buffer, its size, the count */
static unsigned int omax, on;
static signed long pp[2];               /* the polyline's last point (8.8) */
static unsigned long acc;               /* its length since the last point emitted (8.8) */
static unsigned long stp;               /* step (8.8) */
static signed long bz[2][4];            /* the segment: x's and y's (1/16 pixels) */

static void emit(void) {
    if (on < omax) {
        out[on].x = (signed int)((pp[0] + 128) >> 8);
        out[on].y = (signed int)((pp[1] + 128) >> 8);
        on++;
    }
}

static unsigned long isqrt(unsigned long v) {
    unsigned long r = 0, b = 0x40000000UL;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* |(dx, dy)|, in the units of dx and dy */
static unsigned long len(signed long dx, signed long dy) {
    unsigned char sh = 0;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    while (dx > 32767 || dy > 32767) {
        dx >>= 1;
        dy >>= 1;
        sh++;
    }
    return isqrt((unsigned long)(dx * dx) + (unsigned long)(dy * dy)) << sh;
}

/* the polyline on to q (8.8), a point every stp of its length */
static void to(const signed long *q) {
    signed long d0 = q[0] - pp[0], d1 = q[1] - pp[1], f;
    unsigned long d = len(d0, d1), r;
    while (d && acc + d >= stp && on < omax) {
        r = stp - acc;                  /* this far along the piece */
        f = __fx32_div((signed long)r, (signed long)d, 16);
        pp[0] += __fx32_mul(d0, f, 16);
        pp[1] += __fx32_mul(d1, f, 16);
        emit();
        d -= r;
        d0 = q[0] - pp[0];
        d1 = q[1] - pp[1];
        acc = 0;
    }
    acc += d;
    pp[0] = q[0];
    pp[1] = q[1];
}

/* the segment bz in k pieces */
static void seg(unsigned char k) {
    unsigned int j;                     /* (k can be 255) */
    unsigned char a;
    signed long c1, c2, c3, t, q[2];
    for (j = 1; j <= k && on < omax; j++) {
        t = ((signed long)j << 8) / k;
        for (a = 0; a < 2; a++) {
            c1 = 3 * (bz[a][1] - bz[a][0]);
            c2 = 3 * (bz[a][0] - 2 * bz[a][1] + bz[a][2]);
            c3 = bz[a][3] - bz[a][0] + 3 * (bz[a][1] - bz[a][2]);
            q[a] = (__fx32_mul(__fx32_mul(__fx32_mul(c3, t, 8) + c2, t, 8) + c1, t, 8) + bz[a][0]) << 4;
        }
        to(q);
    }
}

/* pixels between two points */
static unsigned long dist(const path_pt_t *a, const path_pt_t *b) {
    return len((signed long)b->x - a->x, (signed long)b->y - a->y);
}

/* pieces for a segment about l pixels long: one each 4 pixels, 2 to 255 */
static unsigned char pieces(unsigned long l) {
    l >>= 2;
    return (unsigned char)(l < 2 ? 2 : l > 255 ? 255 : l);
}

/* 0: nothing to bake (n or max 0); else the first point emitted */
static unsigned char begin(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step, path_pt_t *buf,
                           unsigned int max) {
    p->pts = out = buf;
    p->count = on = 0;
    if (!n || !max) return 0;
    omax = max;
    acc = 0;
    stp = (unsigned long)(step ? step : 1) << 8;
    pp[0] = (signed long)ctl->x << 8;
    pp[1] = (signed long)ctl->y << 8;
    emit();
    return 1;
}

/* the count: an open path's end point added unless it is the last one
 * emitted; a closed one's start not repeated when the length was a whole
 * number of steps */
static unsigned int end(path_t *p) {
    if (!(p->flags & PATH_LOOP)) {
        if (acc && on < omax) emit();
    } else if (on > 1 && out[on - 1].x == out[0].x && out[on - 1].y == out[0].y)
        on--;
    return p->count = on;
}

/* segments of a lines or Catmull-Rom path: n - 1, or n closed */
static unsigned char segs(const path_t *p, unsigned char n) {
    return (p->flags & PATH_LOOP) && n > 1 ? n : n - 1;
}

unsigned int path_lines(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step, path_pt_t *buf,
                        unsigned int max) {
    unsigned char i, a, m;
    const signed int *u, *v;
    if (!begin(p, ctl, n, step, buf, max)) return 0;
    m = segs(p, n);
    for (i = 0; i < m; i++) {
        u = &ctl[i].x;
        v = &ctl[i + 1 == n ? 0 : i + 1].x;
        for (a = 0; a < 2; a++) {
            bz[a][0] = (signed long)u[a] << 4;
            bz[a][3] = (signed long)v[a] << 4;
            bz[a][1] = bz[a][0] + (bz[a][3] - bz[a][0]) / 3;
            bz[a][2] = bz[a][3] - (bz[a][3] - bz[a][0]) / 3;
        }
        seg(pieces(dist(&ctl[i], &ctl[i + 1 == n ? 0 : i + 1]) >> 3));  /* about 32 pixels a piece */
    }
    return end(p);
}

unsigned int path_catmull(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step, path_pt_t *buf,
                          unsigned int max) {
    unsigned char i, a, m, loop = p->flags & PATH_LOOP;
    const path_pt_t *p0, *p1, *p2, *p3;
    const signed int *w0, *w1, *w2, *w3;
    if (!begin(p, ctl, n, step, buf, max)) return 0;
    m = segs(p, n);
    for (i = 0; i < m; i++) {
        p1 = &ctl[i];
        p2 = &ctl[i + 1 == n ? 0 : i + 1];
        p0 = i ? &ctl[i - 1] : loop ? &ctl[n - 1] : p1;
        p3 = i + 2 < n ? &ctl[i + 2] : loop ? &ctl[(i + 2) - n] : p2;
        w0 = &p0->x;
        w1 = &p1->x;
        w2 = &p2->x;
        w3 = &p3->x;
        for (a = 0; a < 2; a++) {
            bz[a][0] = (signed long)w1[a] << 4;
            bz[a][1] = bz[a][0] + (((signed long)w2[a] - w0[a]) << 4) / 6;
            bz[a][3] = (signed long)w2[a] << 4;
            bz[a][2] = bz[a][3] - (((signed long)w3[a] - w1[a]) << 4) / 6;
        }
        seg(pieces(dist(p1, p2) + ((dist(p0, p1) + dist(p2, p3)) >> 2)));
    }
    return end(p);
}

unsigned int path_bezier(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step, path_pt_t *buf,
                         unsigned int max) {
    unsigned char i, a, j;
    const path_pt_t *q;
    const signed int *w;
    if (!begin(p, ctl, n, step, buf, max)) return 0;
    for (i = 0; i + 3 < n; i += 3) {
        q = &ctl[i];
        for (j = 0; j < 4; j++) {
            w = &q[j].x;                /* (through a pointer: cc45 zero-extends (long)(&q[j].x)[a], #1233) */
            for (a = 0; a < 2; a++) bz[a][j] = (signed long)w[a] << 4;
        }
        seg(pieces(dist(&q[0], &q[1]) + dist(&q[1], &q[2]) + dist(&q[2], &q[3])));
    }
    return end(p);
}
