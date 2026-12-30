/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* unpack.h — packed data (#345): streams pack45 (or ln45 --pack-overlays)
 * makes, unpacked by DMA to any 28-bit address (chip RAM, attic RAM).
 *
 *   unsigned long n = unpack(at);   at: where the stream is (28 bits);
 *                                   it unpacks to the address in its header
 *
 * A stream can be loaded inside the area it unpacks into, as far in as
 * pack45 reports ("in place"), and unpacked there: the writing never
 * overtakes the reading. pack45 writes that load address in front of it, so
 *
 *   cbm_load_far("TILES", 5, 8, 0x41234UL);    the in-place address pack45 printed
 *   unpack(0x41234UL);                         unpacks to its destination ($40000)
 *
 * <load.h>'s load_unpack does both in one call, also for a stream loaded to
 * attic RAM: load_unpack("tiles", 5, 0, 0x41234UL).
 *
 * Format 1 (Pack45.hpp): the format byte, the destination (4 bytes), then
 * tokens: literals, fills (DMA fill) and repeats (DMA copy). Format 2 (#666;
 * pack45 --image): an image in up to 16 colours, w (even, up to 256) x h
 * pixels, each coded against the pixel above or to its left; it unpacks to
 * h rows of w / 2 bytes, 4 bits a pixel (the left one the low nibble), each
 * the pixel's palette entry. Both unpack in place.
 *
 * unpack returns the number of bytes it wrote, or UNPACK_ERROR
 * (0xFFFFFFFFUL, the same as <limits.h>'s ULONG_MAX) for a stream it cannot
 * unpack: an unknown format byte, a format whose decoder is not linked (below),
 * or a format 2 header it cannot take; nothing is written then. 0 is a stream
 * of no bytes.
 *
 * Each format's decoder is a library member of its own, linked only when the
 * program asks for it (#666): at file scope, in any one of its files,
 *
 *   UNPACK_FORMAT1;         format 1 (stdlib_asm/unpack1.s45, 315 bytes)
 *   UNPACK_FORMAT2;         format 2 (stdlib_asm/unpack2.s45, 581 bytes and
 *                           0.9 KB of BSS); UNPACK_IMAGES is the same
 *
 * unpack / unpack_to (and load_unpack) return UNPACK_ERROR for a stream whose
 * decoder is not linked. A program that names none gets format 1: this header names it
 * itself, unless the program defines UNPACK_EXPLICIT_FORMATS before including
 * it (or <load.h>) in each of its files (or with cc45 -DUNPACK_EXPLICIT_FORMATS)
 * and names its formats: a program of format 2 streams alone then links no
 * format 1 decoder. ln45 --pack-overlays' files are format 1: their loader
 * links its decoder itself; so does font_load.
 *
 * On the C64 (cc45 --target=c64, #1307) the decoders are 6502 code
 * (lib/c64/unpack*.s45: no DMA, every byte copied by the CPU), chosen the
 * same way. The stream and its destination are in the C64's 64 KB: pack45
 * with -d below 0x10000; a stream to $10000 or more, or a source or
 * unpack_to destination there, gives UNPACK_ERROR. Format 1 writes about
 * 7 cycles a byte (5000 bytes: 35 ms), format 2 about 28 a pixel.
 *
 * Assembly (stdlib_asm/unpack.s45), from a program's own .s45 too (which
 * names the decoders it needs: .extern ___unpack_format1): the
 * stream's address in $10-$13 (unpack_to: the destination in $14-$17), then
 *   jsr ___unpack          (jsr ___unpack_to)
 * the count comes back in Q (A, X, Y, Z: bits 0-7 ... 24-31); $08-$19 and
 * the registers are changed.
 */
#ifndef _UNPACK_H
#define _UNPACK_H

#define UNPACK_FORMAT 1
#define UNPACK_FORMAT_IMAGE 2

/* what unpack / unpack_to return for a stream no linked decoder takes (an
   unknown format, a decoder not linked); <limits.h>'s ULONG_MAX */
#define UNPACK_ERROR 0xFFFFFFFFUL

/* link a format's decoder: at file scope, once in the program */
#define UNPACK_FORMAT1 __asm__(".extern ___unpack_format1")
#define UNPACK_FORMAT2 __asm__(".extern ___unpack_format2")
#define UNPACK_IMAGES UNPACK_FORMAT2

/* by default format 1, as before formats were chosen */
#ifndef UNPACK_EXPLICIT_FORMATS
UNPACK_FORMAT1;
#endif

/* (the ZP convention in either library: the overlay loader calls it from
   assembly). The library's name is __unpack, so a program's own function
   named unpack cannot take the overlay loader's call (#346) */
__fastcall__ unsigned long __unpack(unsigned long src);
#define unpack __unpack

/* The same to dst, the stream's own destination ignored: a stream unpacked
   to more than one place, or made with any -d */
__fastcall__ unsigned long __unpack_to(unsigned long src, unsigned long dst);
#define unpack_to __unpack_to

#endif
