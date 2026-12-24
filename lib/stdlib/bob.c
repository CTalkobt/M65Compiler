/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob.c — <bob.h>'s sets (#756): bob_init, bob_done, bob_save_size,
 * bob_clip, bob_add, bob_remove, bob_depth, bob_anim. Drawing, erasing and
 * animating are assembly (stdlib_asm/bob_core.s45, bob_blit.s45); the
 * hardware sprites' back-end is bob_hw.c (its set-up through the weak
 * __bob_hw_init / __bob_hw_done, so a program on bob_blit links no
 * <sprites.h>).
 *
 * s->order holds the indices of the bobs in use (s->count of them) in
 * increasing depth (a new one after those of its depth). */
#include <bob.h>
#include <tgi/tgi-kernel.h>

#define BOB_BACK     0x04
#define BOB_REMOVED  0x20
#define BOB_DRAWN    0x40
#define BOB_USED     0x80

extern unsigned char __tgi_mode;          /* tgi_vars.s45: $80 nibble colour, $40 generic */
__fastcall__ void __bob_hw_init(void);    /* bob_core.s45's weak ones; bob_hw.c's */
__fastcall__ void __bob_hw_done(void);
__fastcall__ unsigned char __bob_rrb_init(bob_set_t *s);   /* bob_rrb.c's */
__fastcall__ void __bob_rrb_done(bob_set_t *s);

unsigned char bob_init(bob_set_t *s, const bob_driver_t *drv, bob_t *bobs, unsigned char *order, unsigned char max,
                       const bob_image_t *images, unsigned char nimages, unsigned char erase) {
    unsigned char i, want;
    s->drv = drv;
    s->bobs = bobs;
    s->order = order;
    s->max = max;
    s->images = images;
    s->nimages = nimages;
    s->erase = erase;
    s->background = 0;
    s->count = 0;
    s->last = 0xFF;
    s->ncell = 0;
    for (i = 0; i < max; i++) bobs[i].flags = 0;
    if (drv->kind == 0) {
        if (!tgi_drv) return BOB_ERR_DRIVER;
        if (erase == BOB_ERASE_RESTORE && (__tgi_mode & 0x40)) return BOB_ERR_DRIVER;
        s->cx1 = 0;
        s->cy1 = 0;
        s->cx2 = (signed int)tgi_getmaxx();
        s->cy2 = (signed int)tgi_getmaxy();
        for (i = 0; i < nimages; i++)
            if (images[i].fmt != BOB_FMT_FCM && images[i].fmt != BOB_FMT_NCM) return BOB_ERR_FORMAT;
        return BOB_OK;
    }
    if (drv->kind == 1) return __bob_rrb_init(s);
    if (drv->kind == 2) {
        want = BOB_FMT_HW;
        for (i = 0; i < nimages; i++)
            if (images[i].fmt != want) return BOB_ERR_FORMAT;
        __bob_hw_init();
        return BOB_OK;
    }
    return BOB_ERR_DRIVER;
}

void bob_done(bob_set_t *s) {
    unsigned char i;
    bob_erase(s);
    if (s->drv->kind == 2) __bob_hw_done();
    if (s->drv->kind == 1) __bob_rrb_done(s);
    for (i = 0; i < s->max; i++) s->bobs[i].flags = 0;
    s->count = 0;
}

unsigned int bob_save_size(const bob_set_t *s) {
    unsigned int n = 0, m;
    unsigned char i;
    const bob_image_t *im;
    for (i = 0; i < s->nimages; i++) {
        im = &s->images[i];
        if (!im->img.w || !im->img.h) continue;
        m = tgi_imagesize(0, 0, (signed int)im->img.w - 1, (signed int)im->img.h - 1);
        if (m > n) n = m;
    }
    return n;
}

void bob_clip(bob_set_t *s, signed int x1, signed int y1, signed int x2, signed int y2) {
    signed int mx = (signed int)tgi_getmaxx(), my = (signed int)tgi_getmaxy();
    s->cx1 = x1 < 0 ? 0 : x1;
    s->cy1 = y1 < 0 ? 0 : y1;
    s->cx2 = x2 > mx ? mx : x2;
    s->cy2 = y2 > my ? my : y2;
}

/* b's index taken out of the order */
static void unlink(bob_set_t *s, unsigned char idx) {
    unsigned char i, j = 0;
    for (i = 0; i < s->count; i++)
        if (s->order[i] != idx) s->order[j++] = s->order[i];
    s->count = j;
}

/* idx put in the order after the bobs of its depth and below */
static void link(bob_set_t *s, unsigned char idx) {
    unsigned char i = s->count, d = s->bobs[idx].depth;
    while (i > 0 && s->bobs[s->order[i - 1]].depth > d) {
        s->order[i] = s->order[i - 1];
        i--;
    }
    s->order[i] = idx;
    s->count++;
}

bob_t *bob_add(bob_set_t *s, unsigned char image, signed int x, signed int y, unsigned char depth) {
    unsigned char i;
    bob_t *b;
    if (s->drv->kind == 2 && s->count >= 8) return 0;
    for (i = 0; i < s->max; i++)
        if (!s->bobs[i].flags) break;
    if (i == s->max) return 0;
    b = &s->bobs[i];
    b->x = x;
    b->y = y;
    b->image = image;
    b->depth = depth;
    b->flags = BOB_USED | BOB_VISIBLE;
    b->groups = 1;
    b->anim = 0;
    b->frame = 0;
    b->timer = 0;
    b->user = 0;
    link(s, i);
    return b;
}

void bob_remove(bob_set_t *s, bob_t *b) {
    unsigned char idx = (unsigned char)(b - s->bobs);
    if (!(b->flags & BOB_USED)) return;
    unlink(s, idx);
    b->flags = (b->flags & BOB_DRAWN) ? (BOB_DRAWN | BOB_REMOVED) : 0;
}

__fastcall__ void bob_depth(bob_set_t *s, bob_t *b, unsigned char depth) {
    unsigned char idx = (unsigned char)(b - s->bobs);
    if (!(b->flags & BOB_USED)) return;
    unlink(s, idx);
    b->depth = depth;
    link(s, idx);
}

__fastcall__ void bob_anim(bob_t *b, const bob_anim_t *a) {
    b->anim = a;
    b->frame = 0;
    b->timer = 0;
    b->flags &= (unsigned char)~(BOB_ANIM_DONE | BOB_BACK);
    if (a && a->count) b->image = a->frames[0].image;
}
