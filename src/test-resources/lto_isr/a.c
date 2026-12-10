/* lto_isr/a.c — call cycles across files given stack frames (LTO stage B5,
 * #1054) together with an __interrupt handler and the overlaid storage of
 * static-allocation functions (#1103).
 *
 * is_even (here) and is_odd (b.c) call each other: with LTO ln45 gives them
 * stack frames, so a raster interrupt may run them while the main program is
 * in the middle of them. The handler also calls b.c's twice, which ln45
 * inlines into it (B7). outer (static allocation) keeps an array and
 * scalars across a call into the cycle that reaches b.c's mix (static
 * allocation, an array of its own): their storage must not be overlaid.
 * With -DISR_LEAF the handler also runs down_a's cycle: it reaches
 * leaf_sum, which is inlined into down_a (by ln45) and down_b (by cc45), so
 * nothing with static storage, and it links. With -DISR_MIX the handler goes
 * through the cycle to mix, which keeps static allocation: that stays the
 * link's error ("reachable from ISR handler").
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the handler ran (raster interrupts during the main loop)
 *   [1] every is_even the handler computed was right
 *   [2] every is_even the main program computed was right, with the
 *       interrupts landing inside the cycle
 *   [3] outer's array and scalars as they were after the call through the
 *       cycle into mix; mix's result right
 *   [4] the handler's inlined twice right
 *   [5] $AA sentinel
 */
#include <hw_raster.h>

#define OUT ((volatile unsigned char *)0xC0C0)

/* in b.c */
unsigned char is_odd(unsigned int n);
unsigned int down_b(unsigned int n);
unsigned int mix(unsigned char k);
unsigned int leaf_sum(unsigned int a, unsigned int b);
unsigned char twice(unsigned char v);

unsigned char is_even(unsigned int n) { return n == 0 ? 1 : is_odd(n - 1); }

/* a cycle that reaches a static-allocation function (leaf_sum) */
unsigned int down_a(unsigned int n) {
    if (n == 0) return 0;
    unsigned int sq = n * n;
    unsigned int below = down_b(n - 1);
    return leaf_sum(sq, below) + n;
}

/* reaches mix (static allocation) through the cycle: is_even's frames */
unsigned int via_cycle(unsigned char k) { return is_even(k) ? mix(k) : mix(k + 1); }

static volatile unsigned int isr_runs, isr_bad, main_bad;
static volatile unsigned char isr_n, isr_twice_bad;

__interrupt void isr(void) {
    unsigned char n = isr_n;
    isr_n = (unsigned char)(n + 7) & 31;
    if (is_even(n) != ((n & 1) == 0)) isr_bad++;
    if (twice(n) != (unsigned char)(n + n)) isr_twice_bad = 1;
#ifdef ISR_LEAF
    if (down_a(3) != 20) isr_bad++;          /* 1 + 4 + 9 + 1 + 2 + 3 */
#endif
#ifdef ISR_MIX
    if (via_cycle(2) == 0) isr_bad++;
#endif
    isr_runs++;
}

/* static allocation: buf, a and b live across the call */
unsigned char outer(unsigned char seed) {
    unsigned char buf[12];
    unsigned char i, ok = 1;
    unsigned int a = seed * 3u, b = seed + 1000u, r;
    for (i = 0; i < 12; i++) buf[i] = (unsigned char)(seed + i * 5);
    r = via_cycle(seed);
    for (i = 0; i < 12; i++)
        if (buf[i] != (unsigned char)(seed + i * 5)) ok = 0;
    if (a != seed * 3u || b != seed + 1000u) ok = 0;
    /* mix(k) = sum of (k + j) * (j + 1) for j = 0..7 (k = seed, or seed + 1 when seed is odd) */
    {
        unsigned char k = (seed & 1) ? seed + 1 : seed, j;
        unsigned int want = 0;
        for (j = 0; j < 8; j++) want += (unsigned int)(unsigned char)(k + j) * (j + 1);
        if (r != want) ok = 0;
    }
    return ok;
}

int main(void) {
    unsigned int i, f;
    unsigned char ok3 = 1;
    for (i = 0; i < 6; i++) OUT[i] = 0;

    hw_raster_init();
    hw_raster_set_isr(40, isr);
    hw_raster_set_isr(120, isr);
    hw_raster_set_isr(200, isr);

    /* the main program in the cycle while the interrupts come */
    for (f = 0; f < 400; f++) {
        unsigned int n = (f * 13u) & 63;
        if (is_even(n) != ((n & 1) == 0)) main_bad++;
        if (!outer((unsigned char)f)) ok3 = 0;
        if (isr_runs > 60 && f > 100) break;
    }
    hw_raster_done();

    OUT[0] = isr_runs > 0 ? 1 : 2;
    OUT[1] = isr_bad == 0 ? 1 : 2;
    OUT[2] = main_bad == 0 ? 1 : 2;
    OUT[3] = ok3 ? 1 : 2;
    OUT[4] = isr_twice_bad == 0 ? 1 : 2;
    OUT[5] = 0xAA;
    return 0;
}
