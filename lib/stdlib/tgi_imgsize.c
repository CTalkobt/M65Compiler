/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tgi_imgsize.c — tgi_imagesize (<tgi.h>'s images, #756; the rest is
 * stdlib_asm/tgi_image.s45): the bytes tgi_getimage writes for the
 * rectangle (corners in any order) on the installed screen: w * h, or
 * (w + 1) / 2 * h on the 640x200 nibble-colour drivers (4 bpp) */
#include <tgi.h>

extern unsigned char __tgi_mode;    /* tgi_vars.s45: $80 nibble colour, $40 generic */

__fastcall__ unsigned int tgi_imagesize(signed int x1, signed int y1, signed int x2, signed int y2) {
    unsigned int w = (unsigned int)(x2 >= x1 ? x2 - x1 : x1 - x2) + 1;
    unsigned int h = (unsigned int)(y2 >= y1 ? y2 - y1 : y1 - y2) + 1;
    if ((__tgi_mode & 0xC0) == 0x80) w = (w + 1) >> 1;
    return w * h;
}
