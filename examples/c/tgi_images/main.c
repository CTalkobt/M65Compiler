/* tgi_images — <tgi.h>'s images (#756)
 *
 * An image is a rectangle of pixels in vertical stripes: pixel (x, y) of a
 * w x h image at data + x * h + y, the layout of the draw page's own pixel
 * columns, so tgi_putimage copies each column with one DMA job. This
 * example
 *
 *   - makes a ball in that layout directly (a C array, colour 0 its
 *     transparent background),
 *   - stamps it over a striped backdrop with TGI_PUT_MASK (the DMA's
 *     transparency keeps the stripes around it), at twice, 3/2 and half its
 *     size with tgi_putimage_scaled,
 *   - bounces one across the bottom: each frame what it covered goes back
 *     (tgi_putimage of a save-under tgi_getimage took), then the backdrop
 *     under the new place is saved and the ball drawn.
 *
 * A key quits. IMG_CHECK builds a test that runs 200 frames, takes the
 * ball away and checks the backdrop came back as it was and the stamped
 * ball is the image, then reports on the text screen
 * (src/test/test_examples.sh).
 */
#include <tgi.h>
#include <cbm.h>
#include <conio.h>
#include <stdio.h>

#define BALL 24                 /* the ball's size */
#define TOP 112                 /* the band it bounces in: TOP .. 199 */
#define ADDR(p) ((unsigned long)(unsigned int)(p))

static unsigned char ball[BALL * BALL];     /* the ball (stripes) */
static unsigned char under[BALL * BALL];    /* the backdrop it covers */
static tgi_image_t ballimg, underimg;

/* The ball, column by column: red, shaded towards a highlight at its top
 * left; 0 (transparent) outside it */
static void make_ball(void) {
    signed int x, y, dx, dy, hx, hy;
    unsigned int d, h;
    unsigned char c;
    for (x = 0; x < BALL; x++)
        for (y = 0; y < BALL; y++) {
            dx = 2 * x - (BALL - 1);
            dy = 2 * y - (BALL - 1);
            hx = 2 * x - 15;
            hy = 2 * y - 15;
            d = (unsigned int)(dx * dx + dy * dy);
            h = (unsigned int)(hx * hx + hy * hy);
            c = 0;
            if (d < BALL * BALL) c = h < 40 ? TGI_COLOR_WHITE : h < 150 ? TGI_COLOR_YELLOW
                                   : d < 300 ? TGI_COLOR_LIGHTRED : TGI_COLOR_RED;
            ball[x * BALL + y] = c;
        }
    ballimg.w = BALL;
    ballimg.h = BALL;
    ballimg.bpp = 8;
    ballimg.transparent = 0;
    ballimg.data = ADDR(ball);
}

static void backdrop(void) {
    signed int x;
    for (x = 0; x < 320; x += 16) {
        tgi_setcolor((x & 16) ? TGI_COLOR_BLUE : TGI_COLOR_LIGHTBLUE);
        tgi_bar(x, 0, x + 15, 199);
    }
    tgi_setcolor(TGI_COLOR_GRAY2);
    tgi_bar(0, TOP - 4, 319, TOP - 2);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(8, 4, "images: getimage, putimage");
}

#ifdef IMG_CHECK
/* A sum of the band's pixels, each weighted by where it is */
static unsigned long band_sum(void) {
    signed int x, y;
    unsigned long s = 0;
    for (y = TOP; y < 200; y++)
        for (x = 0; x < 320; x++) s += (unsigned long)tgi_getpixel(x, y) * (unsigned)(x * 7 + y * 3 + 1);
    return s;
}

/* The pixels of the ball stamped at (x0, y0) that are not the ball's */
static unsigned int stamp_errors(signed int x0, signed int y0) {
    signed int x, y;
    unsigned int n = 0;
    unsigned char c;
    for (x = 0; x < BALL; x++)
        for (y = 0; y < BALL; y++) {
            c = ball[x * BALL + y];
            if (c && tgi_getpixel(x0 + x, y0 + y) != c) n++;
        }
    return n;
}
#endif

int main(void) {
    signed int x, y, dx = 3, dy = 2, i;
    unsigned int frames = 0;
#ifdef IMG_CHECK
    unsigned long before;
    unsigned int bad;
#endif
    make_ball();
    if (tgi_install(tgi_static_stddrv) != TGI_ERR_OK) {
        puts("no memory for the screen");
        return 1;
    }
    tgi_init();
    backdrop();

    /* stamps: a row of balls, then scaled ones */
    for (i = 0; i < 5; i++) tgi_putimage(12 + i * 36, 24, &ballimg, TGI_PUT_MASK);
    tgi_putimage_scaled(12, 56, &ballimg, 0x80, 0x80, TGI_PUT_MASK);     /* twice */
    tgi_putimage_scaled(70, 60, &ballimg, 0xAB, 0xAB, TGI_PUT_MASK);     /* 3/2 */
    tgi_putimage_scaled(116, 68, &ballimg, 0x200, 0x200, TGI_PUT_MASK);  /* half */
    tgi_putimage_scaled(140, 60, &ballimg, 0x40, 0x100, TGI_PUT_MASK);   /* 4x wide */
    tgi_putimage_scaled(250, 30, &ballimg, 0x100, 0x60, TGI_PUT_MASK);   /* tall */
#ifdef IMG_CHECK
    bad = stamp_errors(12 + 2 * 36, 24);
    before = band_sum();
#endif

    /* the bouncing ball: save-under, draw; next frame restore, move */
    x = 20;
    y = TOP + 10;
    tgi_getimage(x, y, x + BALL - 1, y + BALL - 1, ADDR(under), &underimg);
    tgi_putimage(x, y, &ballimg, TGI_PUT_MASK);
    for (;;) {
        waitvsync();
        tgi_putimage(x, y, &underimg, TGI_PUT_COPY);
        x += dx;
        y += dy;
        if (x < 0 || x > 320 - BALL) dx = -dx, x += 2 * dx;
        if (y < TOP || y > 200 - BALL) dy = -dy, y += 2 * dy;
        tgi_getimage(x, y, x + BALL - 1, y + BALL - 1, ADDR(under), &underimg);
        tgi_putimage(x, y, &ballimg, TGI_PUT_MASK);
        frames++;
#ifdef IMG_CHECK
        if (frames == 200) break;
#else
        if (kbhit()) {
            cgetc();
            break;
        }
#endif
    }
    tgi_putimage(x, y, &underimg, TGI_PUT_COPY);    /* the ball away */
#ifdef IMG_CHECK
    if (band_sum() != before) bad++;
#endif
    tgi_done();
    tgi_uninstall();
#ifdef IMG_CHECK
    if (bad)
        printf("tgi images check failed: %u\n", bad);
    else
        printf("tgi images check ok, %u frames\n", frames);
#endif
    return 0;
}
