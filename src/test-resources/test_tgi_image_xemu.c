/* test_tgi_image_xemu.c — <tgi.h>'s images (tgi_image.s45, #756):
 * tgi_imagesize, tgi_getimage, tgi_putimage, tgi_putimage_scaled
 *
 * Results at $C0C0 (01 = pass):
 *   [0] 320x200: getimage (corners reversed) gives the stripes; putimage
 *       copies them back, the pixels around kept
 *   [1] 320x200: clipped at each edge; getimage of a rectangle partly off
 *       the screen reads 0 there
 *   [2] 320x200: TGI_PUT_MASK (the DMA's transparency); an image in bank 4/5
 *   [3] 320x200: putimage_scaled twice, half and 3/4 the size, clipped at
 *       the top left (the fraction kept); its errors
 *   [4] 640x200: getimage / putimage at even x (by DMA), odd x and an odd
 *       width (a pixel at a time), TGI_PUT_MASK, imagesize
 *   [5] bitplanes (a generic driver): getimage / putimage, clipped, masked
 *   [6] an 8 bpp image on 640x200, putimage_scaled refused there
 *   [7] $AA sentinel
 */
#pragma cc45 signed_default

#include <tgi.h>
#include <far_ptr.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char buf[2400], buf2[2400];
static tgi_image_t img, img2;

#define ADDR(p) ((unsigned long)(unsigned int)(p))

/* the colour of the source picture's pixel (x, y), never 0 */
static unsigned char src(int x, int y, unsigned char mask) {
    unsigned char c = (unsigned char)(x * 16 + y * 3 + 1) & mask;
    return c ? c : 1;
}

static void picture(int x0, int y0, int w, int h, unsigned char mask) {
    int x, y;
    for (x = 0; x < w; x++)
        for (y = 0; y < h; y++) {
            tgi_setcolor(src(x, y, mask));
            tgi_setpixel(x0 + x, y0 + y);
        }
}

/* image pixel (x, y) of stripes m (bpp 8 or 4) */
static unsigned char pix(const unsigned char *m, unsigned int h, unsigned char bpp, int x, int y) {
    if (bpp == 8) return m[(unsigned)x * h + y];
    return (unsigned char)((x & 1) ? m[(unsigned)(x >> 1) * h + y] >> 4 : m[(unsigned)(x >> 1) * h + y] & 15);
}

/* wrong pixels around and in the image m (w x h) drawn at (x0, y0): its
 * pixels (t: those of colour t show bg), bg one pixel around it; off the
 * screen not checked */
static unsigned int verify(int x0, int y0, const unsigned char *m, int w, int h, unsigned char bpp, int t,
                           unsigned char bg) {
    int x, y;
    unsigned int n = 0;
    unsigned char want, c;
    for (x = x0 - 1; x <= x0 + w; x++)
        for (y = y0 - 1; y <= y0 + h; y++) {
            if (x < 0 || y < 0 || x > (int)tgi_getmaxx() || y > (int)tgi_getmaxy()) continue;
            want = bg;
            if (x >= x0 && x < x0 + w && y >= y0 && y < y0 + h) {
                c = pix(m, (unsigned)h, bpp, x - x0, y - y0);
                if (t < 0 || c != (unsigned char)t) want = c;
            }
            if (tgi_getpixel(x, y) != want) n++;
        }
    return n;
}

/* the source picture's pixels in stripes m */
static unsigned int stripes(const unsigned char *m, int w, int h, unsigned char bpp, unsigned char mask) {
    int x, y;
    unsigned int n = 0;
    for (x = 0; x < w; x++)
        for (y = 0; y < h; y++)
            if (pix(m, (unsigned)h, bpp, x, y) != src(x, y, mask)) n++;
    return n;
}

static void fill(int x1, int y1, int x2, int y2, unsigned char c) {
    tgi_setcolor(c);
    tgi_bar(x1, y1, x2, y2);
}

static int t_fcm(void) {
    int ok;
    picture(10, 20, 13, 10, 0xFF);
    ok = tgi_imagesize(10, 20, 22, 29) == 130 && tgi_imagesize(22, 29, 10, 20) == 130;
    tgi_getimage(22, 29, 10, 20, ADDR(buf), &img);
    ok = ok && img.w == 13 && img.h == 10 && img.bpp == 8 && img.transparent == TGI_TRANSPARENT &&
         img.data == ADDR(buf) && stripes(buf, 13, 10, 8, 0xFF) == 0;
    fill(90, 40, 130, 70, 200);
    tgi_putimage(100, 50, &img, TGI_PUT_COPY);
    ok = ok && verify(100, 50, buf, 13, 10, 8, -1, 200) == 0;
    tgi_putimage(7, 60, &img, TGI_PUT_COPY);   /* across a character column */
    return ok && verify(7, 60, buf, 13, 10, 8, -1, 0) == 0;
}

static int t_clip(void) {
    int ok, x, y;
    unsigned int n = 0;
    tgi_clear();
    tgi_putimage(-3, -4, &img, TGI_PUT_COPY);
    ok = verify(-3, -4, buf, 13, 10, 8, -1, 0) == 0;
    tgi_putimage(312, 195, &img, TGI_PUT_COPY);
    ok = ok && verify(312, 195, buf, 13, 10, 8, -1, 0) == 0;
    tgi_putimage(-20, 50, &img, TGI_PUT_COPY);    /* wholly off: nothing */
    tgi_putimage(320, 50, &img, TGI_PUT_COPY);
    tgi_putimage(50, 200, &img, TGI_PUT_COPY);
    for (x = 0; x < 320; x += 7) n += tgi_getpixel(x, 50) != 0;
    ok = ok && n == 0;
    /* a rectangle partly off the screen: 0 there */
    tgi_clear();
    picture(0, 0, 13, 10, 0xFF);
    for (n = 0; n < sizeof buf2; n++) buf2[n] = 0x55;
    tgi_getimage(-2, -3, 10, 6, ADDR(buf2), &img2);
    ok = ok && img2.w == 13 && img2.h == 10;
    for (x = 0; x < 13; x++)
        for (y = 0; y < 10; y++)
            if (buf2[x * 10 + y] != ((x < 2 || y < 3) ? 0 : src(x - 2, y - 3, 0xFF))) ok = 0;
    buf2[66] = 0x55;
    tgi_getimage(-30, -30, -20, -25, ADDR(buf2), &img2);   /* none on it: 11 x 6, all 0 */
    for (n = 0; n < 66; n++) if (buf2[n] != 0) ok = 0;
    return ok && buf2[66] == 0x55;
}

static int t_mask(void) {
    unsigned int i;
    int ok;
    far_ptr_t fp;
    unsigned long fa;
    unsigned char __far *f;
    for (i = 0; i < 130; i++) if (i % 3 == 0) buf[i] = 7;
    img.transparent = 7;
    tgi_clear();
    fill(50, 50, 80, 80, 200);
    tgi_putimage(55, 60, &img, TGI_PUT_MASK);
    ok = verify(55, 60, buf, 13, 10, 8, 7, 200) == 0;
    tgi_putimage(55, 60, &img, TGI_PUT_COPY);      /* the 7s drawn */
    ok = ok && verify(55, 60, buf, 13, 10, 8, -1, 200) == 0;
    /* in bank 4/5 */
    fp = far_malloc(130, BANK5);
    fa = (unsigned long)fp.bytes[0] << 16 | fp.bytes[2] << 8 | fp.bytes[1];
    if (!fa) fp = far_malloc(130, BANK4), fa = (unsigned long)fp.bytes[0] << 16 | fp.bytes[2] << 8 | fp.bytes[1];
    ok = ok && fa != 0;
    f = (unsigned char __far *)fa;
    for (i = 0; i < 130; i++) f[i] = buf[i];
    img2 = img;
    img2.data = fa;
    tgi_clear();
    tgi_putimage(200, 100, &img2, TGI_PUT_MASK);
    ok = ok && verify(200, 100, buf, 13, 10, 8, 7, 0) == 0;
    tgi_getimage(200, 100, 212, 109, fa, &img2);    /* (the 7s now 0) */
    for (i = 0; i < 130; i++) if (f[i] != (buf[i] == 7 ? 0 : buf[i])) ok = 0;
    far_free(fp);
    img.transparent = TGI_TRANSPARENT;
    return ok;
}

/* the scaled image's pixel errors: (x0, y0) is where its top left is,
 * dw x dh its size; off the screen not checked */
static unsigned int vscaled(int x0, int y0, const unsigned char *m, unsigned int h, unsigned int sx, unsigned int sy,
                            int dw, int dh) {
    int x, y;
    unsigned int n = 0;
    for (x = 0; x < dw; x++)
        for (y = 0; y < dh; y++) {
            if (x0 + x < 0 || y0 + y < 0) continue;
            if (tgi_getpixel(x0 + x, y0 + y) !=
                m[(unsigned)((unsigned long)x * sx >> 8) * h + (unsigned)((unsigned long)y * sy >> 8)]) n++;
        }
    return n + (tgi_getpixel(x0 + dw, y0 + 1) != 0) + (tgi_getpixel(x0 + 1, y0 + dh) != 0);
}

static int t_scaled(void) {
    int ok;
    tgi_clear();
    picture(0, 0, 13, 10, 0xFF);
    tgi_getimage(0, 0, 12, 9, ADDR(buf), &img);
    tgi_clear();
    tgi_putimage_scaled(100, 20, &img, 0x80, 0x80, TGI_PUT_COPY);       /* 26 x 20 */
    ok = vscaled(100, 20, buf, 10, 0x80, 0x80, 26, 20) == 0;
    tgi_putimage_scaled(150, 20, &img, 0x200, 0x200, TGI_PUT_COPY);     /* 7 x 5 */
    ok = ok && vscaled(150, 20, buf, 10, 0x200, 0x200, 7, 5) == 0;
    tgi_putimage_scaled(200, 20, &img, 0xC0, 0x155, TGI_PUT_COPY);      /* 18 x 8 */
    ok = ok && vscaled(200, 20, buf, 10, 0xC0, 0x155, 18, 8) == 0;
    tgi_putimage_scaled(-3, -5, &img, 0x80, 0x60, TGI_PUT_COPY);        /* 26 x 27: the fraction */
    ok = ok && vscaled(-3, -5, buf, 10, 0x80, 0x60, 26, 27) == 0;
    tgi_geterror();
    tgi_putimage_scaled(10, 100, &img, 0, 0x100, TGI_PUT_COPY);
    ok = ok && tgi_geterror() == TGI_ERR_INV_ARG;
    img2 = img;
    img2.bpp = 4;
    tgi_putimage_scaled(10, 100, &img2, 0x100, 0x100, TGI_PUT_COPY);
    return ok && tgi_geterror() == TGI_ERR_INV_FUNC && tgi_getpixel(10, 100) == 0;
}

static int t_ncm(void) {
    int ok;
    unsigned int i;
    ok = tgi_install(tgi_static_ncm640) == TGI_ERR_OK;
    tgi_init();
    picture(20, 10, 13, 9, 15);
    ok = ok && tgi_imagesize(20, 10, 32, 18) == 7 * 9;
    tgi_getimage(20, 10, 32, 18, ADDR(buf), &img);              /* even x */
    ok = ok && img.bpp == 4 && img.w == 13 && stripes(buf, 13, 9, 4, 15) == 0;
    tgi_getimage(21, 10, 32, 18, ADDR(buf2), &img2);            /* odd x */
    ok = ok && img2.w == 12;
    for (i = 0; i < 12; i++) if (pix(buf2, 9, 4, (int)i, 4) != src((int)i + 1, 4, 15)) ok = 0;
    fill(98, 48, 130, 70, 9);
    tgi_putimage(100, 50, &img, TGI_PUT_COPY);                  /* even: DMA, the odd column alone */
    ok = ok && verify(100, 50, buf, 13, 9, 4, -1, 9) == 0;
    fill(98, 48, 130, 70, 9);
    tgi_putimage(101, 50, &img, TGI_PUT_COPY);                  /* odd */
    ok = ok && verify(101, 50, buf, 13, 9, 4, -1, 9) == 0;
    tgi_putimage(-5, -2, &img, TGI_PUT_COPY);
    ok = ok && verify(-5, -2, buf, 13, 9, 4, -1, 0) == 0;
    tgi_putimage(630, 195, &img, TGI_PUT_COPY);
    ok = ok && verify(630, 195, buf, 13, 9, 4, -1, 0) == 0;
    img.transparent = 3;
    for (i = 0; i < 63; i++) if (i % 4 == 1) buf[i] = (unsigned char)(buf[i] & 0xF0 | 3);
    fill(98, 48, 130, 70, 9);
    tgi_putimage(100, 50, &img, TGI_PUT_MASK);
    ok = ok && verify(100, 50, buf, 13, 9, 4, 3, 9) == 0;
    img.transparent = TGI_TRANSPARENT;
    return ok;
}

static int t_mixed(void) {
    /* an 8 bpp image on 640x200: a pixel at a time, the low nibbles */
    int ok;
    unsigned int i;
    for (i = 0; i < 40; i++) buf2[i] = (unsigned char)(i + 0x31);
    img2.w = 5;
    img2.h = 8;
    img2.bpp = 8;
    img2.transparent = TGI_TRANSPARENT;
    img2.data = ADDR(buf2);
    tgi_clear();
    tgi_putimage(300, 100, &img2, TGI_PUT_COPY);
    for (i = 0; i < 40; i++) buf[i] = buf2[i] & 15;
    ok = verify(300, 100, buf, 5, 8, 8, -1, 0) == 0;
    tgi_geterror();
    tgi_putimage_scaled(10, 10, &img2, 0x100, 0x100, TGI_PUT_COPY);
    ok = ok && tgi_geterror() == TGI_ERR_INV_FUNC;
    tgi_done();
    tgi_uninstall();
    return ok;
}

static int t_generic(void) {
    int ok;
    unsigned int i;
    ok = tgi_install(tgi_static_bp320) == TGI_ERR_OK;
    tgi_init();
    picture(30, 30, 11, 7, 0xFF);
    ok = ok && tgi_imagesize(30, 30, 40, 36) == 77;
    tgi_getimage(30, 30, 40, 36, ADDR(buf), &img);
    ok = ok && img.bpp == 8 && stripes(buf, 11, 7, 8, 0xFF) == 0;
    fill(98, 98, 120, 120, 44);
    tgi_putimage(101, 100, &img, TGI_PUT_COPY);
    ok = ok && verify(101, 100, buf, 11, 7, 8, -1, 44) == 0;
    tgi_putimage(-4, 196, &img, TGI_PUT_COPY);
    ok = ok && verify(-4, 196, buf, 11, 7, 8, -1, 0) == 0;
    for (i = 0; i < 77; i += 2) buf[i] = 5;
    img.transparent = 5;
    fill(98, 98, 120, 120, 44);
    tgi_putimage(101, 100, &img, TGI_PUT_MASK);
    ok = ok && verify(101, 100, buf, 11, 7, 8, 5, 44) == 0;
    tgi_geterror();
    tgi_putimage_scaled(10, 10, &img, 0x100, 0x100, TGI_PUT_COPY);
    ok = ok && tgi_geterror() == TGI_ERR_INV_FUNC;
    tgi_done();
    tgi_uninstall();
    return ok;
}

int main(void) {
    int ok;
    ok = tgi_install(tgi_static_stddrv) == TGI_ERR_OK;
    tgi_init();
    OUT[0] = ok && t_fcm();
    OUT[1] = t_clip();
    OUT[2] = t_mask();
    OUT[3] = t_scaled();
    tgi_done();
    tgi_uninstall();
    OUT[4] = t_ncm();
    OUT[6] = t_mixed();
    OUT[5] = t_generic();
    OUT[7] = 0xAA;
    return 0;
}
