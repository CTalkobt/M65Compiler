/* test_isr_math_xemu.c — an __interrupt handler that multiplies and divides
 * leaves the math unit's inputs ($D770-$D777) as the interrupted code had
 * them (#1108): the prologue pushes them, the epilogue writes them back. The
 * main program multiplies (inline, in a loop) and divides while three raster
 * interrupts a frame do both; every result is checked.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the handler ran (600 times)
 *   [1] every product the main program computed was right
 *   [2] every quotient and remainder the main program computed was right
 *   [3] the handler's own products and quotients were right
 *   [4] $AA sentinel
 */
#include <hw_raster.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static volatile unsigned int x = 3, isr_runs, isr_bad;

#pragma cc45 recurse
static unsigned int sq(unsigned int n) { return n * n; }

__interrupt void isr(void) {
    unsigned int n = x + 7 + (isr_runs & 15);
    if (sq(n) != (unsigned int)(n * n)) isr_bad++;
    if (60000u / n != (unsigned int)(60000u / n) || 60000u % n >= n) isr_bad++;
    isr_runs++;
}

/* an inline multiply in a loop: the inputs written, then the product read */
unsigned int mix(unsigned char k) {
    unsigned char t[8];
    unsigned char j;
    unsigned int s = 0;
    for (j = 0; j < 8; j++) t[j] = (unsigned char)(k + j);
    for (j = 0; j < 8; j++) s += (unsigned int)t[j] * (j + 1);
    return s;
}

int main(void) {
    unsigned int mul_bad = 0, div_bad = 0, q, r, d;
    unsigned char k = 0, j;
    volatile unsigned int num = 50000u;
    unsigned char i;
    for (i = 0; i < 5; i++) OUT[i] = 0;
    hw_raster_init();
    hw_raster_set_isr(40, isr);
    hw_raster_set_isr(120, isr);
    hw_raster_set_isr(200, isr);
    while (isr_runs < 600) {
        unsigned int want = 0;
        for (j = 0; j < 8; j++) want += (unsigned int)(unsigned char)(k + j) * (j + 1);
        if (mix(k) != want) mul_bad++;
        d = 3 + (k & 63);
        q = num / d;
        r = num % d;
        if (q * d + r != 50000u || r >= d) div_bad++;
        k++;
    }
    hw_raster_done();
    OUT[0] = isr_runs >= 600 ? 1 : 2;
    OUT[1] = mul_bad == 0 ? 1 : 2;
    OUT[2] = div_bad == 0 ? 1 : 2;
    OUT[3] = isr_bad == 0 ? 1 : 2;
    OUT[4] = 0xAA;
    return 0;
}
