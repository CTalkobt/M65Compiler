// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64_reumem.c - memcpy, memmove and memset through the REU (#1305)
//
// Each at sizes about the REU's threshold (32 bytes) and larger, memmove
// overlapping both ways, in 1 KB chunks and in 64-byte ones, checked byte
// by byte against plain loops; then a copy timed (CIA 1's timer A) through
// the REU and with reu_mem(0) (the CPU's loops). -DREU: an REU is there
// (the case's machine fits one): reu_init finds it and the REU's copy is
// at least 3 times as fast; without, reu_init 0 and the CPU's loops do it
// all (the results the same).
#include <reu.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define CIA1_TA ((volatile unsigned char *)0xDC04)
#define CIA1_CRA (*(volatile unsigned char *)0xDC0E)

static unsigned char src[3100], dst[3100];
static const unsigned int SIZES[] = {1, 31, 32, 33, 255, 256, 257, 1000, 3000};

static unsigned char check_copy(unsigned int n) {
    unsigned int i;
    for (i = 0; i < n + 8; i++) dst[i] = 0xEE;
    memcpy(dst, src, n);
    for (i = 0; i < n; i++)
        if (dst[i] != src[i]) return 0;
    for (; i < n + 8; i++)
        if (dst[i] != 0xEE) return 0;   /* nothing past the end */
    return 1;
}

static unsigned char check_set(unsigned int n) {
    unsigned int i;
    for (i = 0; i < n + 8; i++) dst[i] = 0xEE;
    memset(dst, 0x5A, n);
    for (i = 0; i < n; i++)
        if (dst[i] != 0x5A) return 0;
    for (; i < n + 8; i++)
        if (dst[i] != 0xEE) return 0;
    return 1;
}

/* memmove of n bytes from dst + from to dst + to, against a byte loop */
static unsigned char check_move(unsigned int from, unsigned int to, unsigned int n) {
    unsigned int i;
    for (i = 0; i < 3100; i++) dst[i] = src[i] = (unsigned char)(i * 13 + 1);
    memmove(dst + to, dst + from, n);
    if (to > from) { for (i = n; i-- > 0;) src[to + i] = src[from + i]; }
    else for (i = 0; i < n; i++) src[to + i] = src[from + i];
    for (i = 0; i < 3100; i++)
        if (dst[i] != src[i]) return 0;
    return 1;
}

static unsigned char all(void) {
    unsigned char k, ok = 1;
    unsigned int i;
    for (i = 0; i < 3100; i++) src[i] = (unsigned char)(i * 7 + 3);
    for (k = 0; k < sizeof SIZES / sizeof SIZES[0]; k++) {
        ok &= check_copy(SIZES[k]);
        ok &= check_set(SIZES[k]);
    }
    ok &= check_move(0, 100, 2000);     /* up: overlapping */
    ok &= check_move(100, 0, 2000);     /* down */
    ok &= check_move(0, 40, 33);
    return ok;
}

/* CIA 1 timer A's ticks for a 3000-byte copy (counting down from $FFFF) */
static unsigned int timed(void) {
    unsigned int t0, t1;
    unsigned char cra = CIA1_CRA;
    CIA1_CRA = 0;                       /* stop: the KERNAL's IRQ timer, put back */
    CIA1_TA[0] = 0xFF;
    CIA1_TA[1] = 0xFF;
    CIA1_CRA = 0x11;                    /* load, run (one shot off) */
    t0 = CIA1_TA[0] | CIA1_TA[1] << 8;
    memcpy(dst, src, 3000);
    t1 = CIA1_TA[0] | CIA1_TA[1] << 8;
    CIA1_CRA = 0;
    CIA1_TA[0] = 0x25;                  /* (the KERNAL's 1/60 s: $4025 PAL) */
    CIA1_TA[1] = 0x40;
    CIA1_CRA = cra | 0x10;
    return t0 - t1;
}

int main(void) {
    unsigned int banks, fast, slow;
    banks = reu_init();
#ifdef REU
    OUT[0] = banks != 0;
#else
    OUT[0] = banks == 0;
#endif
    OUT[1] = all();                     /* 1 KB chunks */
    reu_chunk(64);
    OUT[2] = all();                     /* many chunks */
    reu_chunk(1024);
    reu_mem(0);
    OUT[3] = all();                     /* the CPU's loops */
    slow = timed();
    reu_mem(1);
    fast = timed();
#ifdef REU
    OUT[4] = fast * 3 < slow;
#else
    OUT[4] = 1;                         /* (no REU: reu_mem(1) stays off) */
#endif
    OUT[5] = 0xAA;
    *(volatile unsigned int *)0xC0D0 = slow;
    *(volatile unsigned int *)0xC0D2 = fast;
    return 0;
}
