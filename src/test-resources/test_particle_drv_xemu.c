/* test_particle_drv_xemu.c — <particle.h> on the other TGI drivers (#757,
 * step 2: the 640x200 and generic drivers, particle_draw_with, the presets
 * particle_smoke, particle_rain and particle_explosion)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] mega65-ncm640.tgi: a particle's nibble drawn, the byte under it
 *       saved; two particles in one byte (both nibbles) put back right in
 *       reverse order; the last pixel; off the screen not drawn; one killed
 *       after it was drawn still erased; PARTICLE_NO_SAVE; particle_clear
 *   [1] a generic driver (mega65-bp320.tgi): drawn and erased through
 *       tgi_setpixel / tgi_getpixel, two on one pixel, off the screen,
 *       PARTICLE_NO_SAVE, tgi_color kept; particle_clear
 *   [2] particle_draw_with: each live particle to the function, in pool
 *       order, nothing drawn or saved
 *   [3] the presets: smoke rises, rain falls (and splashes off the floor),
 *       an explosion bursts all round; each run 120 frames on the
 *       full-colour driver and cleared: the screen as it was
 *   [4] $AA sentinel
 */
#pragma cc45 signed_default

#include <particle.h>
#include <tgi.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define RAW(f) (*(signed int *)&(f))

static particle_t pool[8];
static particle_t big[64];
static particle_emitter_t em;
static particle_style_t st;
static particle_t *seen[8];
static unsigned char nseen;

static void plain(unsigned char flags) {
    st.rate = 0;
    st.life = 50;
    st.life_rand = 0;
    st.angle = 0;
    st.spread = 0;
    RAW(st.speed) = 0;
    RAW(st.speed_rand) = 0;
    RAW(st.ax) = 0;
    RAW(st.ay) = 0;
    st.drag = 0;
    st.ramp_len = 0;
    st.ramp_step = 0;
    st.ramp = 0;
    st.flags = flags;
}

/* a particle at pixel (x, y) in colour c (the colour at the spawn) */
static particle_t *at(signed int x, signed int y, unsigned char c) {
    particle_t *p;
    tgi_setcolor(c);
    p = particle_spawn(&em);
    RAW(p->x) = x * 16 + 7;
    RAW(p->y) = y * 16 + 9;
    return p;
}

static void see(particle_t *p) {
    if (nseen < 8) seen[nseen] = p;
    nseen++;
}

/* the screen's pixels, every third (sum of colour * position) */
static unsigned long sum(void) {
    unsigned long s = 0;
    unsigned int x, y;
    for (y = 0; y < 200; y += 3)
        for (x = 0; x < 320; x += 3) s += (unsigned long)tgi_getpixel(x, y) * (x * 7 + y * 3 + 1);
    return s;
}

/* n frames of a preset from (x, y); the highest count */
static unsigned char run(const particle_style_t *s, signed int x, signed int y, unsigned char n, unsigned char burst) {
    unsigned char i, most = 0;
    particle_init(&em, big, 64, s);
    em.floor = 150;
    particle_moveto(&em, x, y);
    particle_start(&em);
    if (burst) particle_burst(&em, burst);
    for (i = 0; i < n; i++) {
        particle_erase(&em);
        particle_update(&em);
        particle_draw(&em);
        if (em.live > most) most = em.live;
    }
    return most;
}

int main(void) {
    unsigned char ok, i, k;
    particle_t *p, *q;
    unsigned long before;
    for (i = 0; i < 5; i++) OUT[i] = 0;

    /* [0] */
    ok = tgi_install(tgi_static_ncm640) == TGI_ERR_OK;
    tgi_init();
    tgi_setcolor(5);
    tgi_bar(0, 0, 639, 199);
    tgi_setcolor(9);
    tgi_setpixel(17, 33);                          /* the high nibble of a byte */
    plain(0);
    particle_init(&em, pool, 8, &st);
    p = at(17, 33, 12);
    q = at(16, 33, 13);                            /* the same byte's low nibble */
    at(639, 199, 3);
    at(640, 10, 4);                                /* off the screen */
    at(17, 33, 7);                                 /* on the first one */
    particle_draw(&em);
    ok = ok && tgi_getpixel(17, 33) == 7 && tgi_getpixel(16, 33) == 13 && tgi_getpixel(18, 33) == 5 &&
         tgi_getpixel(15, 33) == 5 && tgi_getpixel(639, 199) == 3 && tgi_getpixel(638, 199) == 5 &&
         p->at == q->at && p->at != 0xFFFF && pool[3].at == 0xFFFF && tgi_getpixel(17, 34) == 5;
    particle_erase(&em);
    ok = ok && tgi_getpixel(17, 33) == 9 && tgi_getpixel(16, 33) == 5 && tgi_getpixel(639, 199) == 5 &&
         p->at == 0xFFFF && pool[4].at == 0xFFFF;
    particle_draw(&em);
    pool[2].life = 1;                              /* dies in the update: still erased */
    particle_update(&em);
    ok = ok && pool[2].life == 0 && pool[2].at != 0xFFFF;
    particle_erase(&em);
    ok = ok && tgi_getpixel(639, 199) == 5 && tgi_getpixel(17, 33) == 9 && tgi_getpixel(16, 33) == 5;
    st.flags = PARTICLE_NO_SAVE;
    particle_draw(&em);
    ok = ok && tgi_getpixel(16, 33) == 13 && p->at == 0xFFFF;
    st.flags = 0;
    tgi_setcolor(5);
    tgi_setpixel(16, 33);
    tgi_setpixel(17, 33);
    particle_draw(&em);
    particle_clear(&em);
    ok = ok && tgi_getpixel(16, 33) == 5 && tgi_getpixel(17, 33) == 5 && em.live == 0 && pool[0].life == 0;
    tgi_done();
    tgi_uninstall();
    OUT[0] = ok;

    /* [1] */
    tgi_install(tgi_static_bp320);
    tgi_init();
    tgi_setcolor(5);
    tgi_bar(0, 0, 319, 199);
    tgi_setcolor(9);
    tgi_setpixel(17, 33);
    plain(0);
    particle_init(&em, pool, 8, &st);
    p = at(17, 33, 40);
    q = at(17, 33, 41);                            /* the same pixel, drawn after */
    at(319, 199, 42);
    at(320, 10, 43);                               /* off the screen */
    at(-1, 10, 44);
    tgi_setcolor(77);
    particle_draw(&em);
    ok = tgi_getpixel(17, 33) == 41 && tgi_getpixel(319, 199) == 42 && p->under == 9 && q->under == 40 &&
         pool[2].under == 5 && p->at != 0xFFFF && pool[3].at == 0xFFFF && pool[4].at == 0xFFFF &&
         tgi_getpixel(18, 33) == 5 && tgi_getpixel(0, 10) == 5 && tgi_getcolor() == 77;
    particle_erase(&em);
    ok = ok && tgi_getpixel(17, 33) == 9 && tgi_getpixel(319, 199) == 5 && p->at == 0xFFFF && q->at == 0xFFFF &&
         tgi_getcolor() == 77;
    st.flags = PARTICLE_NO_SAVE;
    particle_draw(&em);
    ok = ok && tgi_getpixel(17, 33) == 41 && p->at == 0xFFFF;
    st.flags = 0;
    tgi_setcolor(9);                               /* what PARTICLE_NO_SAVE left, cleared */
    tgi_setpixel(17, 33);
    tgi_setcolor(5);
    tgi_setpixel(319, 199);
    particle_draw(&em);
    particle_clear(&em);
    ok = ok && tgi_getpixel(17, 33) == 9 && tgi_getpixel(319, 199) == 5 && em.live == 0 && pool[1].at == 0xFFFF;
    tgi_done();
    tgi_uninstall();
    OUT[1] = ok;

    /* [2] */
    tgi_install(tgi_static_stddrv);
    tgi_init();
    tgi_setcolor(0);
    tgi_bar(0, 0, 319, 199);
    plain(0);
    particle_init(&em, pool, 8, &st);
    at(10, 10, 3);
    at(11, 10, 4);
    at(12, 10, 5);
    pool[1].life = 0;                              /* dead: not given */
    nseen = 0;
    particle_draw_with(&em, see);
    ok = nseen == 2 && seen[0] == &pool[0] && seen[1] == &pool[2] && pool[0].at == 0xFFFF &&
         tgi_getpixel(10, 10) == 0 && tgi_getpixel(12, 10) == 0;
    OUT[2] = ok;

    /* [3] */
    tgi_setcolor(6);
    tgi_bar(0, 100, 319, 199);
    before = sum();
    particle_seed(77);
    k = run(&particle_smoke, 160, 140, 120, 0);
    ok = k > 40 && k <= 64;
    for (i = k = 0; i < 64; i++)                   /* rising */
        if (big[i].life && RAW(big[i].y) < 140 * 16) k++;
    ok = ok && k > 20;
    particle_clear(&em);
    k = run(&particle_rain, 100, 0, 120, 0);
    ok = ok && k > 30;
    for (i = k = 0; i < 64; i++)                   /* falling, some off the floor */
        if (big[i].life && RAW(big[i].y) > 0 && RAW(big[i].y) <= 150 * 16) k++;
    ok = ok && k > 20;
    particle_clear(&em);
    k = run(&particle_explosion, 160, 100, 1, 48);
    ok = ok && k == 48;
    for (i = k = 0; i < 64; i++) {                 /* all round: each quarter */
        if (!big[i].life) continue;
        if (RAW(big[i].vx) > 0 && RAW(big[i].vy) > 0) k |= 1;
        if (RAW(big[i].vx) < 0 && RAW(big[i].vy) > 0) k |= 2;
        if (RAW(big[i].vx) < 0 && RAW(big[i].vy) < 0) k |= 4;
        if (RAW(big[i].vx) > 0 && RAW(big[i].vy) < 0) k |= 8;
    }
    ok = ok && k == 15;
    for (i = 0; i < 60; i++) {
        particle_erase(&em);
        particle_update(&em);
        particle_draw(&em);
    }
    ok = ok && em.live == 0;                       /* 40 frames at most */
    particle_clear(&em);
    ok = ok && sum() == before;
    OUT[3] = ok;

    tgi_done();
    tgi_uninstall();
    OUT[4] = 0xAA;
    return 0;
}
