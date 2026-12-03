/* particles — <particle.h>'s emitters (#757): a fire, two torches and
 * sparks on the 320x200 full-colour TGI screen, at 50 frames a second
 *
 * The fire is the particle_fire preset; the torches a copy of it with fewer
 * particles a frame and a narrower spread (a style is data: copy it and
 * change its fields). Fireworks go off at random: after 10 to 70 frames, at
 * a random spot, 16 to 47 sparks (now and then two bursts at once), each
 * burst its own colours, speed and lives, falling and bouncing off the
 * ground (the emitters' floor). A burst's colours are its emitter's style,
 * so each burst takes an emitter of its own (one with no sparks left, else
 * the one with the fewest), a copy of particle_sparks changed. Each frame
 * the emitters are erased in the reverse order they were drawn (the bytes
 * under the particles put back), updated and drawn again.
 *
 * A key quits. PARTICLE_CHECK builds a test that runs 300 frames, clears
 * the emitters and checks the picture is as it was.
 */
#include <particle.h>
#include <tgi.h>
#include <cbm.h>
#include <conio.h>
#include <stdio.h>

#define GROUND 185

#define NFW 4                                       /* firework emitters */

static particle_t fire_p[128], torch_p[2][48], fw_p[NFW][48];
static particle_emitter_t fire, torch[2], fw[NFW];
static particle_style_t torch_style, fw_style[NFW];

/* the fireworks' colours (the default palette's first 16): bright to dim */
static const unsigned char ramps[7][4] = {
    {1, 7, 8, 9},       /* gold */
    {1, 10, 2, 9},      /* red */
    {1, 13, 5, 11},     /* green */
    {1, 3, 14, 6},      /* blue */
    {1, 10, 4, 6},      /* purple */
    {1, 15, 12, 11},    /* silver */
    {7, 13, 3, 14},     /* yellow-green-cyan */
};

static unsigned int rnd(unsigned int n) { return particle_rand() % n; }

/* a burst: the emitter with no sparks left (else the fewest), its style a
 * copy of particle_sparks with this burst's colours, speed and lives */
static void firework(void) {
    unsigned char i, k = 0;
    particle_style_t *s;
    for (i = 1; i < NFW; i++)
        if (fw[i].live < fw[k].live) k = i;
    s = &fw_style[k];
    *s = particle_sparks;
    s->ramp = ramps[rnd(7)];
    /* speeds from almost 0 to the burst's most: the sparks fill the burst
     * (a narrow band of speeds would make a ring) */
    s->speed = (particle_fx)(2 + rnd(5)) / 16;                      /* 0.125 .. 0.375 */
    s->speed_rand = PARTICLE_PX(1.5) + (particle_fx)rnd(24) / 16;   /* + 0 .. 1.5-2.9 */
    s->life = (unsigned char)(20 + rnd(30));
    s->life_rand = (unsigned char)(10 + rnd(30));
    s->drag = (unsigned char)(2 + rnd(10));
    particle_moveto(&fw[k], 30 + rnd(260), 25 + rnd(110));
    particle_burst(&fw[k], (unsigned char)(16 + rnd(32)));
}

static void scene(void) {
    unsigned int y;
    tgi_setcolor(TGI_COLOR_BLACK);
    tgi_clear();
    for (y = GROUND + 1; y < 200; y += 2) {        /* the ground */
        tgi_setcolor((unsigned char)(y & 2 ? TGI_COLOR_BROWN : TGI_COLOR_GRAY1));
        tgi_bar(0, (int)y, 319, (int)y + 1);
    }
    tgi_setcolor(TGI_COLOR_GRAY2);                 /* the torches' posts */
    tgi_bar(38, 150, 42, GROUND);
    tgi_bar(278, 150, 282, GROUND);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(8, 4, "particle emitters: <particle.h>");
}

#ifdef PARTICLE_CHECK
static unsigned long sum(void) {
    unsigned long s = 0;
    unsigned int x, y;
    for (y = 0; y < 200; y += 3)
        for (x = 0; x < 320; x += 3) s += (unsigned long)tgi_getpixel(x, y) * (x * 7 + y * 3 + 1);
    return s;
}
#endif

int main(void) {
    unsigned int frames = 0;
    unsigned char i, most = 0, next;
#ifdef PARTICLE_CHECK
    unsigned long before;
#endif
    if (tgi_install(tgi_static_stddrv) != TGI_ERR_OK) {
        printf("no tgi driver\n");
        return 1;
    }
    tgi_init();
    scene();
#ifdef PARTICLE_CHECK
    before = sum();
#endif

    particle_init(&fire, fire_p, 128, &particle_fire);
    particle_moveto(&fire, 160, GROUND - 2);
    particle_start(&fire);

    torch_style = particle_fire;                   /* a smaller flame */
    torch_style.rate = 0x14;                       /* 1.25 a frame */
    torch_style.spread = 5;
    torch_style.life = 18;
    torch_style.life_rand = 10;
    for (i = 0; i < 2; i++) {
        particle_init(&torch[i], torch_p[i], 48, &torch_style);
        particle_moveto(&torch[i], i ? 280 : 40, 148);
        particle_start(&torch[i]);
    }

    for (i = 0; i < NFW; i++) {
        fw_style[i] = particle_sparks;
        particle_init(&fw[i], fw_p[i], 48, &fw_style[i]);
        fw[i].floor = GROUND;
    }
    particle_seed(1234);

    next = 20;
    for (;;) {
        waitvsync();
        for (i = NFW; i-- > 0;) particle_erase(&fw[i]);   /* the reverse of the drawing */
        particle_erase(&torch[1]);
        particle_erase(&torch[0]);
        particle_erase(&fire);
        if (!--next) {                             /* the next firework: 10-70 frames on */
            firework();
            if (!rnd(4)) firework();               /* now and then two at once */
            next = (unsigned char)(10 + rnd(61));
        }
        particle_update(&fire);
        particle_update(&torch[0]);
        particle_update(&torch[1]);
        for (i = 0; i < NFW; i++) particle_update(&fw[i]);
        particle_draw(&fire);
        particle_draw(&torch[0]);
        particle_draw(&torch[1]);
        for (i = 0; i < NFW; i++) particle_draw(&fw[i]);
        if (fire.live > most) most = fire.live;
        frames++;
#ifdef PARTICLE_CHECK
        if (frames == 300) break;
#else
        if (kbhit()) {
            cgetc();
            break;
        }
#endif
    }
    for (i = NFW; i-- > 0;) particle_clear(&fw[i]);
    particle_clear(&torch[1]);
    particle_clear(&torch[0]);
    particle_clear(&fire);
#ifdef PARTICLE_CHECK
    i = sum() == before && most > 40;
#endif
    tgi_done();
    tgi_uninstall();
#ifdef PARTICLE_CHECK
    if (i)
        printf("particles check ok, %u frames\n", frames);
    else
        printf("particles check failed\n");
#endif
    return 0;
}
