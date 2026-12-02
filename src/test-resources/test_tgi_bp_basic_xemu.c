/* test_tgi_bp_basic_xemu.c — one bitplane screen drawn from BASIC and from C
 * (#656; test_tgi_bp_basic_xemu.bas, built with basic45 --link this file)
 *
 * setup() opens it with <tgi.h>'s mega65-bp320.tgi (4 planes), which enters
 * it in BASIC 65's screen table as its draw and view screen; the
 * interpreter's LINE, BOX and DOT then draw on it in the left half, and
 * cdraw() the same figures with tgi_line, tgi_bar and tgi_setpixel 160 pixels
 * to the right (20 bytes of each plane's lines). compare() counts the plane
 * bytes in which the halves differ, reading the planes where the VIC shows
 * them ($D033-$D03A: plane p in bank 4 + (p & 1), the segment in bits 1-3):
 * 0 when C's drawing has the interpreter's bytes.
 */
#include <tgi.h>
#include <tgi/tgi-error.h>

#define REG(a) (*(volatile unsigned char *)(a))

static unsigned char peekf(unsigned long a) { return *(volatile unsigned char __far *)a; }

unsigned char setup(void) {
    unsigned char n = 4;
    tgi_install(tgi_static_bp320);
    if (tgi_geterror() != TGI_ERR_OK) return 1;
    if (tgi_ioctl(TGI_IOCTL_PLANES, &n) != TGI_ERR_OK) return 2;
    tgi_init();
    return tgi_geterror();
}

/* the BASIC program's figures, x + 160 */
void cdraw(void) {
    tgi_setcolor(5);
    tgi_line(168, 10, 259, 10);       /* LINE 8,10,99,10 */
    tgi_bar(168, 20, 259, 40);        /* BOX 8,20,99,40,1 */
    tgi_line(190, 90, 190, 120);      /* LINE 30,90,30,120 */
    tgi_line(168, 50, 220, 80);       /* LINE 8,50,60,80 */
    tgi_setpixel(163, 3);             /* DOT 3,3 */
    tgi_setcolor(9);
    tgi_bar(177, 130, 250, 151);      /* BOX 17,130,90,151,1 */
    tgi_setcolor(14);
    tgi_line(161, 199, 319, 160);     /* LINE 1,199,159,160 */
}

/* the plane bytes of the left half unlike the right half's */
unsigned int compare(void) {
    unsigned int bad = 0, line, o;
    unsigned char p, b;
    unsigned long base;
    for (p = 0; p < 4; p++) {
        base = ((unsigned long)(4 + (p & 1)) << 16) | ((unsigned long)(REG(0xD033 + p) & 0x0E) << 12);
        for (line = 0; line < 200; line++) {
            o = (line >> 3) * 320 + (line & 7);
            for (b = 0; b < 20; b++)
                if (peekf(base + o + b * 8u) != peekf(base + o + (b + 20u) * 8u)) bad++;
        }
    }
    return bad;
}

unsigned char cget(unsigned char x, unsigned char y) {
    return tgi_getpixel(x, y);
}

void finish(void) {
    tgi_done();
    tgi_uninstall();
}
