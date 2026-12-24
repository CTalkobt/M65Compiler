/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_with.c — <particle.h>'s particle_draw_with (#757): each live
 * particle to the program's function (characters, hardware sprites, bobs,
 * bigger dots), which erases what it draws itself
 */
#include <particle.h>

void particle_draw_with(particle_emitter_t *e, void (*f)(particle_t *p)) {
    particle_t *p = e->pool;
    unsigned char n = e->size;
    for (; n; n--, p++)
        if (p->life) f(p);
}
