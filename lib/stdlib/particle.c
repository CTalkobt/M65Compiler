/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle.c — <particle.h>'s emitters (#757): init, clear, spawning, the
 * generator; particle_update's spawning by the rate (the rest of a frame is
 * stdlib_asm/particle_core.s45's)
 */

/* Written for standard C signedness */
#pragma cc45 signed_default

#include <particle.h>
#include <tgi.h>
#include <tgi/tgi-kernel.h>
#include <stddef.h>

/* a particle_fx's 16 bits (1/16 pixel) */
#define RAW(f) (*(signed int *)&(f))

/* particle_core.s45's: each live particle moved, aged, coloured, killed */
__fastcall__ void __particle_step(particle_emitter_t *e);

static unsigned int seed = 0xACE1;

__fastcall__ void particle_seed(unsigned int s) {
    seed = s ? s : 0xACE1;
}

/* xorshift (7, 9, 8): all 65535 non-zero numbers */
__fastcall__ unsigned int particle_rand(void) {
    unsigned int s = seed;
    s ^= s << 7;
    s ^= s >> 9;
    s ^= s << 8;
    return seed = s;
}

/* 0 .. n - 1 */
static unsigned int below(unsigned int n) {
    return (unsigned int)(((unsigned long)particle_rand() * n) >> 16);
}

/* sin for 0 .. 64 (a quarter): 127 * sin, <sincos.h>'s values */
static const unsigned char quarter[65] = {
    0,   3,   6,   9,   12,  16,  19,  22,  25,  28,  31,  34,  37,  40,  43,  46,  49,
    51,  54,  57,  59,  62,  65,  67,  70,  73,  75,  78,  80,  82,  85,  87,  89,
    91,  94,  96,  98,  100, 102, 103, 105, 107, 108, 110, 112, 113, 114, 116, 117,
    118, 119, 120, 121, 122, 123, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127};

static int isin(unsigned char a) {
    unsigned char q = a & 63;
    int v;
    if (a & 64) q = (unsigned char)(64 - q);
    v = quarter[q];
    return (a & 128) ? -v : v;
}

void particle_init(particle_emitter_t *e, particle_t *pool, unsigned char size, const particle_style_t *style) {
    unsigned char i;
    e->pool = pool;
    e->size = size;
    e->live = e->next = e->acc = e->on = 0;
    e->style = style;
    RAW(e->x) = RAW(e->y) = 0;
    e->floor = (int)tgi_getmaxy();
    for (i = 0; i < size; i++) {
        pool[i].life = 0;
        pool[i].at = 0xFFFF;
    }
}

void particle_clear(particle_emitter_t *e) {
    unsigned char i;
    particle_erase(e);
    for (i = 0; i < e->size; i++) {
        e->pool[i].life = 0;
        e->pool[i].at = 0xFFFF;
    }
    e->live = e->next = e->acc = 0;
}

__fastcall__ particle_t *particle_spawn(particle_emitter_t *e) {
    const particle_style_t *s = e->style;
    particle_t *p;
    unsigned char i = e->next, n = e->size, a;
    int sp;
    if (e->live >= n) return NULL;
    for (;;) {                       /* a free one from next on (there is one) */
        if (i >= n) i = 0;
        p = &e->pool[i];
        if (!p->life) break;
        i++;
    }
    e->next = (unsigned char)(i + 1);
    e->live++;
    p->x = e->x;
    p->y = e->y;
    p->life = s->life;
    if (s->life_rand) p->life += (unsigned char)below((unsigned int)s->life_rand + 1);
    if (!p->life) p->life = 1;
    p->age = 0;
    a = s->angle;
    if (s->spread >= 128) a = (unsigned char)particle_rand();
    else if (s->spread) a += (unsigned char)(below(2u * s->spread + 1) - s->spread);
    sp = RAW(s->speed);
    if (RAW(s->speed_rand) > 0) sp += (int)below((unsigned int)RAW(s->speed_rand) + 1);
    RAW(p->vx) = (int)(((long)sp * isin((unsigned char)(a + 64))) >> 7);
    RAW(p->vy) = (int)(-(((long)sp * isin(a)) >> 7));
    p->color = s->ramp_len ? s->ramp[0] : tgi_color;
    p->kind = 0;
    p->at = 0xFFFF;
    p->user = 0;
    return p;
}

__fastcall__ unsigned char particle_burst(particle_emitter_t *e, unsigned char n) {
    unsigned char k = 0;
    while (k < n && particle_spawn(e)) k++;
    return k;
}

__fastcall__ void particle_update(particle_emitter_t *e) {
    unsigned int n;
    if (e->on && e->style->rate) {
        n = (unsigned int)e->acc + e->style->rate;
        e->acc = (unsigned char)(n & 15);
        for (n >>= 4; n; n--)
            if (!particle_spawn(e)) break;
    }
    __particle_step(e);
}
