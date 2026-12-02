/* bob_demo — <bob.h>'s software sprites ("bobs", #756)
 *
 * Ten balls bounce over a picture on the 320x200 TGI screen. They are bobs
 * of a set on bob_blit: drawn into the page by DMA (tgi_putimage, a job a
 * column, colour 0 transparent), each one's background saved first and put
 * back next frame (BOB_ERASE_SAVE), in depth order: a ball lower on the
 * screen is nearer, so its depth is its y (bob_depth). Each ball spins: an
 * animation of four images, the highlight going round (bob_anim,
 * BOB_ANIM_LOOP). Two balls that touch (bob_hit) bounce apart. A star
 * circles above them all on a hardware sprite: a second set on bob_hw.
 *
 *   bob_erase(&balls);    what the balls covered back
 *   ...move, bob_depth, bob_hit...
 *   bob_animate(&balls);
 *   bob_draw(&balls);     back to front
 *   bob_draw(&stars);     the sprite's registers
 *
 * A key quits. BOB_CHECK builds a test that runs 150 frames, takes the
 * balls away (bob_done) and checks the picture came back as it was, then
 * reports on the text screen (src/test/test_examples.sh).
 */
#include <bob.h>
#include <tgi.h>
#include <sprites.h>
#include <cbm.h>
#include <conio.h>
#include <stdio.h>

#define BALL 20                 /* a ball's size */
#define NBALLS 10
#define ADDR(p) ((unsigned long)(unsigned int)(p))

static unsigned char pix[8][BALL * BALL];   /* 2 colours x 4 turns (stripes) */
static unsigned char saves[NBALLS][BALL * BALL];
static bob_image_t images[8];
static bob_t balls_b[NBALLS];
static unsigned char balls_o[NBALLS];
static bob_set_t balls;
static signed char vx[NBALLS], vy[NBALLS];

static const bob_frame_t red_f[4] = { { 0, 4 }, { 1, 4 }, { 2, 4 }, { 3, 4 } };
static const bob_frame_t green_f[4] = { { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 } };
static const bob_anim_t red = { red_f, 4, BOB_ANIM_LOOP };
static const bob_anim_t green = { green_f, 4, BOB_ANIM_LOOP };

/* the star: a hi-res sprite (24 x 21, a bit a pixel), 64-byte aligned */
static unsigned char spr[128];
static bob_image_t star_img;
static bob_t star_b[1];
static unsigned char star_o[1];
static bob_set_t stars;

/* the highlight's place for each turn (half pixels from the centre) */
static const signed char hx[4] = { -7, 7, 7, -7 }, hy[4] = { -7, -7, 7, 7 };

static void make_ball(unsigned char *p, unsigned char turn, unsigned char c1, unsigned char c2) {
    signed int x, y, dx, dy, ex, ey;
    unsigned int d, e;
    for (x = 0; x < BALL; x++)
        for (y = 0; y < BALL; y++) {
            dx = 2 * x - (BALL - 1);
            dy = 2 * y - (BALL - 1);
            ex = dx - hx[turn];
            ey = dy - hy[turn];
            d = (unsigned int)(dx * dx + dy * dy);
            e = (unsigned int)(ex * ex + ey * ey);
            p[x * BALL + y] = d >= BALL * BALL ? 0 : e < 30 ? TGI_COLOR_WHITE : d < 160 ? c2 : c1;
        }
}

static void make_images(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) {
        make_ball(pix[i], i & 3, i < 4 ? TGI_COLOR_RED : TGI_COLOR_GREEN,
                  i < 4 ? TGI_COLOR_LIGHTRED : TGI_COLOR_LIGHTGREEN);
        images[i].img.w = BALL;
        images[i].img.h = BALL;
        images[i].img.bpp = 8;
        images[i].img.transparent = 0;
        images[i].img.data = ADDR(pix[i]);
        images[i].fmt = BOB_FMT_FCM;
        images[i].hot_x = BALL / 2;     /* (x, y) is the ball's centre */
        images[i].hot_y = BALL / 2;
        images[i].box_x = 3;            /* a hit box inside the round */
        images[i].box_y = 3;
        images[i].box_w = BALL - 6;
        images[i].box_h = BALL - 6;
    }
}

static void make_star(void) {
    static const unsigned long rows[21] = {
        0x001000, 0x001000, 0x003800, 0x003800, 0x007C00, 0x007C00, 0xFFFFFE, 0x7FFFFC, 0x3FFFF8, 0x1FFFF0,
        0x0FFFE0, 0x0FFFE0, 0x1FFFF0, 0x1FEFF0, 0x3F83F8, 0x3E00F8, 0x7C007C, 0x70001C, 0x60000C, 0x000000,
        0x000000,
    };
    unsigned long a = (ADDR(spr) + 63) & ~63UL;
    unsigned char *p = (unsigned char *)(unsigned int)a;
    unsigned char r;
    for (r = 0; r < 21; r++) {
        p[r * 3] = (unsigned char)(rows[r] >> 16);
        p[r * 3 + 1] = (unsigned char)(rows[r] >> 8);
        p[r * 3 + 2] = (unsigned char)rows[r];
    }
    star_img.img.w = 24;
    star_img.img.h = 21;
    star_img.img.bpp = 1;
    star_img.img.data = a;
    star_img.fmt = BOB_FMT_HW;
    star_img.hot_x = 12;
    star_img.hot_y = 10;
    star_img.color = TGI_COLOR_YELLOW;
}

static void picture(void) {
    signed int y, x;
    for (y = 0; y < 200; y += 8) {
        tgi_setcolor((unsigned char)(y < 100 ? (y & 8 ? TGI_COLOR_BLUE : TGI_COLOR_LIGHTBLUE)
                                               : (y & 8 ? TGI_COLOR_BROWN : TGI_COLOR_ORANGE)));
        tgi_bar(0, y, 319, y + 7);
    }
    tgi_setcolor(TGI_COLOR_GRAY3);
    for (x = 0; x < 320; x += 40) tgi_line(x, 100, 160, 199);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(8, 4, "bobs: depth, save-under, animation");
}

/* the circle the star goes round: sin in 1/64ths */
static const signed char sine[32] = {
    0, 12, 24, 35, 45, 53, 59, 62, 64, 62, 59, 53, 45, 35, 24, 12,
    0, -12, -24, -35, -45, -53, -59, -62, -64, -62, -59, -53, -45, -35, -24, -12,
};

#ifdef BOB_CHECK
static unsigned long sum(void) {
    signed int x, y;
    unsigned long s = 0;
    for (y = 0; y < 200; y += 3)
        for (x = 0; x < 320; x++) s += (unsigned long)tgi_getpixel(x, y) * (unsigned)(x * 7 + y * 3 + 1);
    return s;
}
#endif

int main(void) {
    unsigned char i, t = 0;
    unsigned int frames = 0;
    bob_t *b, *o;
#ifdef BOB_CHECK
    unsigned long before;
#endif
    make_images();
    make_star();
    if (tgi_install(tgi_static_stddrv) != TGI_ERR_OK) {
        puts("no memory for the screen");
        return 1;
    }
    tgi_init();
    picture();
#ifdef BOB_CHECK
    before = sum();
#endif
    bob_init(&balls, &bob_blit, balls_b, balls_o, NBALLS, images, 8, BOB_ERASE_SAVE);
    for (i = 0; i < NBALLS; i++) {
        b = bob_add(&balls, 0, 20 + i * 28, 40 + (i * 37) % 140, 0);
        b->save = ADDR(saves[i]);
        bob_anim(b, (i & 1) ? &green : &red);
        b->frame = i & 3;
        vx[i] = (signed char)((i & 1) ? 1 + (i % 3) : -1 - (i % 3));
        vy[i] = (signed char)((i & 2) ? 1 + (i % 2) : -2 + (i % 2));
    }
    bob_init(&stars, &bob_hw, star_b, star_o, 1, &star_img, 1, BOB_ERASE_NONE);
    bob_add(&stars, 0, 160, 100, 0);

    for (;;) {
        waitvsync();
        bob_erase(&balls);
        for (i = 0; i < NBALLS; i++) {
            b = &balls_b[i];
            bob_move(b, vx[i], vy[i]);
            if (b->x < BALL / 2 || b->x > 319 - BALL / 2) vx[i] = (signed char)-vx[i], bob_move(b, 2 * vx[i], 0);
            if (b->y < 24 || b->y > 199 - BALL / 2) vy[i] = (signed char)-vy[i], bob_move(b, 0, 2 * vy[i]);
            bob_depth(&balls, b, (unsigned char)b->y);     /* lower is nearer */
        }
        for (i = 0; i < NBALLS; i++) {                     /* touching: apart */
            b = &balls_b[i];
            o = bob_hit(&balls, b, 1);
            if (o && o > b) {
                if ((o->x - b->x > 0) == (vx[i] > 0)) vx[i] = (signed char)-vx[i];
                if ((o->y - b->y > 0) == (vy[i] > 0)) vy[i] = (signed char)-vy[i];
            }
        }
        bob_animate(&balls);
        bob_draw(&balls);
        t++;
        bob_pos(&star_b[0], 160 + sine[(t >> 1) & 31], 100 + sine[((t >> 1) + 8) & 31] / 2 * 3 / 2);
        bob_draw(&stars);
        frames++;
#ifdef BOB_CHECK
        if (frames == 150) break;
#else
        if (kbhit()) {
            cgetc();
            break;
        }
#endif
    }
    bob_done(&stars);
    bob_done(&balls);
#ifdef BOB_CHECK
    i = sum() == before;
#endif
    tgi_done();
    tgi_uninstall();
#ifdef BOB_CHECK
    if (i)
        printf("bob demo check ok, %u frames\n", frames);
    else
        printf("bob demo check failed\n");
#endif
    return 0;
}
