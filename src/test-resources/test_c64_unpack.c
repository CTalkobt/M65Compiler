// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64_unpack.c - <unpack.h> on the C64 (#1307): the 6502 decoders of
// formats 1 and 2 (lib/c64/unpack*.s45), on streams pack45 made to $6000
// (c64_unpack_stream.h: src/test/gen_c64_unpack_stream.sh).
//
// Results at $C0C0 (01 = pass):
//   +0 format 1 to $6000: the bytes and the count (5000)
//   +1 format 1 in place: the stream copied to $6000 + its in-place offset
//   +2 format 2, image a (16 colours, from the left), to $6000
//   +3 a in place
//   +4 image b (256 pixels a row, from above)
//   +5 image c with unpack_to to $7000 (a row of 5 bytes)
//   +6 beyond 64 KB: a stream to $40000, unpack_to $40000, a source at
//      $10000: UNPACK_ERROR, nothing written
//   +7 a stream of format 3: UNPACK_ERROR          +8 $AA
#include <unpack.h>
#include <string.h>
#include "c64_unpack_stream.h"

UNPACK_IMAGES;

#define OUT ((volatile unsigned char *)0xC0C0)
#define AREA ((unsigned char *)0x6000)
#define ADDR(p) ((unsigned long)(unsigned int)(p))

static unsigned char expect(unsigned int i) {
    unsigned int block = (i >> 8) % 3;
    if (block == 0) return (unsigned char)(i * 7);
    if (block == 1) return (unsigned char)(0x41 + i % 13);
    return 0x55;
}

static unsigned char pattern(void) {
    unsigned int i;
    for (i = 0; i < 5000; i++)
        if (AREA[i] != expect(i)) return 0;
    return 1;
}

static void clear(void) { memset(AREA, 0xEE, 0x2000); }

int main(void) {
    static const unsigned char fmt3[8] = {3, 0, 0x60, 0, 0, 0, 0, 0};
    unsigned long n;

    clear();
    n = unpack(ADDR(f1));
    OUT[0] = n == 5000 && pattern() && AREA[5000] == 0xEE;   /* nothing past the end */

    clear();
    memcpy(AREA + F1_INPLACE, f1, sizeof f1);
    n = unpack(ADDR(AREA + F1_INPLACE));
    OUT[1] = n == 5000 && pattern();        /* (the stream's end lies past 5000) */

    clear();
    n = unpack(ADDR(a));
    OUT[2] = n == sizeof a_img && memcmp(AREA, a_img, sizeof a_img) == 0 && AREA[sizeof a_img] == 0xEE;

    clear();
    memcpy(AREA + A_INPLACE, a, sizeof a);
    n = unpack(ADDR(AREA + A_INPLACE));
    OUT[3] = n == sizeof a_img && memcmp(AREA, a_img, sizeof a_img) == 0;

    clear();
    n = unpack(ADDR(b));
    OUT[4] = n == sizeof b_img && memcmp(AREA, b_img, sizeof b_img) == 0 && AREA[sizeof b_img] == 0xEE;

    clear();
    n = unpack_to(ADDR(c), 0x7000UL);
    OUT[5] = n == sizeof c_img && memcmp((unsigned char *)0x7000, c_img, sizeof c_img) == 0 && AREA[0] == 0xEE;

    clear();
    OUT[6] = unpack(ADDR(far)) == UNPACK_ERROR && unpack_to(ADDR(f1), 0x40000UL) == UNPACK_ERROR &&
             unpack(0x10000UL + ADDR(f1)) == UNPACK_ERROR && AREA[0] == 0xEE && AREA[0x1FFF] == 0xEE;

    OUT[7] = unpack(ADDR(fmt3)) == UNPACK_ERROR && unpack_to(ADDR(fmt3), 0x6000UL) == UNPACK_ERROR;
    OUT[8] = 0xAA;
    return 0;
}
