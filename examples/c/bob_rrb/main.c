/* bob_rrb — <bob.h>'s software sprites on the raster rewrite buffer (#756)
 *
 * Thirty spinning balls bounce over a picture on the 320x200 TGI screen.
 * They are bobs of a set on bob_rrb: not drawn into the page at all, but
 * GOTOX tokens and characters in cells after each row of the screen, which
 * the VIC-IV draws over the picture as it builds each raster line. So
 * nothing is erased, and the picture is never touched. A ball is placed to
 * the pixel vertically by the GOTOX token's Y offset: its image is columns
 * of characters with a blank one at each end (bob_chars_from_rows). Lower
 * balls are nearer (bob_depth by y); a second set of three big balls is in
 * front of them all (a set made later is in front).
 *
 *   ...move, bob_depth...
 *   bob_animate(&balls);
 *   bob_draw(&balls);     the rows' cells written, back to front
 *   bob_draw(&big);
 *
 * A key quits. BOB_CHECK builds a test that runs 150 frames, checks the
 * picture was not touched and that bob_done left only tokens, then reports
 * on the text screen (src/test/test_examples.sh).
 */
#include <bob.h>
#include <tgi.h>
#include <far_ptr.h>
#include <cbm.h>
#include <conio.h>
#include <stdio.h>

#define BALL 16                 /* a ball's size */
#define BIG 24
#define NBALLS 30
#define NBIG 3

static unsigned char rows[BIG * BIG];
static bob_image_t images[8], bigimg[1];
static bob_t balls_b[NBALLS], big_b[NBIG];
static unsigned char balls_o[NBALLS], big_o[NBIG];
static bob_set_t balls, big;
static signed char vx[NBALLS + NBIG], vy[NBALLS + NBIG];

static const bob_frame_t red_f[4] = { { 0, 4 }, { 1, 4 }, { 2, 4 }, { 3, 4 } };
static const bob_frame_t green_f[4] = { { 4, 4 }, { 5, 4 }, { 6, 4 }, { 7, 4 } };
static const bob_anim_t red = { red_f, 4, BOB_ANIM_LOOP };
static const bob_anim_t green = { green_f, 4, BOB_ANIM_LOOP };

/* the highlight's place for each turn (half pixels from the centre) */
static const signed char hx[4] = { -5, 5, 5, -5 }, hy[4] = { -5, -5, 5, 5 };

/* a ball's pixels, row by row (bob_chars_from_rows' input) */
static void make_ball(unsigned char size, unsigned char turn, unsigned char c1, unsigned char c2) {
    signed int x, y, dx, dy, ex, ey, r2 = size * size, in2 = (size * size * 2) / 5;
    unsigned int d, e;
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            dx = 2 * x - (size - 1);
            dy = 2 * y - (size - 1);
            ex = dx - hx[turn] * size / BALL;
            ey = dy - hy[turn] * size / BALL;
            d = (unsigned int)(dx * dx + dy * dy);
            e = (unsigned int)(ex * ex + ey * ey);
            rows[y * size + x] = d >= (unsigned)r2 ? 0 : e < 20 ? TGI_COLOR_WHITE : d < (unsigned)in2 ? c2 : c1;
        }
}

static unsigned long make_images(unsigned long mem) {
    unsigned char i;
    for (i = 0; i < 8; i++) {
        make_ball(BALL, i & 3, i < 4 ? TGI_COLOR_RED : TGI_COLOR_GREEN,
                  i < 4 ? TGI_COLOR_LIGHTRED : TGI_COLOR_LIGHTGREEN);
        mem = bob_chars_from_rows(&images[i], rows, BALL, BALL, 8, mem);
        images[i].hot_x = BALL / 2;     /* (x, y) is the ball's centre */
        images[i].hot_y = BALL / 2;
    }
    make_ball(BIG, 0, TGI_COLOR_BLUE, TGI_COLOR_LIGHTBLUE);
    mem = bob_chars_from_rows(&bigimg[0], rows, BIG, BIG, 8, mem);
    bigimg[0].hot_x = BIG / 2;
    bigimg[0].hot_y = BIG / 2;
    return mem;
}

static void picture(void) {
    signed int y, x;
    for (y = 0; y < 200; y += 8) {
        tgi_setcolor((unsigned char)(y < 100 ? (y & 8 ? TGI_COLOR_GRAY1 : TGI_COLOR_GRAY2)
                                               : (y & 8 ? TGI_COLOR_BROWN : TGI_COLOR_ORANGE)));
        tgi_bar(0, y, 319, y + 7);
    }
    tgi_setcolor(TGI_COLOR_YELLOW);
    for (x = 0; x < 320; x += 40) tgi_line(x, 100, 160, 199);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(8, 4, "bobs on the raster rewrite buffer");
}

#ifdef BOB_CHECK
static unsigned long sum(void) {
    signed int x, y;
    unsigned long s = 0;
    for (y = 0; y < 200; y += 3)
        for (x = 0; x < 320; x++) s += (unsigned long)tgi_getpixel(x, y) * (unsigned)(x * 7 + y * 3 + 1);
    return s;
}

/* every RRB cell of every row an unused token (a GOTOX to 320) */
static unsigned char clean(void) {
    tgi_screen_t t;
    unsigned char r, c;
    unsigned char __far *p;
    tgi_ioctl(TGI_IOCTL_SCREEN, &t);
    for (r = 0; r < 25; r++)
        for (c = 0; c < t.cells; c++) {
            p = (unsigned char __far *)(t.screen + (unsigned long)r * t.linestep + (t.first_free_cell + c) * 2);
            if (p[0] != (320 & 255) || p[1] != (320 >> 8)) return 0;
        }
    return t.cells != 0;
}
#endif

static void bounce(bob_t *b, unsigned char i, signed int r) {
    bob_move(b, vx[i], vy[i]);
    if (b->x < r || b->x > 319 - r) vx[i] = (signed char)-vx[i], bob_move(b, 2 * vx[i], 0);
    if (b->y < 16 || b->y > 199 - r) vy[i] = (signed char)-vy[i], bob_move(b, 0, 2 * vy[i]);
}

int main(void) {
    unsigned char i;
    unsigned int frames = 0;
    unsigned long mem;
    bob_t *b;
#ifdef BOB_CHECK
    unsigned long before;
#endif
    mem = far_to_linear(far_malloc(5120, BANK5));
    if (!mem) mem = far_to_linear(far_malloc(5120, BANK4));
    if (!mem) {
        puts("no memory for the images");
        return 1;
    }
    make_images(mem);
    if (tgi_install(tgi_static_stddrv) != TGI_ERR_OK) {
        puts("no memory for the screen");
        return 1;
    }
    tgi_init();
    picture();
#ifdef BOB_CHECK
    before = sum();
#endif
    /* the cells for both sets: 30 balls of 2 columns (3 cells each in a row
     * they cover) and 3 big ones of 3 (4 each); one set alone would get
     * what it needs from bob_init */
    i = NBALLS * 3 + NBIG * 4;
    if (tgi_ioctl(TGI_IOCTL_RRB, &i) != TGI_ERR_OK ||
        bob_init(&balls, &bob_rrb, balls_b, balls_o, NBALLS, images, 8, BOB_ERASE_NONE) != BOB_OK ||
        bob_init(&big, &bob_rrb, big_b, big_o, NBIG, bigimg, 1, BOB_ERASE_NONE) != BOB_OK) {
        tgi_done();
        tgi_uninstall();
        puts("no rrb cells");
        return 1;
    }
    for (i = 0; i < NBALLS; i++) {
        b = bob_add(&balls, 0, 12 + (i * 37) % 296, 24 + (i * 53) % 160, 0);
        bob_anim(b, (i & 1) ? &green : &red);
        b->frame = i & 3;
        vx[i] = (signed char)((i & 1) ? 1 + (i % 3) : -1 - (i % 3));
        vy[i] = (signed char)((i & 2) ? 1 + (i % 2) : -2 + (i % 2));
    }
    for (i = 0; i < NBIG; i++) {
        bob_add(&big, 0, 60 + i * 100, 60 + i * 40, 0);
        vx[NBALLS + i] = (i & 1) ? (signed char)1 : (signed char)-1;
        vy[NBALLS + i] = i == 1 ? (signed char)-1 : (signed char)1;
    }

    for (;;) {
        waitvsync();
        for (i = 0; i < NBALLS; i++) {
            b = &balls_b[i];
            bounce(b, i, BALL / 2);
            bob_depth(&balls, b, (unsigned char)b->y);     /* lower is nearer */
        }
        for (i = 0; i < NBIG; i++) bounce(&big_b[i], NBALLS + i, BIG / 2);
        bob_animate(&balls);
        bob_draw(&balls);
        bob_draw(&big);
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
    bob_done(&big);
    bob_done(&balls);
#ifdef BOB_CHECK
    i = sum() == before && clean();
#endif
    tgi_done();
    tgi_uninstall();
#ifdef BOB_CHECK
    if (i)
        printf("bob rrb check ok, %u frames\n", frames);
    else
        printf("bob rrb check failed\n");
#endif
    return 0;
}
