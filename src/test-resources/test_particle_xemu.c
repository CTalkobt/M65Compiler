/* test_particle_xemu.c — <particle.h>'s emitters (#757, step 1: the
 * 320x200 full-colour driver, particle_fire and particle_sparks)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] particle_init: the pool free, the floor the screen's bottom;
 *       particle_spawn by a style (direction, speed, life, the ramp's first
 *       colour), the pool's slots in turn, NULL when full; particle_burst
 *   [1] particle_update: acceleration, position, life and age; drag (the
 *       multiplier: v -= v * drag / 256, both signs); death at the end of
 *       the life
 *   [2] the colour ramp: every ramp_step frames, and by age over the life
 *       (the divider), the last colour kept
 *   [3] the rate (4.4: one every two frames; 2.5 a frame), particle_stop;
 *       PARTICLE_KILL_OFFSCREEN (each edge); PARTICLE_BOUNCE off the floor
 *   [4] particle_draw / particle_erase on mega65-fcm.tgi: the pixel drawn,
 *       the byte under it saved and put back; two on one pixel (reverse
 *       order); off the screen not drawn; one killed after it was drawn
 *       still erased; PARTICLE_NO_SAVE; particle_clear
 *   [5] the presets: fire spawned by its rate and kept in its pool for 200
 *       frames, sparks burst and fall; the generator's sequence (seeded)
 *   [6] $AA sentinel
 */
#pragma cc45 signed_default

#include <particle.h>
#include <tgi.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define RAW(f) (*(signed int *)&(f))

static particle_t pool[8];
static particle_t big[64];
static particle_emitter_t em;
static const unsigned char ramp5[5] = {20, 21, 22, 23, 24};
static particle_style_t st;

static void style(unsigned char angle, signed int speed, signed int ax, signed int ay, unsigned char drag,
                  unsigned char flags) {
    st.rate = 0;
    st.life = 50;
    st.life_rand = 0;
    st.angle = angle;
    st.spread = 0;
    RAW(st.speed) = speed;
    RAW(st.speed_rand) = 0;
    RAW(st.ax) = ax;
    RAW(st.ay) = ay;
    st.drag = drag;
    st.ramp_len = 5;
    st.ramp_step = 0;
    st.ramp = ramp5;
    st.flags = flags;
}

int main(void) {
    unsigned char ok, i, k;
    particle_t *p, *q;
    for (i = 0; i < 7; i++) OUT[i] = 0;
    tgi_install(tgi_static_stddrv);
    tgi_init();

    /* [0] */
    style(64, 32, 0, 0, 0, 0);                     /* up, 2 pixels a frame */
    particle_init(&em, pool, 8, &st);
    ok = em.live == 0 && em.floor == 199 && pool[7].life == 0 && pool[7].at == 0xFFFF && em.on == 0;
    particle_moveto(&em, 100, 50);
    p = particle_spawn(&em);
    ok = ok && p == &pool[0] && em.live == 1 && p->life == 50 && p->age == 0 && p->color == 20 &&
         RAW(p->x) == 1600 && RAW(p->y) == 800 && RAW(p->vx) == 0 && RAW(p->vy) == -31 && p->at == 0xFFFF;
    st.angle = 0;                                  /* right */
    q = particle_spawn(&em);
    ok = ok && q == &pool[1] && RAW(q->vx) == 31 && RAW(q->vy) == 0;
    st.angle = 160;                                /* down-left: cos -89, sin -89: vy = -(-23) */
    q = particle_spawn(&em);
    ok = ok && RAW(q->vx) == -23 && RAW(q->vy) == 23;
    ok = ok && particle_burst(&em, 10) == 5 && em.live == 8 && particle_spawn(&em) == 0;
    pool[3].life = 0;                              /* a free one found from next on */
    em.live--;
    ok = ok && particle_spawn(&em) == &pool[3];
    OUT[0] = ok;

    /* [1] */
    style(0, 32, 2, -3, 0, 0);
    particle_init(&em, pool, 8, &st);
    particle_moveto(&em, 10, 20);
    p = particle_spawn(&em);                       /* vx 31 */
    particle_update(&em);
    ok = RAW(p->vx) == 33 && RAW(p->vy) == -3 && RAW(p->x) == 160 + 33 && RAW(p->y) == 320 - 3 &&
         p->life == 49 && p->age == 1;
    st.drag = 128;                                 /* halved (truncated toward 0) */
    RAW(st.ax) = RAW(st.ay) = 0;
    RAW(p->vx) = 31;
    RAW(p->vy) = -31;
    particle_update(&em);
    ok = ok && RAW(p->vx) == 16 && RAW(p->vy) == -16;
    st.drag = 0;
    p->life = 2;
    particle_update(&em);
    ok = ok && p->life == 1 && em.live == 1;
    particle_update(&em);
    ok = ok && p->life == 0 && em.live == 0;
    OUT[1] = ok;

    /* [2] */
    style(0, 0, 0, 0, 0, 0);
    st.ramp_step = 3;
    particle_init(&em, pool, 8, &st);
    p = particle_spawn(&em);
    ok = p->color == 20;
    for (k = 1; k <= 20; k++) {
        particle_update(&em);
        if (p->color != ramp5[k / 3 > 4 ? 4 : k / 3]) ok = 0;
    }
    st.ramp_step = 0;                              /* by age over 10 frames */
    st.life = 10;
    particle_init(&em, pool, 8, &st);
    p = particle_spawn(&em);
    for (k = 1; k <= 9; k++) {
        particle_update(&em);                      /* age k, life 10 - k: k * 5 / 10 */
        if (p->color != ramp5[k / 2]) ok = 0;
    }
    OUT[2] = ok;

    /* [3] */
    style(0, 0, 0, 0, 0, 0);
    st.rate = 0x08;
    st.life = 200;
    particle_init(&em, pool, 8, &st);
    particle_start(&em);
    for (k = 0; k < 6; k++) particle_update(&em);
    ok = em.live == 3;
    st.rate = 0x28;                                /* 2.5 */
    particle_init(&em, big, 64, &st);
    particle_start(&em);
    for (k = 0; k < 4; k++) particle_update(&em);
    ok = ok && em.live == 10;
    particle_stop(&em);
    particle_update(&em);
    ok = ok && em.live == 10;
    /* off each edge */
    style(0, 0, 0, 0, 0, PARTICLE_KILL_OFFSCREEN);
    particle_init(&em, pool, 8, &st);
    p = particle_spawn(&em);
    RAW(p->x) = 319 * 16 + 15;                     /* the last pixel: kept */
    RAW(p->y) = 199 * 16 + 15;
    q = particle_spawn(&em);
    RAW(q->x) = 320 * 16;                          /* right */
    q = particle_spawn(&em);
    RAW(q->y) = 200 * 16;                          /* below */
    q = particle_spawn(&em);
    RAW(q->x) = -1;                                /* left */
    q = particle_spawn(&em);
    RAW(q->y) = -16;                               /* above */
    particle_update(&em);
    ok = ok && em.live == 1 && p->life == 49 && pool[1].life == 0 && pool[4].life == 0;
    /* the floor */
    style(0, 0, 0, 0, 0, PARTICLE_BOUNCE);
    particle_init(&em, pool, 8, &st);
    em.floor = 100;
    p = particle_spawn(&em);
    RAW(p->y) = 99 * 16;
    RAW(p->vy) = 40;
    particle_update(&em);                          /* 99 + 2.5 past 100: on it, vy -20 */
    ok = ok && RAW(p->y) == 1600 && RAW(p->vy) == -20;
    particle_update(&em);                          /* rising: no bounce */
    ok = ok && RAW(p->y) == 1580 && RAW(p->vy) == -20;
    OUT[3] = ok;

    /* [4] */
    tgi_setcolor(5);
    tgi_bar(0, 0, 319, 199);
    tgi_setcolor(9);
    tgi_setpixel(17, 33);
    style(0, 0, 0, 0, 0, 0);
    st.ramp_len = 0;
    particle_init(&em, pool, 8, &st);
    tgi_setcolor(40);
    p = particle_spawn(&em);
    RAW(p->x) = 17 * 16 + 9;                       /* pixel (17, 33) */
    RAW(p->y) = 33 * 16 + 3;
    tgi_setcolor(41);
    q = particle_spawn(&em);                       /* the same pixel, drawn after */
    q->x = p->x;
    q->y = p->y;
    tgi_setcolor(42);
    p = particle_spawn(&em);                       /* (319, 199) */
    RAW(p->x) = 319 * 16;
    RAW(p->y) = 199 * 16;
    p = particle_spawn(&em);                       /* off the screen */
    RAW(p->x) = 320 * 16;
    particle_draw(&em);
    ok = tgi_getpixel(17, 33) == 41 && tgi_getpixel(319, 199) == 42 && pool[0].under == 9 && pool[1].under == 40 &&
         pool[2].under == 5 && pool[0].at != 0xFFFF && pool[3].at == 0xFFFF && tgi_getpixel(16, 33) == 5;
    particle_erase(&em);
    ok = ok && tgi_getpixel(17, 33) == 9 && tgi_getpixel(319, 199) == 5 && pool[0].at == 0xFFFF &&
         pool[1].at == 0xFFFF;
    particle_draw(&em);
    pool[2].life = 1;                              /* dies in the update: still erased */
    particle_update(&em);
    ok = ok && pool[2].life == 0 && pool[2].at != 0xFFFF;
    particle_erase(&em);
    ok = ok && tgi_getpixel(319, 199) == 5 && tgi_getpixel(17, 33) == 9;
    st.flags = PARTICLE_NO_SAVE;
    particle_draw(&em);
    ok = ok && tgi_getpixel(17, 33) == 41 && pool[0].at == 0xFFFF;
    st.flags = 0;
    tgi_setcolor(9);
    tgi_setpixel(17, 33);
    particle_draw(&em);
    particle_clear(&em);                           /* erased, every slot free */
    ok = ok && tgi_getpixel(17, 33) == 9 && em.live == 0 && pool[0].life == 0 && pool[1].at == 0xFFFF;
    OUT[4] = ok;

    /* [5] */
    particle_seed(1);
    ok = particle_rand() == 0x8181 && particle_rand() != 0x8181;
    tgi_setcolor(0);
    tgi_bar(0, 0, 319, 199);
    particle_init(&em, big, 64, &particle_fire);
    particle_moveto(&em, 160, 190);
    particle_start(&em);
    k = 0;
    for (i = 0; i < 200; i++) {
        particle_erase(&em);
        particle_update(&em);
        particle_draw(&em);
        if (em.live > k) k = em.live;
    }
    ok = ok && k > 30 && k <= 64 && em.live > 0;
    particle_clear(&em);
    for (i = 0; i < 64; i++)
        if (big[i].life) ok = 0;
    particle_init(&em, big, 64, &particle_sparks);
    particle_moveto(&em, 160, 100);
    ok = ok && particle_burst(&em, 40) == 40;
    for (i = 0; i < 10; i++) {
        particle_erase(&em);
        particle_update(&em);
        particle_draw(&em);
    }
    k = 0;
    for (i = 0; i < 64; i++)
        if (big[i].life && RAW(big[i].vy) > 0) k++;
    ok = ok && k > 0;
    particle_clear(&em);
    OUT[5] = ok;

    tgi_done();
    tgi_uninstall();
    OUT[6] = 0xAA;
    return 0;
}
