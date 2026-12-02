/* test_tgi_bitplane_xemu.c — <tgi.h>'s bitplane drivers (#656)
 *
 * The planes' bytes where BASIC 65 lays them out, computed here on their own:
 * plane p in bank 4 + (p & 1), its segment as BASIC's set_bp_register assigns
 * a screen's segments (from plane 7 down, the next of its bank's), offset
 * (line >> 3) * 320 (640) + (x & ~7) + (line & 7), bit 7 - (x & 7); 400
 * lines: the odd lines in the plane's second segment.
 *   [0] mega65-bp320.tgi: 8 planes, BASIC's screen table (mode, planes, the
 *       segments 1-4 of each bank), TGI_IOCTL_BASIC_SCREEN, 256 colours
 *   [1] a pixel's bit on every plane, tgi_getpixel, its neighbours untouched
 *   [2] tgi_clear, a bar (every plane's bytes), a line's ends
 *   [3] TGI_IOCTL_PLANES before tgi_init (2 planes: 4 colours, the segments
 *       given back), refused after it; tgi_uninstall empties the table entry
 *   [4] the far heap: segments partly allocated are not taken (the run after
 *       them is), allocations skip the reserved ones, given back at uninstall
 *   [5] mega65-bp640.tgi: 640 wide, a pixel at x 600; tgi_load_driver does
 *       not know the bitplane drivers' names (TGI_ERR_CANNOT_LOAD)
 *   [6] mega65-bp320i.tgi: 400 lines, even and odd lines' segments
 *   [7] mega65-bp640i.tgi: 2 planes, 4 colours; 3 planes do not fit
 *   [8] bars and lines along an axis (the DMA path, tgi_bpsetup.c's
 *       __tgi_bp_bar) on each driver: ragged ends, one byte, whole character
 *       rows, the full width, 400 lines' even and odd lines; every pixel
 *       around them checked
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */
#include <tgi.h>
#include <tgi/tgi-error.h>
#include <far_ptr.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
#define KG(o) (*(volatile unsigned char *)(0x1F00 + (o)))
#define SCRTAB 0x2C

static unsigned char peekf(unsigned long a) { return *(volatile unsigned char __far *)a; }

/* plane p's segment for the screen at table entry e: BASIC's order */
static unsigned char segs[8][2];
static void assign(unsigned char e) {
    unsigned char mode = KG(SCRTAB + e), planes = KG(SCRTAB + e + 1), m[2], s[2], i;
    signed char p;
    m[0] = KG(SCRTAB + e + 2);
    m[1] = KG(SCRTAB + e + 3);
    s[0] = s[1] = 0;
    for (p = 7; p >= 0; p--) {
        unsigned char z = (unsigned char)(p & 1);
        if (!(planes & (1 << p))) continue;
        for (i = 0; i < ((mode & 0x08) ? 2 : 1); i++) {
            while (!(m[z] & (1 << s[z]))) s[z]++;
            segs[p][i] = s[z];
            s[z] += (mode & 0x10) ? 2 : 1;
        }
    }
}

/* plane p's byte of pixel (x, y) and the pixel's bit */
static unsigned char wide, tall;
static unsigned long byte_at(unsigned char p, unsigned int x, unsigned int y) {
    unsigned int line = tall ? y >> 1 : y;
    unsigned char seg = segs[p][tall ? (y & 1) : 0];
    unsigned int off = (line >> 3) * (wide ? 640u : 320u) + (x & ~7u) + (line & 7);
    return ((unsigned long)(4 + (p & 1)) << 16) + ((unsigned long)seg << 13) + off;
}
static unsigned char bit_of(unsigned int x) { return (unsigned char)(0x80 >> (x & 7)); }

/* the pixel's colour from the planes */
static unsigned char colour_at(unsigned char n, unsigned int x, unsigned int y) {
    unsigned char c = 0, p;
    for (p = 0; p < n; p++)
        if (peekf(byte_at(p, x, y)) & bit_of(x)) c |= (unsigned char)(1 << p);
    return c;
}

/* the screen cleared, (x1, y1)-(x2, y2) drawn in colour c (a bar, or a line:
 * l), the pixels of the window around it checked (c inside, 0 outside) */
static unsigned char bar_ok(unsigned char n, signed int x1, signed int y1, signed int x2, signed int y2, unsigned char c, unsigned char l) {
    signed int x, y, wx1 = x1 - 9, wy1 = y1 - 3, wx2 = x2 + 9, wy2 = y2 + 3;
    unsigned char in;
    if (wx1 < 0) wx1 = 0;
    if (wy1 < 0) wy1 = 0;
    if (wx2 > (signed int)tgi_getmaxx()) wx2 = (signed int)tgi_getmaxx();
    if (wy2 > (signed int)tgi_getmaxy()) wy2 = (signed int)tgi_getmaxy();
    tgi_clear();
    tgi_setcolor(c);
    if (l) tgi_line(x2, y2, x1, y1);
    else tgi_bar(x2, y2, x1, y1);
    for (y = wy1; y <= wy2; y++)
        for (x = wx1; x <= wx2; x++) {
            in = x >= x1 && x <= x2 && y >= y1 && y <= y2;
            if (colour_at(n, (unsigned int)x, (unsigned int)y) != (in ? c : 0)) return 0;
        }
    return 1;
}

static unsigned char entry(void) {
    unsigned char s = 0xFF;
    if (tgi_ioctl(TGI_IOCTL_BASIC_SCREEN, &s) != TGI_ERR_OK) return 0xFF;
    return (unsigned char)(s << 2);
}

/* driver d shown, n planes, BASIC's segments found */
static void show(const void *d, unsigned char w, unsigned char t) {
    tgi_install(d);
    tgi_init();
    assign(entry());
    wide = w;
    tall = t;
}

int main(void) {
    unsigned char i, e, ok, n;
    for (i = 0; i < 10; i++) RESULT(i) = 0;

    /* [0] */
    tgi_install(tgi_static_bp320);
    e = entry();
    ok = tgi_geterror() == TGI_ERR_OK && e == 0 && KG(SCRTAB) == 0xC7 && KG(SCRTAB + 1) == 0xFF &&
         KG(SCRTAB + 2) == 0x1E && KG(SCRTAB + 3) == 0x1E && tgi_getcolorcount() == 0 &&
         tgi_getmaxcolor() == 255 && tgi_getmaxx() == 319 && tgi_getmaxy() == 199;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    tgi_init();
    assign(e);
    wide = 0;
    tall = 0;
    tgi_setcolor(0xA5);
    tgi_setpixel(10, 20);
    ok = colour_at(8, 10, 20) == 0xA5 && tgi_getpixel(10, 20) == 0xA5 && colour_at(8, 9, 20) == 0 &&
         colour_at(8, 11, 20) == 0 && colour_at(8, 10, 19) == 0 && colour_at(8, 10, 21) == 0 &&
         KG(0x4B) == e && KG(0x69) == e;
    tgi_setcolor(0x5A);
    tgi_setpixel(319, 199);
    ok = ok && colour_at(8, 319, 199) == 0x5A && tgi_getpixel(319, 199) == 0x5A;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    tgi_clear();
    ok = colour_at(8, 10, 20) == 0 && colour_at(8, 319, 199) == 0;
    tgi_setcolor(0x81);
    tgi_bar(16, 8, 31, 15);                /* two whole bytes of each plane */
    ok = ok && peekf(byte_at(0, 16, 8)) == 0xFF && peekf(byte_at(7, 24, 15)) == 0xFF &&
         peekf(byte_at(1, 16, 8)) == 0 && colour_at(8, 31, 15) == 0x81 && colour_at(8, 32, 15) == 0;
    tgi_setcolor(3);
    tgi_line(100, 50, 140, 70);
    ok = ok && tgi_getpixel(100, 50) == 3 && tgi_getpixel(140, 70) == 3 && colour_at(8, 120, 60) == 3;
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    tgi_done();
    tgi_uninstall();
    ok = !(KG(SCRTAB) & 0x40) && KG(0x3C) == 0 && KG(0x3D) == 0 && KG(0x4B) == 0xFF && KG(0x69) == 0xFF;
    tgi_install(tgi_static_bp320);
    n = 2;
    ok = ok && tgi_ioctl(TGI_IOCTL_PLANES, &n) == TGI_ERR_OK && tgi_getcolorcount() == 4 &&
         KG(SCRTAB) == 0xC1 && KG(SCRTAB + 1) == 0x03 && KG(SCRTAB + 2) == 0x02 && KG(SCRTAB + 3) == 0x02 &&
         KG(0x3C) == 0x02 && KG(0x3D) == 0x02;
    n = 9;
    ok = ok && tgi_ioctl(TGI_IOCTL_PLANES, &n) == TGI_ERR_INV_ARG && tgi_getcolorcount() == 4;
    tgi_init();
    assign(0);
    tgi_setcolor(2);
    tgi_setpixel(5, 5);
    n = 3;
    ok = ok && colour_at(2, 5, 5) == 2 && tgi_ioctl(TGI_IOCTL_PLANES, &n) == TGI_ERR_INV_FUNC;
    tgi_done();
    tgi_uninstall();
    RESULT(3) = ok ? 4 : 0;

    /* [4] the far heap: $0100-$30FF of bank 4 taken (segments 0 and 1 partly) */
    {
        far_ptr_t a = far_malloc(0x3000, BANK4), b, c;
        tgi_install(tgi_static_bp320);
        ok = tgi_geterror() == TGI_ERR_OK && KG(SCRTAB + 2) == 0x3C && KG(SCRTAB + 3) == 0x1E;
        b = far_malloc(0x1000, BANK4);     /* $3100-$3FFF too small, segments 2-5 kept */
        ok = ok && far_offset(b) == 0xC000;
        tgi_uninstall();
        c = far_malloc(0x2000, BANK4);     /* $3100 .. again */
        ok = ok && far_offset(c) == 0x3100 && !(KG(SCRTAB) & 0x40);
        far_free(c);
        far_free(b);
        far_free(a);
    }
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    tgi_load_driver("mega65-bp640.tgi");
    ok = tgi_geterror() == TGI_ERR_CANNOT_LOAD;
    tgi_install(tgi_static_bp640);
    e = entry();
    ok = ok && tgi_geterror() == TGI_ERR_OK && tgi_getmaxx() == 639 && tgi_getcolorcount() == 16 &&
         KG(SCRTAB + e) == 0xD3 && KG(SCRTAB + e + 2) == 0x3C && KG(SCRTAB + e + 3) == 0x3C;
    tgi_init();
    assign(e);
    wide = 1;
    tgi_setcolor(9);
    tgi_setpixel(600, 150);
    ok = ok && colour_at(4, 600, 150) == 9 && tgi_getpixel(600, 150) == 9 && colour_at(4, 601, 150) == 0;
    tgi_done();
    tgi_uninstall();
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    tgi_install(tgi_static_bp320i);
    e = entry();
    ok = tgi_geterror() == TGI_ERR_OK && tgi_getmaxy() == 399 && KG(SCRTAB + e) == 0xCB;
    tgi_init();
    assign(e);
    wide = 0;
    tall = 1;
    tgi_setcolor(6);
    tgi_setpixel(33, 201);                 /* an odd line */
    tgi_setcolor(9);
    tgi_setpixel(33, 200);                 /* the even line above it */
    ok = ok && colour_at(4, 33, 201) == 6 && colour_at(4, 33, 200) == 9 && tgi_getpixel(33, 201) == 6 &&
         segs[1][0] != segs[1][1] && byte_at(1, 33, 201) != byte_at(1, 33, 200);
    tgi_done();
    tgi_uninstall();
    RESULT(6) = ok ? 7 : 0;

    /* [7] */
    tgi_install(tgi_static_bp640i);
    e = entry();
    ok = tgi_geterror() == TGI_ERR_OK && tgi_getcolorcount() == 4 && KG(SCRTAB + e) == 0xD9;
    n = 3;
    ok = ok && tgi_ioctl(TGI_IOCTL_PLANES, &n) == TGI_ERR_NO_RES && tgi_getcolorcount() == 4;
    tgi_init();
    assign(e);
    wide = 1;
    tall = 1;
    tgi_setcolor(3);
    tgi_setpixel(639, 399);
    ok = ok && colour_at(2, 639, 399) == 3 && tgi_getpixel(639, 399) == 3;
    tgi_done();
    tgi_uninstall();
    RESULT(7) = ok ? 8 : 0;

    /* [8] */
    show(tgi_static_bp320, 0, 0);
    ok = bar_ok(8, 3, 5, 77, 30, 0xA5, 0) &&      /* ends in a byte, rows 8-23 whole */
         bar_ok(8, 17, 40, 21, 50, 0x5A, 0) &&    /* inside one byte */
         bar_ok(8, 24, 60, 31, 61, 0xFF, 0) &&    /* one whole byte */
         bar_ok(8, 0, 9, 319, 47, 0x3C, 0) &&     /* the full width */
         bar_ok(8, 100, 3, 100, 60, 0x81, 1) &&   /* lines */
         bar_ok(8, 5, 70, 200, 70, 0x7E, 1) && bar_ok(8, 300, 190, 319, 199, 0x11, 0);
    tgi_done();
    tgi_uninstall();
    show(tgi_static_bp320i, 0, 1);
    ok = ok && bar_ok(4, 13, 7, 50, 60, 9, 0) && bar_ok(4, 8, 16, 15, 47, 6, 0) && bar_ok(4, 0, 0, 319, 47, 5, 0) &&
         bar_ok(4, 40, 101, 40, 398, 15, 1) && bar_ok(4, 0, 380, 319, 399, 12, 0);
    tgi_done();
    tgi_uninstall();
    show(tgi_static_bp640, 1, 0);
    ok = ok && bar_ok(4, 601, 100, 639, 140, 6, 0) && bar_ok(4, 0, 150, 639, 199, 11, 0) &&
         bar_ok(4, 333, 7, 600, 7, 3, 1);
    tgi_done();
    tgi_uninstall();
    show(tgi_static_bp640i, 1, 1);
    ok = ok && bar_ok(2, 1, 1, 30, 40, 2, 0) && bar_ok(2, 620, 380, 639, 399, 3, 0);
    tgi_done();
    tgi_uninstall();
    RESULT(8) = ok ? 9 : 0;

    RESULT(9) = 0xAA;
    return 0;
}
