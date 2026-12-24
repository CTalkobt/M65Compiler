/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob_hit.c — <bob.h>'s collisions (#756): bob_overlap, bob_hit, bob_at, by
 * hit box (bob_image_t's box_*, in image pixels; all 0: the whole image) */
#include <bob.h>

#define BOB_USED 0x80

/* b's box on the screen: *x1, *y1 its top left, *x2, *y2 past its bottom right */
static void box(const bob_set_t *s, const bob_t *b, signed int *x1, signed int *y1, signed int *x2, signed int *y2) {
    const bob_image_t *im = &s->images[b->image];
    signed int w = im->box_w, h = im->box_h;
    *x1 = b->x - im->hot_x;
    *y1 = b->y - im->hot_y;
    if (im->box_x || im->box_y || w || h) {
        *x1 += im->box_x;
        *y1 += im->box_y;
    } else {
        w = (signed int)im->img.w;
        h = (signed int)im->img.h;
    }
    *x2 = *x1 + w;
    *y2 = *y1 + h;
}

__fastcall__ unsigned char bob_overlap(const bob_set_t *s, const bob_t *a, const bob_t *b) {
    signed int ax1, ay1, ax2, ay2, bx1, by1, bx2, by2;
    box(s, a, &ax1, &ay1, &ax2, &ay2);
    box(s, b, &bx1, &by1, &bx2, &by2);
    return ax1 < bx2 && bx1 < ax2 && ay1 < by2 && by1 < ay2;
}

static unsigned char live(const bob_t *b) {
    return (b->flags & (BOB_USED | BOB_VISIBLE)) == (BOB_USED | BOB_VISIBLE);
}

__fastcall__ bob_t *bob_hit(const bob_set_t *s, const bob_t *b, unsigned char groups) {
    unsigned char i;
    bob_t *o;
    if (!live(b)) return 0;
    for (i = 0; i < s->count; i++) {
        o = &s->bobs[s->order[i]];
        if (o != b && live(o) && (o->groups & groups) && bob_overlap(s, b, o)) return o;
    }
    return 0;
}

__fastcall__ bob_t *bob_at(const bob_set_t *s, signed int x, signed int y) {
    unsigned char i;
    bob_t *o;
    signed int x1, y1, x2, y2;
    for (i = s->count; i-- > 0;) {
        o = &s->bobs[s->order[i]];
        if (!live(o)) continue;
        box(s, o, &x1, &y1, &x2, &y2);
        if (x >= x1 && x < x2 && y >= y1 && y < y2) return o;
    }
    return 0;
}
