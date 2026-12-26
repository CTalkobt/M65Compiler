/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* path_follow.c — <path.h>'s followers: path_start, path_step, path_heading
 * (#847). A step is one add to a 16.8 position and one table read; the
 * heading is an integer atan2 (octant, then a 33-entry table of atan(i/32)
 * in 1/256 turns). */

#include <path.h>

void path_start(path_follow_t *f, const path_t *p, unsigned int speed, signed int ox, signed int oy) {
    f->path = p;
    f->pos = 0;
    f->speed = speed;
    f->ox = ox;
    f->oy = oy;
}

__fastcall__ unsigned char path_step(path_follow_t *f, signed int *x, signed int *y) {
    const path_t *p = f->path;
    unsigned int i, n = p->count;
    const path_pt_t *q;
    if (!n) {
        *x = f->ox;
        *y = f->oy;
        return 0;
    }
    i = (unsigned int)(f->pos >> 8);
    if (i >= n) {
        if (!(p->flags & PATH_LOOP)) {
            q = &p->pts[n - 1];
            *x = q->x + f->ox;
            *y = q->y + f->oy;
            return 0;
        }
        f->pos -= ((unsigned long)n * (i / n)) << 8;   /* (i / n: 1 unless the speed is above n points) */
        i = (unsigned int)(f->pos >> 8);
    }
    q = &p->pts[i];
    *x = q->x + f->ox;
    *y = q->y + f->oy;
    f->pos += f->speed;
    return 1;
}

static const unsigned char atan_tab[33] = {
    0,  1,  3,  4,  5,  6,  8,  9,  10, 11, 12, 13, 15, 16, 17, 18, 19,
    20, 21, 22, 23, 24, 25, 25, 26, 27, 28, 29, 29, 30, 31, 31, 32,
};

/* the angle of (dx, dy) with y up: 0 along +x, 64 along +y */
static unsigned char iatan2(signed int dy, signed int dx) {
    unsigned int ax = dx < 0 ? (unsigned int)-dx : (unsigned int)dx;
    unsigned int ay = dy < 0 ? (unsigned int)-dy : (unsigned int)dy;
    unsigned char a;
    if (!ax && !ay) return 0;
    if (ay <= ax) a = atan_tab[(unsigned char)(((unsigned long)ay << 5) / ax)];
    else a = (unsigned char)(64 - atan_tab[(unsigned char)(((unsigned long)ax << 5) / ay)]);
    if (dx < 0) a = (unsigned char)(128 - a);
    if (dy < 0) a = (unsigned char)(0 - a);
    return a;
}

__fastcall__ unsigned char path_heading(const path_follow_t *f) {
    const path_t *p = f->path;
    unsigned int i, j, n = p->count;
    if (n < 2) return 0;
    /* the point path_step returned last: the position before its add */
    i = (unsigned int)((f->pos >= f->speed ? f->pos - f->speed : f->pos) >> 8);
    if (p->flags & PATH_LOOP) {
        i %= n;
        j = i + 1 == n ? 0 : i + 1;
    } else {
        if (i > n - 1) i = n - 1;
        if (i == n - 1) i--;
        j = i + 1;
    }
    /* screen y grows downwards: up the screen is +y for the angle */
    return iatan2(p->pts[i].y - p->pts[j].y, p->pts[j].x - p->pts[i].x);
}
