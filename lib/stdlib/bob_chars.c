/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bob_chars.c — bob_chars_from_rows (<bob.h>, #756): a picture's rows (a
 * byte a pixel) to bob_rrb's image layout, BOB_FMT_CHARS: columns of
 * characters (8 pixels wide at bpp 8, 16 at bpp 4), each a blank character,
 * the image's ceil(h / 8) characters top to bottom, another blank, one
 * column after another from dst rounded up to a multiple of 64. A character
 * is 8 rows of 8 bytes: a byte a pixel (bpp 8), or two (bpp 4: the left one
 * the low nibble). Colour 0 is transparent. */
#include <bob.h>
#include <dma.h>

unsigned long bob_chars_from_rows(bob_image_t *img, const unsigned char *rows, unsigned int w, unsigned int h,
                                  unsigned char bpp, unsigned long dst) {
    unsigned char __far *d;
    unsigned int y, px, g = (h + 7) >> 3, cw = bpp == 4 ? 16 : 8, cols = (w + cw - 1) / cw, c, b;
    unsigned long size;
    unsigned char v;
    dst = (dst + 63) & ~63ul;
    size = (unsigned long)cols * (g + 2) * 64;
    img->img.w = w;
    img->img.h = h;
    img->img.bpp = bpp;
    img->img.transparent = 0;
    img->img.data = dst;
    img->fmt = BOB_FMT_CHARS;
    img->hot_x = img->hot_y = 0;
    img->box_x = img->box_y = img->box_w = img->box_h = 0;
    img->color = 0;
    dma_fill_far(dst, (unsigned int)size, 0);
    for (c = 0; c < cols; c++) {
        d = (unsigned char __far *)(dst + (unsigned long)c * (g + 2) * 64 + 64);
        for (y = 0; y < h; y++)
            for (b = 0; b < 8; b++) {
                px = c * cw + (bpp == 4 ? 2 * b : b);
                v = 0;
                if (px < w) v = bpp == 4 ? rows[y * w + px] & 15 : rows[y * w + px];
                if (bpp == 4 && px + 1 < w) v |= (unsigned char)(rows[y * w + px + 1] << 4);
                d[y * 8 + b] = v;
            }
    }
    return dst + size;
}
