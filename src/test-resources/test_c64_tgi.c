/* test_c64_tgi.c — <tgi.h> on the C64 (cc45 --target=c64): "c64-hi.tgi"
 * and "c64-mcm.tgi", the bitmap at $E000 under the KERNAL ROM
 *
 * Results at $C0C0 (01 = pass):
 *   [0] tgi_install(tgi_static_stddrv) / tgi_init: no error, 320x200, 16
 *       colours; VIC bank 3, $D018 $38 (bit 0 reads 1), the bitmap on
 *   [1] tgi_setpixel / tgi_getpixel, off the screen 0
 *   [2] tgi_line across, tgi_bar's cells in its colour
 *   [3] tgi_circle's rightmost point, tgi_ellipse's top
 *   [4] tgi_outtextxy: the character ROM's glyph, pixel for pixel
 *   [5] tgi_clear; tgi_done: the VIC as it was
 *   [6] "c64-mcm.tgi": 160x200, three colours in one cell, read back
 *   [7] tgi_load_driver("c64-hi.tgi"), an unknown name: TGI_ERR_CANNOT_LOAD
 *   [8] tgi_setpattern_mono: a checkerboard bar; tgi_setsolid
 *   [9] tgi_imagesize / tgi_getimage / tgi_putimage (TGI_PUT_COPY, TGI_PUT_MASK)
 *   [10] $AA sentinel
 */
#include <tgi.h>
#include <tgi/tgi-error.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

__fastcall__ void __c64_charrom(void *dst, unsigned src, unsigned char n);

int main(void) {
    unsigned char ok, d018 = REG(0xD018), bank = REG(0xDD00) & 3, rows[8], r, b;
    tgi_install(tgi_static_stddrv);
    tgi_init();
    OUT[0] = tgi_geterror() == TGI_ERR_OK && tgi_getmaxx() == 319 && tgi_getmaxy() == 199 &&
             tgi_getcolorcount() == 16 && (REG(0xDD00) & 3) == 0 && (REG(0xD018) & 0xFE) == 0x38 && (REG(0xD011) & 0x20);
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_setpixel(10, 10);
    OUT[1] = tgi_getpixel(10, 10) == 1 && tgi_getpixel(11, 10) == 0 && tgi_getpixel(10, 11) == 0 &&
             tgi_getpixel(400, 10) == 0 && tgi_getpixel(-1, 10) == 0;
    tgi_line(0, 50, 319, 50);
    ok = tgi_getpixel(0, 50) == 1 && tgi_getpixel(200, 50) == 1 && tgi_getpixel(319, 50) == 1 && tgi_getpixel(200, 51) == 0;
    tgi_setcolor(TGI_COLOR_RED);
    tgi_bar(24, 24, 31, 31);
    OUT[2] = ok && tgi_getpixel(24, 24) == TGI_COLOR_RED && tgi_getpixel(31, 31) == TGI_COLOR_RED && tgi_getpixel(32, 31) == 0;
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_circle(100, 100, 10);
    tgi_ellipse(200, 100, 20, 8);
    OUT[3] = tgi_getpixel(110, 100) == 1 && tgi_getpixel(100, 100) == 0 && tgi_getpixel(200, 92) == 1;
    tgi_outtextxy(160, 160, "A");
    /* ("A" is PETSCII $C1 in cc45: screen code $41, the upper case A at $DA08) */
    __c64_charrom(rows, 0xD800 + 0x41 * 8, 8);
    ok = 1;
    for (r = 0; r < 8; r++)
        for (b = 0; b < 8; b++)
            if (tgi_getpixel(160 + b, 160 + r) != ((rows[r] << b) & 0x80 ? 1 : 0)) ok = 0;
    OUT[4] = ok && rows[1] != 0;
    {
        static const unsigned char checker[8] = { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
        tgi_setpattern_mono(checker, TGI_COLOR_WHITE, 0);
        tgi_bar(48, 48, 55, 55);
        ok = tgi_getpixel(48, 48) == 1 && tgi_getpixel(49, 48) == 0 && tgi_getpixel(48, 49) == 0 &&
             tgi_getpixel(49, 49) == 1 && tgi_getpixel(55, 55) == 1 && tgi_getpixel(56, 56) == 0;
        tgi_setsolid();
        tgi_bar(64, 48, 71, 55);
        OUT[8] = ok && tgi_getpixel(64, 48) == 1 && tgi_getpixel(65, 48) == 1;
    }
    {
        static unsigned char buf[16];
        tgi_image_t img;
        tgi_setcolor(TGI_COLOR_WHITE);
        tgi_setpixel(100, 150);
        tgi_setpixel(101, 151);
        tgi_getimage(100, 150, 103, 153, (unsigned long)(unsigned int)buf, &img);
        ok = tgi_imagesize(100, 150, 103, 153) == 16 && img.w == 4 && img.h == 4 && img.bpp == 8 &&
             buf[0] == 1 && buf[1 * 4 + 1] == 1 && buf[2 * 4] == 0 && buf[1] == 0;
        tgi_putimage(200, 150, &img, TGI_PUT_COPY);
        ok = ok && tgi_getpixel(200, 150) == 1 && tgi_getpixel(201, 151) == 1 && tgi_getpixel(202, 150) == 0;
        tgi_setpixel(202, 150);
        img.transparent = 0;
        tgi_putimage(200, 150, &img, TGI_PUT_MASK);     /* (its 0s left as they are) */
        ok = ok && tgi_getpixel(202, 150) == 1 && tgi_getpixel(200, 150) == 1;
        tgi_putimage(200, 150, &img, TGI_PUT_COPY);     /* (every pixel) */
        OUT[9] = ok && tgi_getpixel(202, 150) == 0;
    }
    tgi_clear();
    ok = tgi_getpixel(10, 10) == 0 && tgi_getpixel(200, 50) == 0;
    tgi_done();
    OUT[5] = ok && REG(0xD018) == d018 && (REG(0xDD00) & 3) == bank && !(REG(0xD011) & 0x20);
    tgi_uninstall();
    tgi_install(tgi_static_mcm);
    tgi_init();
    ok = tgi_geterror() == TGI_ERR_OK && tgi_getmaxx() == 159 && (REG(0xD016) & 0x10);
    tgi_setcolor(TGI_COLOR_RED);
    tgi_setpixel(40, 40);
    tgi_setcolor(TGI_COLOR_GREEN);
    tgi_setpixel(41, 40);
    tgi_setcolor(TGI_COLOR_BLUE);
    tgi_setpixel(42, 41);
    OUT[6] = ok && tgi_getpixel(40, 40) == TGI_COLOR_RED && tgi_getpixel(41, 40) == TGI_COLOR_GREEN &&
             tgi_getpixel(42, 41) == TGI_COLOR_BLUE && tgi_getpixel(43, 41) == 0;
    tgi_uninstall();
    tgi_load_driver("c64-hi.tgi");
    ok = tgi_geterror() == TGI_ERR_OK && tgi_getmaxx() == 319;
    tgi_uninstall();
    tgi_load_driver("mega65-fcm.tgi");
    OUT[7] = ok && tgi_geterror() == TGI_ERR_CANNOT_LOAD;
    OUT[10] = 0xAA;
    return 0;
}
