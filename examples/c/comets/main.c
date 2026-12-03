/* comets — <particle.h>'s emitters with <bob.h>'s software sprites (#757)
 *
 * Five balls bounce over a picture on the 320x200 full-colour TGI screen,
 * each dragging a fiery tail. The balls are bobs of a set on bob_blit (drawn
 * into the page by DMA, each one's background saved: BOB_ERASE_SAVE); each
 * tail is an emitter of its own following its ball, its style a copy of
 * particle_fire pointed away from the ball's way (a style is data). Two
 * balls that touch (bob_hit) blow up: a particle_explosion burst at each,
 * the balls hidden for a second, then back somewhere else.
 *
 * Particles and bobs share the frame: what is drawn later is erased first,
 * so each byte comes back as it was under it.
 *
 *   draw:   the tails, the balls (in front of their tails), the explosions
 *   erase:  the explosions, the balls, the tails (the reverse)
 *
 * A key quits. COMETS_CHECK builds a test that runs 300 frames, takes it all
 * away (particle_clear, bob_done) and checks the picture came back as it
 * was and balls blew up, then reports on the text screen
 * (src/test/test_examples.sh).
 */
#include <particle.h>
#include <bob.h>
#include <tgi.h>
#include <cbm.h>
#include <conio.h>
#include <stdio.h>

#define BALL 16                 /* a ball's size */
#define N 5                     /* balls */
#define NBOOM 2                 /* explosion emitters */
#define GONE 50                 /* frames a ball is away after blowing up */
#define ADDR(p) ((unsigned long)(unsigned int)(p))

static unsigned char pix[N][BALL * BALL];       /* stripes: column by column */
static unsigned char saves[N][BALL * BALL];
static bob_image_t images[N];
static bob_t balls_b[N];
static unsigned char balls_o[N];
static bob_set_t balls;
static signed char vx[N], vy[N];
static unsigned char away[N];                   /* frames until it is back (0: here) */

static particle_t tail_p[N][40], boom_p[NBOOM][64];
static particle_emitter_t tail[N], boom[NBOOM];
static particle_style_t tail_s[N];

static const unsigned char body[N] = {TGI_COLOR_RED, TGI_COLOR_GREEN, TGI_COLOR_BLUE, TGI_COLOR_PURPLE,
                                      TGI_COLOR_CYAN};
static const unsigned char shade[N] = {TGI_COLOR_LIGHTRED, TGI_COLOR_LIGHTGREEN, TGI_COLOR_LIGHTBLUE,
                                       TGI_COLOR_LIGHTRED, TGI_COLOR_LIGHTBLUE};

/* 16 directions (<sincos.h>'s units, angle k * 16): cos and sin * 64 */
static const signed char dcos[16] = {64, 59, 45, 24, 0, -24, -45, -59, -64, -59, -45, -24, 0, 24, 45, 59};
static const signed char dsin[16] = {0, 24, 45, 59, 64, 59, 45, 24, 0, -24, -45, -59, -64, -59, -45, -24};

static unsigned int rnd(unsigned int n) { return particle_rand() % n; }

static void make_images(void) {
    unsigned char i;
    signed int x, y, dx, dy, d, e;
    for (i = 0; i < N; i++) {
        for (x = 0; x < BALL; x++)
            for (y = 0; y < BALL; y++) {
                dx = 2 * x - (BALL - 1);
                dy = 2 * y - (BALL - 1);
                d = dx * dx + dy * dy;
                e = (dx + 5) * (dx + 5) + (dy + 5) * (dy + 5);
                pix[i][x * BALL + y] =
                    d >= BALL * BALL ? 0 : e < 20 ? TGI_COLOR_WHITE : d < 100 ? shade[i] : body[i];
            }
        images[i].img.w = BALL;
        images[i].img.h = BALL;
        images[i].img.bpp = 8;
        images[i].img.transparent = 0;
        images[i].img.data = ADDR(pix[i]);
        images[i].fmt = BOB_FMT_FCM;
        images[i].hot_x = BALL / 2;     /* (x, y) is the ball's centre */
        images[i].hot_y = BALL / 2;
        images[i].box_x = 2;            /* a hit box inside the round */
        images[i].box_y = 2;
        images[i].box_w = BALL - 4;
        images[i].box_h = BALL - 4;
    }
}

static void picture(void) {
    signed int y, x;
    tgi_setcolor(TGI_COLOR_BLACK);
    tgi_clear();
    tgi_setcolor(TGI_COLOR_GRAY1);                 /* stars */
    for (y = 0; y < 30; y++) tgi_setpixel((signed int)rnd(320), 14 + (signed int)rnd(186));
    tgi_setcolor(TGI_COLOR_GRAY2);                 /* a grid on the ground */
    for (x = 0; x <= 320; x += 32) tgi_line(160 + (x - 160) / 4, 140, x, 199);
    for (y = 140; y < 200; y += 12) tgi_line(0, y, 319, y);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(8, 4, "comets: particles and bobs");
}

/* the tail's way: away from the ball's (the nearest of 16; screen y down) */
static void point_tail(unsigned char i) {
    unsigned char k, best = 0;
    signed int dot, most = -32767;
    for (k = 0; k < 16; k++) {
        dot = -vx[i] * dcos[k] + vy[i] * dsin[k];
        if (dot > most) most = dot, best = k;
    }
    tail_s[i].angle = (unsigned char)(best * 16);
}

/* a ball somewhere new, its way and its tail's */
static void place(unsigned char i) {
    bob_pos(&balls_b[i], 30 + (signed int)rnd(260), 30 + (signed int)rnd(140));
    vx[i] = (signed char)(1 + rnd(3));
    if (rnd(2)) vx[i] = (signed char)-vx[i];
    vy[i] = (signed char)(1 + rnd(2));
    if (rnd(2)) vy[i] = (signed char)-vy[i];
    point_tail(i);
}

/* a ball blows up: a burst where it is, hidden, its tail stopped */
static void blow_up(unsigned char i) {
    unsigned char k = boom[0].live <= boom[1].live ? 0 : 1;
    particle_moveto(&boom[k], balls_b[i].x, balls_b[i].y);
    particle_burst(&boom[k], 32);
    bob_hide(&balls_b[i]);
    particle_stop(&tail[i]);
    away[i] = GONE;
}

#ifdef COMETS_CHECK
static unsigned long sum(void) {
    signed int x, y;
    unsigned long s = 0;
    for (y = 0; y < 200; y += 3)
        for (x = 0; x < 320; x++) s += (unsigned long)tgi_getpixel(x, y) * (unsigned)(x * 7 + y * 3 + 1);
    return s;
}
#endif

int main(void) {
    unsigned char i, j, flip, booms = 0;
    unsigned int frames = 0;
    bob_t *b, *o;
#ifdef COMETS_CHECK
    unsigned long before;
#endif
    make_images();
    if (tgi_install(tgi_static_stddrv) != TGI_ERR_OK) {
        puts("no memory for the screen");
        return 1;
    }
    tgi_init();
    particle_seed(2026);
    picture();
#ifdef COMETS_CHECK
    before = sum();
#endif
    bob_init(&balls, &bob_blit, balls_b, balls_o, N, images, N, BOB_ERASE_SAVE);
    for (i = 0; i < N; i++) {
        tail_s[i] = particle_fire;                 /* a smaller, sideways flame */
        tail_s[i].rate = 0x20;                     /* 2 a frame */
        tail_s[i].life = 10;
        tail_s[i].life_rand = 10;
        tail_s[i].spread = 12;
        tail_s[i].ay = PARTICLE_PX(0);
        b = bob_add(&balls, i, 0, 0, i);
        b->save = ADDR(saves[i]);
        place(i);
        particle_init(&tail[i], tail_p[i], 40, &tail_s[i]);
        particle_start(&tail[i]);
    }
    for (i = 0; i < NBOOM; i++) particle_init(&boom[i], boom_p[i], 64, &particle_explosion);

    for (;;) {
        waitvsync();
        for (i = NBOOM; i-- > 0;) particle_erase(&boom[i]);   /* the reverse of the drawing */
        bob_erase(&balls);
        for (i = N; i-- > 0;) particle_erase(&tail[i]);

        for (i = 0; i < N; i++) {
            b = &balls_b[i];
            if (away[i]) {                         /* blown up: back after a while */
                if (!--away[i]) {
                    place(i);
                    if (bob_hit(&balls, b, 1))
                        away[i] = 1;               /* on another: try again next frame */
                    else {
                        bob_show(b);
                        particle_start(&tail[i]);
                    }
                }
                continue;
            }
            flip = 0;
            bob_move(b, vx[i], vy[i]);
            if (b->x < BALL / 2 || b->x > 319 - BALL / 2) vx[i] = (signed char)-vx[i], bob_move(b, 2 * vx[i], 0), flip = 1;
            if (b->y < 20 || b->y > 199 - BALL / 2) vy[i] = (signed char)-vy[i], bob_move(b, 0, 2 * vy[i]), flip = 1;
            if (flip) point_tail(i);
            particle_moveto(&tail[i], b->x, b->y);
        }
        for (i = 0; i < N; i++) {                  /* two touching: both blow up */
            if (away[i]) continue;
            o = bob_hit(&balls, &balls_b[i], 1);
            if (!o) continue;
            j = (unsigned char)(o - balls_b);
            blow_up(i);
            blow_up(j);
            booms++;
        }

        for (i = 0; i < N; i++) particle_update(&tail[i]);
        for (i = 0; i < NBOOM; i++) particle_update(&boom[i]);
        for (i = 0; i < N; i++) particle_draw(&tail[i]);
        bob_draw(&balls);
        for (i = 0; i < NBOOM; i++) particle_draw(&boom[i]);
        frames++;
#ifdef COMETS_CHECK
        if (frames == 300) break;
#else
        if (kbhit()) {
            cgetc();
            break;
        }
#endif
    }
    for (i = NBOOM; i-- > 0;) particle_clear(&boom[i]);
    bob_done(&balls);
    for (i = N; i-- > 0;) particle_clear(&tail[i]);
#ifdef COMETS_CHECK
    i = sum() == before && booms > 0;
#endif
    tgi_done();
    tgi_uninstall();
#ifdef COMETS_CHECK
    if (i)
        printf("comets check ok, %u frames, %u collisions\n", frames, (unsigned int)booms);
    else
        printf("comets check failed (%u collisions)\n", (unsigned int)booms);
#endif
    return 0;
}
