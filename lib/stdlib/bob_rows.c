/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob_rows.c — bob_image_from_rows (<bob.h>, #756): a picture's rows (a
 * byte a pixel) to the image layout, vertical stripes, at a 28-bit address:
 * bpp 8, pixel (x, y) at dst + x * h + y; bpp 4, pixels 2k and 2k + 1 the
 * low and high nibble of dst + k * h + y */
#include <bob.h>

unsigned long bob_image_from_rows(bob_image_t *img, const unsigned char *rows, unsigned int w, unsigned int h,
                                  unsigned char bpp, signed int transparent, unsigned long dst) {
    unsigned char __far *d = (unsigned char __far *)dst;
    unsigned int x, y, cols = bpp == 4 ? (w + 1) >> 1 : w;
    unsigned char v;
    img->img.w = w;
    img->img.h = h;
    img->img.bpp = bpp;
    img->img.transparent = transparent;
    img->img.data = dst;
    img->fmt = bpp == 4 ? BOB_FMT_NCM : BOB_FMT_FCM;
    img->hot_x = img->hot_y = 0;
    img->box_x = img->box_y = img->box_w = img->box_h = 0;
    img->color = 0;
    for (x = 0; x < cols; x++)
        for (y = 0; y < h; y++) {
            if (bpp == 4) {
                v = rows[y * w + 2 * x] & 15;
                if (2 * x + 1 < w) v |= (unsigned char)(rows[y * w + 2 * x + 1] << 4);
            } else
                v = rows[y * w + x];
            *d++ = v;
        }
    return dst + (unsigned long)cols * h;
}
