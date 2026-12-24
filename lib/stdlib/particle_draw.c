/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_draw.c — <particle.h>'s particle_draw and particle_erase (#757):
 * the full-colour and 640x200 drivers in assembly (stdlib_asm/
 * particle_core.s45), the generic drivers (__tgi_mode bit 6: the bitplanes,
 * the VIC-II bitmaps, the text screens) here, through tgi_getpixel /
 * tgi_setpixel
 *
 * A generic driver's pixel is saved as its colour (under); at only marks it
 * drawn (0), and particle_erase puts the colour back at the particle's
 * pixel then: erase before the update (the frame's order), as nothing moves
 * a particle between its drawing and its erasing then. (The bitplane
 * screens have up to 256000 pixels and 256 colours: at and under cannot
 * hold both.)
 */

/* Written for standard C signedness */
#pragma cc45 signed_default

#include <particle.h>
#include <tgi.h>
#include <tgi/tgi-kernel.h>

#define RAW(f) (*(signed int *)&(f))

extern unsigned char __tgi_mode;    /* tgi_vars.s45: $80 nibble colour, $40 generic */

__fastcall__ void __particle_draw(particle_emitter_t *e);
__fastcall__ void __particle_erase(particle_emitter_t *e);

static void draw_gen(particle_emitter_t *e) {
    particle_t *p = e->pool;
    unsigned char n = e->size, c = tgi_color, save = !(e->style->flags & PARTICLE_NO_SAVE);
    int x, y, xm = (int)tgi_getmaxx(), ym = (int)tgi_getmaxy();
    for (; n; n--, p++) {
        if (!p->life) continue;
        p->at = 0xFFFF;
        x = RAW(p->x) >> 4;
        y = RAW(p->y) >> 4;
        if (x < 0 || y < 0 || x > xm || y > ym) continue;
        if (save) {
            p->under = tgi_getpixel(x, y);
            p->at = 0;
        }
        tgi_setcolor(p->color);
        tgi_setpixel(x, y);
    }
    tgi_setcolor(c);
}

static void erase_gen(particle_emitter_t *e) {
    unsigned char n = e->size, c = tgi_color;
    particle_t *p = e->pool + n;
    while (n--) {
        if ((--p)->at == 0xFFFF) continue;
        p->at = 0xFFFF;
        tgi_setcolor(p->under);
        tgi_setpixel(RAW(p->x) >> 4, RAW(p->y) >> 4);
    }
    tgi_setcolor(c);
}

__fastcall__ void particle_draw(particle_emitter_t *e) {
    if (__tgi_mode & 0x40)
        draw_gen(e);
    else
        __particle_draw(e);
}

__fastcall__ void particle_erase(particle_emitter_t *e) {
    if (__tgi_mode & 0x40)
        erase_gen(e);
    else
        __particle_erase(e);
}
