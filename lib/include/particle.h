/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle.h — particle emitters (#757)
 *
 * An emitter spawns particles from a pool the program gives (no heap), moves
 * them by a style (const data: the presets are styles) and draws each as a
 * pixel on the TGI draw page, the byte under it saved and put back. Every
 * frame:
 *
 *   particle_erase(&e);         the saved bytes back (reverse order)
 *   particle_update(&e);        spawned by the rate, moved, aged, coloured, killed
 *   particle_draw(&e);          a pixel each
 *
 * Several emitters and <bob.h>'s bobs can share a frame: erase them all in
 * the reverse order of drawing. Positions and velocities are particle_fx,
 * __fixed(12, 4): 1/16 pixel, -2048 .. 2047.94 (the 640-pixel screen).
 * PARTICLE_PX(n) is n pixels (a constant is scaled when compiled).
 *
 * Drawing, on every TGI driver:
 *   - the 320x200 full-colour drivers (mega65-fcm.tgi, mega65-fcm2.tgi): a
 *     store, the byte under it saved;
 *   - the 640x200 drivers (mega65-ncm640.tgi, mega65-ncm2.tgi): the pixel's
 *     nibble, the byte under it saved;
 *   - the generic drivers (bitplanes, VIC-II bitmaps, text screens):
 *     tgi_getpixel / tgi_setpixel, the colour under it saved and put back at
 *     the particle's pixel (so erase before the update, the frame's order).
 * particle_draw_with gives each live particle to the program's function
 * instead (characters, sprites, bobs, bigger dots: the program erases them).
 *
 * The per-frame work is assembly (stdlib_asm/particle_core.s45); spawning is C
 * (stdlib/particle.c), with the library's own generator (xorshift,
 * particle_seed).
 */
#ifndef _PARTICLE_H
#define _PARTICLE_H

typedef __fixed(12, 4) particle_fx;            /* 1/16 pixel, -2048 .. 2047.94: covers 640 pixels */
#define PARTICLE_PX(n)   ((particle_fx)(n))     /* pixels (constants scaled at compile time) */

typedef struct {                                /* 16 bytes: indexed by shifts */
    particle_fx   x, y, vx, vy;                 /* position, velocity per frame */
    unsigned char life;                         /* frames left; 0: free */
    unsigned char age;                          /* frames lived (the colour ramp) */
    unsigned char color;                        /* the palette entry drawn */
    unsigned char kind;                         /* the program's */
    unsigned int  at;                           /* draw: the pixel's offset in the page's bank ($FFFF: not drawn) */
    unsigned char under;                        /* the byte under it */
    unsigned char user;                         /* the program's */
} particle_t;

typedef struct {                                /* how particles are spawned and moved */
    unsigned char rate;                         /* particles per frame, 4.4 (0x08: one every 2 frames); 0: bursts only */
    unsigned char life, life_rand;              /* frames: life + rand(0..life_rand) */
    unsigned char angle, spread;                /* direction (<sincos.h> units: 0 right, 64 up) +- spread; 128: all round */
    particle_fx   speed, speed_rand;            /* speed + rand(0..speed_rand) */
    particle_fx   ax, ay;                       /* added to the velocity each frame (gravity, wind) */
    unsigned char drag;                         /* velocity -= velocity * drag / 256 each frame; 0: none */
    unsigned char ramp_len, ramp_step;          /* colour ramp: by age over the life (ramp_step 0), or the next colour every ramp_step frames */
    const unsigned char *ramp;                  /* ramp_len palette entries; none (0): the colour tgi_color had at the spawn */
    unsigned char flags;                        /* PARTICLE_* */
} particle_style_t;
#define PARTICLE_KILL_OFFSCREEN 1               /* a particle leaving the screen dies */
#define PARTICLE_BOUNCE         2               /* off the emitter's floor: vy = -vy / 2 */
#define PARTICLE_NO_SAVE        4               /* no save-under (two pages, or the program clears) */

typedef struct {
    particle_t   *pool;
    unsigned char size, live, next, acc, on;    /* pool entries (<= 255), in use, free search start, rate fraction, spawning */
    const particle_style_t *style;
    particle_fx   x, y;                         /* where particles start */
    signed int    floor;                        /* PARTICLE_BOUNCE: y in pixels */
} particle_emitter_t;

/* The pool emptied, the emitter at (0, 0), stopped, floor at the screen's
 * bottom (tgi_getmaxy) */
void particle_init(particle_emitter_t *e, particle_t *pool, unsigned char size, const particle_style_t *style);
#define particle_style(e, s)     ((e)->style = (s))
#define particle_moveto(e, X, Y) ((e)->x = PARTICLE_PX(X), (e)->y = PARTICLE_PX(Y))
#define particle_start(e)        ((e)->on = 1)
#define particle_stop(e)         ((e)->on = 0)    /* live particles run to the end of their lives */
#define particle_count(e)        ((e)->live)
void particle_clear(particle_emitter_t *e);      /* every particle gone (erased if drawn) */

__fastcall__ unsigned char particle_burst(particle_emitter_t *e, unsigned char n);  /* spawned (fewer when full) */
__fastcall__ particle_t   *particle_spawn(particle_emitter_t *e);                   /* one by the style; NULL: full */

__fastcall__ void particle_update(particle_emitter_t *e);   /* spawn by rate, move, age, colour, kill */
__fastcall__ void particle_erase(particle_emitter_t *e);    /* the saved bytes back (reverse order) */
__fastcall__ void particle_draw(particle_emitter_t *e);     /* a pixel each on the TGI draw page */
void particle_draw_with(particle_emitter_t *e, void (*f)(particle_t *p));   /* each live particle to f instead */

__fastcall__ void particle_seed(unsigned int seed);         /* the library's own fast generator (xorshift) */
__fastcall__ unsigned int particle_rand(void);              /* its next number (never 0) */

/* presets, each its own library member: a program links the ones it names */
extern const particle_style_t particle_fire, particle_smoke, particle_sparks, particle_rain, particle_explosion;

#endif
