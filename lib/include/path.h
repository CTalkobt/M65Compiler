/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* path.h — movement paths: Catmull-Rom, Bezier and line paths (#847)
 *
 * A curve is baked once into a table of points spaced evenly along its
 * length; a follower then steps through the table with a fixed-point
 * index, so moving along the path costs one add and one table read a frame,
 * at a constant speed. Anything with an (x, y) can follow one: a bob, a
 * hardware sprite, a particle emitter, a scroll position.
 *
 *   static const path_pt_t wave[] = { { -16, 40 }, { 80, 20 }, { 160, 120 }, { 336, 60 } };
 *   static path_pt_t buf[200];
 *   static path_t p;
 *   static path_follow_t f;
 *   signed int x, y;
 *   path_catmull(&p, wave, 4, 2, buf, 200);     // a point every 2 pixels
 *   path_start(&f, &p, 0x0100, 0, 0);           // a point a frame: 2 pixels
 *   while (path_step(&f, &x, &y)) { ... draw at (x, y) ... }
 *
 * Coordinates are pixels, signed int (cc45's plain int is unsigned), from
 * -32767 to 32767. Baking uses long arithmetic on the hardware multiplier
 * and divider and allocates nothing: the program gives the point buffer.
 * lib/stdlib/path.c (baking), lib/stdlib/path_follow.c (following: a
 * program with tables made elsewhere links only that).
 */
#ifndef _PATH_H
#define _PATH_H

typedef struct {
    signed int x, y;                    /* pixels */
} path_pt_t;

typedef struct {
    path_pt_t *pts;                     /* the baked points, `step` pixels apart along the curve */
    unsigned int count;
    unsigned char flags;                /* PATH_LOOP */
} path_t;

/* p->flags before baking: the path is closed (it goes on from its last
 * point back to its first: lines and Catmull-Rom curves get a closing
 * segment; a Bezier path should end where it starts) and a follower goes
 * round it for ever */
#define PATH_LOOP 1

/* Bake the curve through / along the n control points into buf (at most max
 * points), a point every step pixels of the curve's length (step 0: 1).
 * Sets p->pts, p->count (p->flags is kept: PATH_LOOP closes the curve) and
 * returns the count. The first point is the first control point; an open
 * path's last point is its end (so a follower reaches it), nearer than step
 * to the one before. A curve longer than max points is cut short there.
 *   path_lines:   straight segments between the points
 *   path_catmull: a Catmull-Rom spline through all the points (an open
 *                 path's ends: its first and last point repeated)
 *   path_bezier:  cubic Bezier segments: points 0-3, then 3-6, 6-9, ...
 *                 (n = 3k + 1; extra points are ignored) */
unsigned int path_lines(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step,
                        path_pt_t *buf, unsigned int max);
unsigned int path_catmull(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step,
                          path_pt_t *buf, unsigned int max);
unsigned int path_bezier(path_t *p, const path_pt_t *ctl, unsigned char n, unsigned char step,
                         path_pt_t *buf, unsigned int max);

typedef struct {
    const path_t *path;
    unsigned long pos;                  /* 16.8: the point now, and the fraction */
    unsigned int speed;                 /* 8.8 points a step: 0x0100 one point */
    signed int ox, oy;                  /* added to each point */
} path_follow_t;

/* Follow p from its first point, speed points a step (8.8), (ox, oy) added */
void path_start(path_follow_t *f, const path_t *p, unsigned int speed, signed int ox, signed int oy);

/* One step: *x, *y the point now (plus the offset), then on by the speed.
 * Returns 1 while on the path, 0 at its end (*x, *y its last point); a
 * PATH_LOOP path wraps round and never ends. An empty path: 0, the offset */
__fastcall__ unsigned char path_step(path_follow_t *f, signed int *x, signed int *y);

/* The direction of travel at the point path_step returned last (before
 * the first step: the first point), in <sincos.h>'s units: 0 right, 64 up
 * the screen (y falling), 128 left, 192 down; e.g. a bob's rotation frame.
 * From that point to the next (at an open path's end: from the one before);
 * 0 for a path of fewer than 2 points */
__fastcall__ unsigned char path_heading(const path_follow_t *f);

#endif
