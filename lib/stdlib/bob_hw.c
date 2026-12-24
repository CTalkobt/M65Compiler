/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob_hw.c — <bob.h>'s back-end on the 8 hardware sprites (#756; <sprites.h>)
 *
 * bob_draw gives the sprites out in depth order: the front-most visible bob
 * sprite 0 (the VIC draws lower numbers in front), the rest hidden. A
 * sprite's mode and size follow its image: bpp 1 hi-res, 2 multicolour, 4
 * sixteen colours; wider than 24 (12 multicolour) pixels SPRITE_WIDE; not 21
 * rows SPRITE_TALL (sprite_height: one for all). Positions are the screen's
 * (SPRITE_X0, SPRITE_Y0 added); a bob left of or above the sprite area's
 * origin is not shown. */
#include <bob.h>
#include <sprites.h>

const bob_driver_t bob_hw = { 2 };

__fastcall__ void __bob_hw_init(void) {
    sprite_init();
}

__fastcall__ void __bob_hw_done(void) {
    sprite_done();
}

__fastcall__ void __bob_hw_draw(bob_set_t *s) {
    unsigned char n = 0, i, mode, size;
    bob_t *b;
    const bob_image_t *im;
    signed int x, y;
    for (i = s->count; i-- > 0 && n < SPRITE_COUNT;) {
        b = &s->bobs[s->order[i]];
        if (!(b->flags & BOB_VISIBLE) || b->image >= s->nimages) continue;
        im = &s->images[b->image];
        x = b->x - im->hot_x + SPRITE_X0;
        y = b->y - im->hot_y + SPRITE_Y0;
        if (x < 0 || y < 0) continue;
        mode = im->img.bpp == 4 ? SPRITE_16COLOR : im->img.bpp == 2 ? SPRITE_MULTICOLOR : SPRITE_HIRES;
        size = im->img.h != 21 ? SPRITE_TALL : SPRITE_NORMAL;
        if ((im->img.bpp == 1 && im->img.w > 24) || (im->img.bpp == 2 && im->img.w > 12)) size |= SPRITE_WIDE;
        if (size & SPRITE_TALL) sprite_height((unsigned char)im->img.h);
        sprite_mode(n, mode);
        sprite_size(n, size);
        sprite_color(n, mode == SPRITE_16COLOR ? (unsigned char)im->img.transparent : im->color);
        sprite_image(n, im->img.data);
        sprite_pos(n, (unsigned int)x, (unsigned int)y);
        sprite_show(n);
        b->dx = x;
        b->dy = y;
        b->dimage = b->image;
        b->slot = n;
        n++;
    }
    while (n < SPRITE_COUNT) sprite_hide(n++);
}
