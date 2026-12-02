/* test_bob_rrb_xemu.c — <bob.h>'s bob_rrb and <tgi.h>'s TGI_IOCTL_RRB /
 * TGI_IOCTL_SCREEN (#756): the cells each row gets, the GOTOX tokens and
 * characters a bob is written as (Y offset, rows, columns, clipping), depth,
 * sets side by side, bob_chars_from_rows
 *
 * Results at $C0C0 (01 = pass):
 *   [0] TGI_IOCTL_RRB: the rows' layout ($D058, $D05E, the tokens, the
 *       closing GOTOX and character), TGI_IOCTL_SCREEN, drawing unchanged,
 *       out of range refused, 0 back to none
 *   [1] a bob's cells in the rows it covers (offsets, the blank above),
 *       moved (the row it left back to tokens), hidden
 *   [2] depth in a row; two sets (the later after); a set's run full
 *   [3] clipping: the row mask, columns left out, the right one trimmed;
 *       x < 0 (1024 + x); rows off the screen
 *   [4] bob_chars_from_rows: 8 and 4 bpp
 *   [5] 640x200: GOTOX to 640, nibble-colour cells; formats refused
 *   [6] bob_done gives the cells back; no driver: BOB_ERR_DRIVER
 *   [7] $AA sentinel
 */
#pragma cc45 signed_default

#include <bob.h>
#include <tgi.h>
#include <far_ptr.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

static unsigned char rows[240];
static bob_image_t images[3];
static bob_t bobs[10];
static unsigned char order[10];
static bob_set_t set, set2;
static tgi_screen_t scr;
static unsigned long mem;           /* 2 KB in bank 4/5 for the images */

static unsigned long take(void) {
    far_ptr_t p = far_malloc(2048, BANK5);
    unsigned long a = far_to_linear(p);
    if (!a) a = far_to_linear(far_malloc(2048, BANK4));
    return a;
}

/* the screen's and the colour RAM's word at row r, cell c (the draw page) */
static unsigned int sw(unsigned char r, unsigned char c) {
    unsigned char __far *p = (unsigned char __far *)(scr.screen + (unsigned long)r * scr.linestep + c * 2);
    return p[0] | (unsigned int)p[1] << 8;
}
static unsigned int cw(unsigned char r, unsigned char c) {
    unsigned char __far *p = (unsigned char __far *)(scr.colour + (unsigned long)r * scr.linestep + c * 2);
    return p[0] | (unsigned int)p[1] << 8;
}

/* is cell c of row r an unused token (to x end)? */
static int tok(unsigned char r, unsigned char c, unsigned int end) {
    return sw(r, c) == end && cw(r, c) == 0x0010;
}

/* 12 x 10, colours 1..: two columns, two characters each */
static void make_rows(unsigned int w, unsigned int h) {
    unsigned int i;
    for (i = 0; i < w * h; i++) rows[i] = (unsigned char)(1 + i % 13);
}

static int t_ioctl(void) {
    int ok;
    unsigned char n;
    unsigned long page = 0;
    ok = tgi_ioctl(TGI_IOCTL_SCREEN, &scr) == TGI_ERR_OK;
    ok = ok && scr.linestep == 80 && scr.cells == 0 && scr.first_free_cell == 40 && scr.colour == 0xFF83000ul;
    tgi_ioctl(TGI_IOCTL_DRAWPAGE_ADDR, &page);
    ok = ok && sw(0, 0) == (unsigned int)(page >> 6) && sw(1, 0) == (unsigned int)(page >> 6) + 1;
    n = 10;
    ok = ok && tgi_ioctl(TGI_IOCTL_RRB, &n) == TGI_ERR_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.linestep == 104 && scr.cells == 10 && REG(0xD058) == 104 && REG(0xD059) == 0 && REG(0xD05E) == 52;
    ok = ok && sw(0, 0) == (unsigned int)(page >> 6) && sw(1, 0) == (unsigned int)(page >> 6) + 1;
    ok = ok && sw(24, 39) == (unsigned int)(page >> 6) + 39 * 25 + 24;
    ok = ok && tok(0, 40, 320) && tok(0, 49, 320) && tok(24, 45, 320) && tok(0, 50, 320) && tok(24, 50, 320);
    ok = ok && sw(0, 51) == 32 && cw(0, 51) == 0xFF00 && cw(0, 0) == 0xFF00 && cw(24, 39) == 0xFF00;
    tgi_setcolor(5);
    tgi_bar(10, 10, 20, 20);
    ok = ok && tgi_getpixel(15, 15) == 5 && tgi_getpixel(21, 15) == 0;
    n = 121;
    ok = ok && tgi_ioctl(TGI_IOCTL_RRB, &n) == TGI_ERR_INV_ARG && tgi_geterror() == TGI_ERR_INV_ARG;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.cells == 10;
    n = 120;                        /* the most: every row's cells whole */
    ok = ok && tgi_ioctl(TGI_IOCTL_RRB, &n) == TGI_ERR_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.linestep == 324 && REG(0xD058) == (324 & 255) && REG(0xD059) == 1 && REG(0xD05E) == 162;
    ok = ok && tok(24, 40, 320) && tok(24, 159, 320) && tok(24, 160, 320) && sw(24, 161) == 32 && cw(24, 161) == 0xFF00;
    ok = ok && sw(24, 39) == (unsigned int)(page >> 6) + 39 * 25 + 24;
    n = 0;
    ok = ok && tgi_ioctl(TGI_IOCTL_RRB, &n) == TGI_ERR_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.linestep == 80 && scr.cells == 0 && REG(0xD058) == 80 && REG(0xD05E) == 40;
    return ok && tgi_getpixel(15, 15) == 5;
}

static int t_bob(void) {
    int ok;
    unsigned int g0;
    bob_t *a;
    make_rows(12, 10);
    bob_chars_from_rows(&images[0], rows, 12, 10, 8, mem);
    bob_chars_from_rows(&images[1], rows, 8, 8, 8, mem + 512);
    g0 = (unsigned int)(images[0].img.data >> 6);
    ok = bob_init(&set, &bob_rrb, bobs, order, 4, images, 2, BOB_ERASE_NONE) == BOB_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.cells == 12 && set.cell == 0 && set.ncell == 12 && scr.linestep == 2 * 54;
    a = bob_add(&set, 0, 100, 21, 0);
    bob_draw(&set);
    /* rows 2-4; q = 16 - 21 = -5: the blank above, offset 3 */
    ok = ok && tok(1, 40, 320) && tok(5, 40, 320);
    ok = ok && sw(2, 40) == (100 | 3u << 13) && cw(2, 40) == 0x0090;
    ok = ok && sw(2, 41) == g0 && sw(2, 42) == g0 + 4 && cw(2, 41) == 0xFF00 && tok(2, 43, 320);
    ok = ok && sw(3, 40) == (100 | 3u << 13) && sw(3, 41) == g0 + 1 && sw(3, 42) == g0 + 5;
    ok = ok && sw(4, 41) == g0 + 2 && sw(4, 42) == g0 + 6 && tok(4, 43, 320);
    bob_pos(a, 100, 16);            /* rows 2-3, no offset; row 4 back to tokens */
    bob_draw(&set);
    ok = ok && sw(2, 40) == 100 && sw(2, 41) == g0 + 1 && sw(3, 42) == g0 + 6;
    ok = ok && tok(4, 40, 320) && tok(4, 41, 320) && tok(4, 42, 320);
    bob_hide(a);
    bob_draw(&set);
    ok = ok && tok(2, 40, 320) && tok(3, 41, 320);
    bob_show(a);
    return ok;
}

static int t_depth(void) {
    int ok;
    unsigned char i, n;
    unsigned int g0 = (unsigned int)(images[0].img.data >> 6), g1 = (unsigned int)(images[1].img.data >> 6);
    bob_t *a = &bobs[0];
    bob_add(&set, 1, 50, 16, 1);
    bob_draw(&set);                 /* a (depth 0) then b in row 2 */
    ok = sw(2, 40) == 100 && sw(2, 43) == 50 && sw(2, 44) == g1 + 1 && tok(2, 45, 320);
    bob_depth(&set, a, 5);
    bob_draw(&set);
    ok = ok && sw(2, 40) == 50 && sw(2, 42) == 100 && sw(2, 43) == g0 + 1;
    bob_done(&set);
    ok = ok && tok(2, 40, 320) && tok(2, 42, 320) && tok(3, 43, 320);
    n = 40;                         /* the program's own 40 cells: two sets */
    ok = ok && tgi_ioctl(TGI_IOCTL_RRB, &n) == TGI_ERR_OK;
    ok = ok && bob_init(&set, &bob_rrb, bobs, order, 4, images, 2, BOB_ERASE_NONE) == BOB_OK;
    ok = ok && set.cell == 0 && set.ncell == 12;
    ok = ok && bob_init(&set2, &bob_rrb, bobs, order, 10, images, 2, BOB_ERASE_NONE) == BOB_OK;
    ok = ok && set2.cell == 12 && set2.ncell == 28;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    bob_add(&set2, 0, 200, 16, 0);  /* (the two sets share the array: set2 draws its own) */
    bob_draw(&set2);
    ok = ok && sw(2, 52) == 200 && tok(2, 40, 320);
    for (i = 1; i < 10; i++) bob_add(&set2, 0, 10 * i, 16, i);
    bob_draw(&set2);                /* 10 bobs, 3 cells each: 9 fit in 28 */
    ok = ok && sw(2, 52) == 200 && sw(2, 52 + 8 * 3) == 80 && tok(2, 52 + 27, 320);
    bob_done(&set2);
    bob_done(&set);
    return ok && tok(2, 52, 320) && tok(2, 76, 320);
}

static int t_clip(void) {
    int ok;
    unsigned int g0 = (unsigned int)(images[0].img.data >> 6);
    bob_t *a;
    ok = bob_init(&set, &bob_rrb, bobs, order, 4, images, 2, BOB_ERASE_NONE) == BOB_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    a = bob_add(&set, 0, 100, 16, 0);
    bob_clip(&set, 0, 20, 319, 27); /* rows 20-23 of text row 2, 24-27 of row 3 */
    bob_draw(&set);
    ok = cw(2, 40) == 0xF098 && cw(3, 40) == 0x0F98 && tok(1, 40, 320) && tok(4, 40, 320);
    bob_clip(&set, 110, 0, 112, 199); /* the second column only, trimmed to 3 pixels */
    bob_draw(&set);
    ok = ok && sw(2, 40) == 108 && cw(2, 40) == 0x0090 && sw(2, 41) == ((g0 + 1 + 4) | 3u << 13) && tok(2, 42, 320);
    bob_clip(&set, 0, 0, 319, 199);
    bob_pos(a, -4, 16);             /* from the left edge: 1024 - 4 */
    bob_draw(&set);
    ok = ok && sw(2, 40) == 1020 && sw(2, 41) == g0 + 1;
    bob_pos(a, 50, 195);            /* row 24 only */
    bob_draw(&set);
    ok = ok && sw(24, 40) == (50 | 5u << 13) && sw(24, 41) == g0 && tok(23, 40, 320) && tok(2, 40, 320);
    bob_pos(a, 50, -12);            /* row 0: 12 rows down the column, offset 4 */
    bob_draw(&set);
    ok = ok && sw(0, 40) == (50 | 4u << 13) && sw(0, 41) == g0 + 2 && tok(24, 40, 320);
    bob_pos(a, 400, 50);            /* off the screen: nothing */
    bob_draw(&set);
    ok = ok && tok(0, 40, 320) && tok(6, 40, 320) && tok(7, 40, 320);
    bob_done(&set);
    return ok;
}

static int t_chars(void) {
    int ok;
    unsigned char __far *d;
    unsigned long end;
    unsigned char y, b;
    make_rows(12, 10);
    end = bob_chars_from_rows(&images[2], rows, 12, 10, 8, mem + 1000);
    ok = images[2].img.data == ((mem + 1000 + 63) & ~63ul) && end == images[2].img.data + 512;
    ok = ok && images[2].fmt == BOB_FMT_CHARS && images[2].img.bpp == 8 && images[2].img.h == 10;
    d = (unsigned char __far *)images[2].img.data;
    for (b = 0; b < 64; b++) ok = ok && d[b] == 0 && d[256 + b] == 0 && d[192 + b] == 0;
    for (y = 0; y < 16; y++)
        for (b = 0; b < 8; b++) {
            ok = ok && d[64 + y * 8 + b] == (y < 10 ? rows[y * 12 + b] : 0);
            ok = ok && d[320 + y * 8 + b] == (y < 10 && b < 4 ? rows[y * 12 + 8 + b] : 0);
        }
    make_rows(20, 9);               /* 4 bpp: 16 pixels a column, 2 characters */
    end = bob_chars_from_rows(&images[2], rows, 20, 9, 4, mem + 1000);
    ok = ok && end == images[2].img.data + 2 * 4 * 64 && images[2].img.bpp == 4;
    d = (unsigned char __far *)images[2].img.data;
    ok = ok && d[64] == (rows[0] | rows[1] << 4) && d[64 + 7] == (rows[14] | rows[15] << 4);
    ok = ok && d[64 + 8 * 8] == (rows[8 * 20] | rows[8 * 20 + 1] << 4) && d[64 + 9 * 8] == 0;
    ok = ok && d[256 + 64] == (rows[16] | rows[17] << 4) && d[256 + 64 + 2] == 0;
    return ok;
}

static int t_ncm(void) {
    int ok;
    unsigned int g;
    ok = tgi_install(tgi_static_ncm640) == TGI_ERR_OK;
    tgi_init();
    make_rows(20, 9);
    bob_chars_from_rows(&images[0], rows, 20, 9, 8, mem);
    ok = ok && bob_init(&set, &bob_rrb, bobs, order, 4, images, 1, BOB_ERASE_NONE) == BOB_ERR_FORMAT;
    bob_chars_from_rows(&images[0], rows, 20, 9, 4, mem);
    g = (unsigned int)(images[0].img.data >> 6);
    ok = ok && bob_init(&set, &bob_rrb, bobs, order, 4, images, 1, BOB_ERASE_NONE) == BOB_OK;
    tgi_ioctl(TGI_IOCTL_SCREEN, &scr);
    ok = ok && scr.cells == 12 && scr.linestep == 108 && sw(0, 52) == 640 && sw(0, 53) == 32 && cw(0, 0) == 0x0F08;
    bob_add(&set, 0, 600, 8, 0);    /* two columns of 16 */
    bob_draw(&set);
    ok = ok && sw(1, 40) == 600 && sw(1, 41) == g + 1 && sw(1, 42) == g + 5 && cw(1, 41) == 0x0F08;
    ok = ok && tok(1, 43, 640) && tok(0, 40, 640) && tok(3, 40, 640);
    bob_clip(&set, 0, 0, 620, 199); /* the second column: 616-631, 11 trimmed: 3 bits + 8 */
    bob_draw(&set);
    ok = ok && sw(1, 42) == ((g + 5) | 3u << 13) && cw(1, 42) == 0x0F0C;
    bob_done(&set);
    tgi_done();
    tgi_uninstall();
    return ok;
}

static int t_done(void) {
    int ok;
    ok = bob_init(&set, &bob_rrb, bobs, order, 4, images, 1, BOB_ERASE_NONE) == BOB_ERR_DRIVER;
    ok = ok && tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();
    make_rows(12, 10);
    bob_chars_from_rows(&images[0], rows, 12, 10, 8, mem);
    ok = ok && bob_init(&set, &bob_rrb, bobs, order, 2, images, 1, BOB_ERASE_NONE) == BOB_OK && set.cell == 0;
    ok = ok && bob_init(&set2, &bob_rrb, bobs, order, 2, images, 1, BOB_ERASE_NONE) == BOB_ERR_FULL;
    bob_done(&set);
    ok = ok && bob_init(&set2, &bob_rrb, bobs, order, 2, images, 1, BOB_ERASE_NONE) == BOB_OK && set2.cell == 0;
    bob_done(&set2);
    tgi_done();
    tgi_uninstall();
    return ok;
}

int main(void) {
    int ok;
    mem = take();
    ok = mem != 0 && tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();
    OUT[0] = ok && t_ioctl();
    OUT[1] = t_bob();
    OUT[2] = t_depth();
    OUT[3] = t_clip();
    OUT[4] = t_chars();
    tgi_done();
    tgi_uninstall();
    OUT[5] = t_ncm();
    OUT[6] = t_done();
    OUT[7] = 0xAA;
    return 0;
}
