/* test_bob_xemu.c — <bob.h>'s software sprites (#756): bob_blit (save-under,
 * restore, none), depth, hot spots, clipping, animation, collisions,
 * bob_image_from_rows, bob_hw
 *
 * Results at $C0C0 (01 = pass):
 *   [0] bob_blit, BOB_ERASE_SAVE on 320x200: overlapping bobs in depth
 *       order, transparency, the hot spot; erased, the picture as it was
 *       (twice, moved between)
 *   [1] bob_depth, bob_remove while drawn (erased, then free), a hidden
 *       bob, bob_draw with bobs still drawn
 *   [2] bob_animate: a loop, ping-pong, once (BOB_ANIM_DONE), ticks
 *   [3] BOB_ERASE_RESTORE from a copy of the page in attic RAM;
 *       bob_clip
 *   [4] bob_overlap, bob_hit (groups), bob_at (the front-most), hit boxes
 *   [5] 640x200: 4 bpp bobs from bob_image_from_rows, save-under
 *   [6] bob_hw: the sprites in depth order, positions, hidden ones; the
 *       formats refused; 8 at most
 *   [7] $AA sentinel
 */
#pragma cc45 signed_default

#include <bob.h>
#include <tgi.h>
#include <far_ptr.h>
#include <dma.h>
#include <sprites.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))
#define ADDR(p) ((unsigned long)(unsigned int)(p))

/* three 8 x 6 images: colours 10, 11, 12 with a transparent (0) corner */
static unsigned char pix[3][48];
static unsigned char rows[48];
static bob_image_t images[4];
static bob_t bobs[6];
static unsigned char order[6];
static unsigned char saves[6][64];
static bob_set_t set;

static void make_images(void) {
    unsigned char i, x, y;
    for (i = 0; i < 3; i++) {
        for (x = 0; x < 8; x++)
            for (y = 0; y < 6; y++) pix[i][x * 6 + y] = (x == 0 && y == 0) ? 0 : (unsigned char)(10 + i);
        images[i].img.w = 8;
        images[i].img.h = 6;
        images[i].img.bpp = 8;
        images[i].img.transparent = 0;
        images[i].img.data = ADDR(pix[i]);
        images[i].fmt = BOB_FMT_FCM;
    }
    images[2].hot_x = 3;            /* image 2's hot spot */
    images[2].hot_y = 2;
}

static void backdrop(void) {
    signed int x;
    for (x = 0; x < 320; x += 4) {
        tgi_setcolor((unsigned char)(1 + ((x >> 2) & 7)));
        tgi_bar(x, 0, x + 3, 199);
    }
}

/* a sum of the pixels of (x1, y1)-(x2, y2), each weighted by where it is */
static unsigned long sum(signed int x1, signed int y1, signed int x2, signed int y2) {
    signed int x, y;
    unsigned long s = 0;
    for (y = y1; y <= y2; y++)
        for (x = x1; x <= x2; x++) s += (unsigned long)tgi_getpixel(x, y) * (unsigned)(x * 5 + y * 3 + 1);
    return s;
}

static void saves_for(void) {
    unsigned char i;
    for (i = 0; i < 6; i++) bobs[i].save = ADDR(saves[i]);
}

static int t_save(void) {
    int ok;
    unsigned long s0;
    bob_t *a, *b;
    backdrop();
    s0 = sum(30, 30, 140, 90);
    ok = bob_init(&set, &bob_blit, bobs, order, 6, images, 3, BOB_ERASE_SAVE) == BOB_OK;
    ok = ok && bob_save_size(&set) == 48;
    a = bob_add(&set, 0, 50, 50, 1);
    b = bob_add(&set, 1, 54, 52, 2);
    ok = ok && a && b;
    saves_for();
    bob_draw(&set);
    ok = ok && tgi_getpixel(55, 53) == 11 && tgi_getpixel(51, 51) == 10 && tgi_getpixel(57, 55) == 11;
    ok = ok && tgi_getpixel(50, 50) != 10 && tgi_getpixel(54, 52) != 11;   /* the transparent corners */
    ok = ok && tgi_getpixel(53, 53) == 10 && tgi_getpixel(61, 52) == 11 && tgi_getpixel(62, 52) != 11;
    bob_erase(&set);
    ok = ok && sum(30, 30, 140, 90) == s0;
    bob_move(a, 30, 10);
    b->image = 2;                   /* the hot spot: its top left (51, 50) */
    bob_draw(&set);
    ok = ok && tgi_getpixel(52, 50) == 12 && tgi_getpixel(51, 50) != 12 && tgi_getpixel(58, 55) == 12;
    ok = ok && tgi_getpixel(81, 61) == 10;
    bob_erase(&set);
    return ok && sum(30, 30, 140, 90) == s0;
}

static int t_depth(void) {
    int ok;
    unsigned long s0 = sum(30, 30, 140, 90);
    bob_t *a = &bobs[0], *b = &bobs[1], *c;
    b->image = 1;
    bob_pos(a, 50, 50);
    bob_pos(b, 54, 52);
    bob_depth(&set, a, 5);          /* a in front now */
    bob_draw(&set);
    ok = tgi_getpixel(55, 53) == 10;
    bob_remove(&set, a);            /* still drawn: the next erase */
    ok = ok && set.count == 1;
    c = bob_add(&set, 0, 100, 40, 0);
    ok = ok && c == &bobs[2];       /* a is not free until erased */
    bob_hide(c);
    c->save = ADDR(saves[5]);
    bob_draw(&set);                 /* drawn bobs erased first: a free now */
    ok = ok && tgi_getpixel(55, 53) == 11 && tgi_getpixel(51, 51) != 10 && a->flags == 0;
    bob_erase(&set);
    ok = ok && sum(30, 30, 140, 90) == s0 && tgi_getpixel(101, 41) != 10;
    c = bob_add(&set, 0, 60, 60, 0);
    ok = ok && c == a;
    bob_remove(&set, c);
    bob_remove(&set, &bobs[1]);
    bob_remove(&set, &bobs[2]);
    return ok && set.count == 0;
}

static const bob_frame_t frames[3] = { { 0, 2 }, { 1, 1 }, { 2, 0 } };
static const bob_anim_t loop = { frames, 3, BOB_ANIM_LOOP };
static const bob_anim_t pingpong = { frames, 3, BOB_ANIM_PINGPONG };
static const bob_anim_t once = { frames, 3, 0 };

static int seq(bob_t *b, const char *want) {
    unsigned char i;
    for (i = 0; want[i]; i++) {
        if (b->image != (unsigned char)(want[i] - '0')) return 0;
        bob_animate(&set);
    }
    return 1;
}

static int t_anim(void) {
    int ok;
    bob_t *a = bob_add(&set, 0, 10, 10, 0), *b = bob_add(&set, 0, 10, 10, 0), *c = bob_add(&set, 0, 10, 10, 0);
    bob_anim(a, &loop);
    bob_anim(b, &pingpong);
    bob_anim(c, &once);
    /* each step: a, b, c together */
    ok = a->image == 0 && b->image == 0 && c->image == 0;
    bob_animate(&set);              /* tick 1 of frame 0 (2 ticks) */
    ok = ok && a->image == 0;
    bob_animate(&set);              /* frame 1 */
    ok = ok && a->image == 1 && b->image == 1 && c->image == 1;
    bob_animate(&set);              /* frame 2 (1 tick) */
    ok = ok && a->image == 2 && b->image == 2 && c->image == 2 && !bob_anim_done(c);
    bob_animate(&set);              /* frame 2 ticks 0 = 1: on */
    ok = ok && a->image == 0 && b->image == 1 && c->image == 2 && bob_anim_done(c);
    bob_animate(&set);
    bob_animate(&set);              /* a: 0 (2 ticks) -> 1; b: 1 -> 0 */
    ok = ok && a->image == 1 && b->image == 0 && c->image == 2;
    bob_animate(&set);              /* b: 0 two ticks, at the first: turns -> 1 */
    ok = ok && b->image == 1;
    bob_anim(c, &once);
    ok = ok && c->image == 0 && !bob_anim_done(c);
    bob_setimage(c, 1);
    bob_animate(&set);
    ok = ok && c->image == 1;
    bob_remove(&set, a);
    bob_remove(&set, b);
    bob_remove(&set, c);
    return ok;
}

static int t_restore(void) {
    int ok;
    unsigned long page = 0, s0;
    unsigned long bg = 0x8000000UL;     /* the clean copy in attic RAM */
    bob_t *a, *b;
    tgi_ioctl(TGI_IOCTL_DRAWPAGE_ADDR, &page);
    ok = page != 0;
    if (!ok) return 0;
    dma_copy_far(bg, page, 64000u);
    s0 = sum(0, 0, 60, 40);
    ok = ok && bob_init(&set, &bob_blit, bobs, order, 6, images, 3, BOB_ERASE_RESTORE) == BOB_OK;
    set.background = bg;
    a = bob_add(&set, 0, -3, -2, 0);    /* clipped at the screen's edge */
    b = bob_add(&set, 1, 20, 20, 1);
    ok = ok && a && b;
    bob_draw(&set);
    ok = ok && tgi_getpixel(0, 0) == 10 && tgi_getpixel(21, 21) == 11;
    bob_erase(&set);
    ok = ok && sum(0, 0, 60, 40) == s0;
    bob_clip(&set, 22, 22, 100, 100);   /* b's top left two rows / columns not drawn */
    bob_draw(&set);
    ok = ok && tgi_getpixel(21, 21) != 11 && tgi_getpixel(22, 22) == 11 && tgi_getpixel(1, 1) != 10;
    bob_erase(&set);
    ok = ok && sum(0, 0, 60, 40) == s0;
    bob_done(&set);
    return ok;
}

static int t_hit(void) {
    int ok;
    bob_t *a, *b, *c;
    bob_init(&set, &bob_blit, bobs, order, 6, images, 4, BOB_ERASE_NONE);
    images[3] = images[0];
    images[3].box_x = 2;            /* a hit box 2..5 x 1..3 */
    images[3].box_y = 1;
    images[3].box_w = 4;
    images[3].box_h = 3;
    a = bob_add(&set, 0, 100, 100, 1);
    b = bob_add(&set, 1, 107, 105, 2); /* touches a's bottom right pixel */
    c = bob_add(&set, 3, 112, 100, 3); /* its box 114..117, 101..103 */
    ok = bob_overlap(&set, a, b) && !bob_overlap(&set, a, c) && !bob_overlap(&set, b, c);
    b->groups = 2;
    ok = ok && bob_hit(&set, a, 2) == b && bob_hit(&set, a, 1) == 0 && bob_hit(&set, b, 1) == a;
    ok = ok && bob_at(&set, 107, 105) == b && bob_at(&set, 106, 104) == a && bob_at(&set, 113, 101) == 0;
    ok = ok && bob_at(&set, 114, 101) == c && bob_at(&set, 118, 101) == 0;
    bob_move(c, -8, 4);             /* box 106..109, 105..107: over b */
    ok = ok && bob_overlap(&set, b, c) && bob_at(&set, 107, 105) == c;
    bob_hide(c);
    ok = ok && bob_at(&set, 107, 105) == b && bob_hit(&set, b, 0xFF) == a;
    bob_done(&set);
    return ok;
}

static int t_ncm(void) {
    int ok;
    unsigned char i;
    unsigned long s0, end;
    static unsigned char nimg[2][32];
    bob_t *a, *b;
    ok = tgi_install(tgi_static_ncm640) == TGI_ERR_OK;
    tgi_init();
    backdrop();
    s0 = sum(90, 40, 140, 70);
    for (i = 0; i < 42; i++) rows[i] = (unsigned char)(3 + (i % 7 + i / 7) % 5);   /* 7 x 6 */
    end = bob_image_from_rows(&images[0], rows, 7, 6, 4, 0, ADDR(nimg[0]));
    ok = ok && end == ADDR(nimg[0]) + 24 && images[0].fmt == BOB_FMT_NCM && images[0].img.w == 7;
    ok = ok && (nimg[0][0] & 15) == 3 && (nimg[0][0] >> 4) == 4 && (nimg[0][6] & 15) == 5;
    bob_image_from_rows(&images[1], rows, 7, 6, 4, 0, ADDR(nimg[1]));
    ok = ok && bob_init(&set, &bob_blit, bobs, order, 6, images, 2, BOB_ERASE_SAVE) == BOB_OK;
    ok = ok && bob_save_size(&set) == 24;
    a = bob_add(&set, 0, 100, 50, 0);
    b = bob_add(&set, 1, 103, 52, 1);   /* odd x: a pixel at a time */
    saves_for();
    bob_draw(&set);
    ok = ok && tgi_getpixel(100, 50) == 3 && tgi_getpixel(101, 50) == 4 && tgi_getpixel(103, 52) == 3;
    bob_erase(&set);
    ok = ok && sum(90, 40, 140, 70) == s0;
    bob_done(&set);
    tgi_done();
    tgi_uninstall();
    return ok;
}

/* sprite data: 64-byte aligned in bank 0 */
static unsigned char sprdata[256];

static int t_hw(void) {
    int ok;
    unsigned char i;
    unsigned long sd = (ADDR(sprdata) + 63) & ~63UL;
    bob_t *a, *b, *c;
    images[0].fmt = BOB_FMT_FCM;
    ok = bob_init(&set, &bob_hw, bobs, order, 6, images, 1, BOB_ERASE_NONE) == BOB_ERR_FORMAT;
    for (i = 0; i < 3; i++) {
        images[i].img.w = 24;
        images[i].img.h = 21;
        images[i].img.bpp = 1;
        images[i].img.data = sd + i * 64;
        images[i].fmt = BOB_FMT_HW;
        images[i].hot_x = images[i].hot_y = 0;
        images[i].color = (unsigned char)(i + 1);
    }
    images[2].hot_x = 12;
    images[2].hot_y = 10;
    ok = ok && bob_init(&set, &bob_blit, bobs, order, 6, images, 3, BOB_ERASE_NONE) == BOB_ERR_DRIVER;  /* no TGI driver */
    ok = ok && bob_init(&set, &bob_hw, bobs, order, 6, images, 3, BOB_ERASE_NONE) == BOB_OK;
    a = bob_add(&set, 0, 10, 20, 1);
    b = bob_add(&set, 1, 30, 40, 3);
    c = bob_add(&set, 2, 112, 110, 2);
    bob_draw(&set);
    /* b front-most: sprite 0, c sprite 1, a sprite 2 */
    ok = ok && sprite_x(0) == 30 + SPRITE_X0 && sprite_y(0) == 40 + SPRITE_Y0;
    ok = ok && sprite_x(1) == 100 + SPRITE_X0 && sprite_y(1) == 100 + SPRITE_Y0;
    ok = ok && sprite_x(2) == 10 + SPRITE_X0 && (REG(0xD015) & 0xFF) == 0x07;
    ok = ok && REG(0xD027) == 2 && REG(0xD028) == 3 && REG(0xD029) == 1;
    bob_hide(b);
    bob_draw(&set);
    ok = ok && (REG(0xD015) & 0xFF) == 0x03 && sprite_x(0) == 100 + SPRITE_X0;
    bob_show(b);
    for (i = 0; i < 3; i++) bob_add(&set, 0, i * 30, 150, 0);
    ok = ok && set.count == 6 && bob_add(&set, 0, 0, 0, 0) == 0;   /* the array full */
    bob_done(&set);
    ok = ok && (REG(0xD015) & 0xFF) == 0;
    return ok;
}

int main(void) {
    int ok;
    make_images();
    ok = tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();
    OUT[0] = ok && t_save();
    OUT[1] = t_depth();
    OUT[2] = t_anim();
    OUT[3] = t_restore();
    OUT[4] = t_hit();
    bob_done(&set);
    tgi_done();
    tgi_uninstall();
    OUT[5] = t_ncm();
    OUT[6] = t_hw();
    OUT[7] = 0xAA;
    return 0;
}
