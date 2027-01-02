/* test_c64_isr.c — __interrupt handlers on the C64 (#1419)
 *
 * The C64 has no base page of its own for a handler: it saves the zero-page
 * bytes it and its callees use (ln45's __isr_zpsave). A raster interrupt
 * through the KERNAL's vector (c64_irq_set, c64_raster_irq) fires while the
 * main program computes with zero-page temporaries and pointers.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the handler ran (its count went up, frame by frame)
 *   [1] the main program's checksum with interrupts is the one without
 *   [2] the handler's own work (calls with parameters, a pointer) is right
 *   [3] __isr_depth is 0 again
 *   [4] with the KERNAL's interrupt chained, the jiffy clock runs too
 *   [5] c64_irq_reset: the KERNAL's vector ($EA31) back
 *   [6] a handler entered directly (as the hardware does, RTI back) keeps
 *       the caller's registers
 *   [7] $AA sentinel
 */
#include <c64.h>

#define OUT ((volatile unsigned char *)0xC0C0)

extern volatile unsigned char _isr_depth;   /* crt0's __isr_depth */

volatile unsigned char ticks;
volatile unsigned isr_sum, isr_bad;
unsigned char table[16];

/* called from the handler and from main: a stack frame, not static storage */
#pragma cc45 recurse
static unsigned mix(unsigned a, unsigned b, unsigned char k)
{
    return (a << 1) + (b ^ k) + table[k & 15];
}

__interrupt void raster(void)
{
    unsigned char i;
    unsigned s = 0;
    unsigned char *p = table;
    VIC.irr = VIC_IRQ_RASTER;
    for (i = 0; i < 16; ++i) s = mix(s, p[i], i);
    if (isr_sum && s != isr_sum) ++isr_bad;
    isr_sum = s;
    ++ticks;
}

/* the main program's work: 16-bit arithmetic, pointers, calls */
static unsigned checksum(void)
{
    unsigned s = 1, n;
    unsigned char *p;
    for (n = 0; n < 3000; ++n) {
        p = table + (n & 15);
        s = mix(s, *p + n, (unsigned char)n);
        s ^= s >> 3;
    }
    return s;
}

static void wait_ticks(unsigned char n)
{
    unsigned guard = 0;
    unsigned char t0 = ticks;
    while ((unsigned char)(ticks - t0) < n && ++guard) { }
}

volatile unsigned char direct_x, direct_y, direct_a;
__interrupt void direct(void) { ++ticks; }

int main(void)
{
    unsigned quiet, busy;
    unsigned char i, j0;
    for (i = 0; i < 16; ++i) table[i] = (unsigned char)(i * 37 + 5);

    quiet = checksum();                 /* no handler yet */

    c64_irq_set(raster, 0);
    c64_raster_irq(120);
    wait_ticks(3);
    busy = checksum();                  /* interrupted many times */
    OUT[0] = ticks >= 3;
    OUT[1] = busy == quiet;
    OUT[2] = isr_sum != 0 && isr_bad == 0;
    OUT[3] = _isr_depth == 0;

    c64_irq_set(raster, 1);             /* the KERNAL's interrupt after it */
    j0 = C64_JIFFIES[2];
    wait_ticks(10);
    OUT[4] = C64_JIFFIES[2] != j0;

    c64_irq_reset();
    OUT[5] = *(unsigned char *)0x0314 == 0x31 && *(unsigned char *)0x0315 == 0xEA;

    /* entered as the hardware would: P and the return address pushed */
    __asm__("ldx #$5A");
    __asm__("ldy #$A5");
    __asm__("lda #>@ret");
    __asm__("pha");
    __asm__("lda #<@ret");
    __asm__("pha");
    __asm__("php");
    __asm__("lda #$3C");
    __asm__("jmp _direct");
    __asm__("@ret:");
    __asm__("sta _direct_a");
    __asm__("stx _direct_x");
    __asm__("sty _direct_y");
    OUT[6] = direct_a == 0x3C && direct_x == 0x5A && direct_y == 0xA5;

    OUT[7] = 0xAA;
    return 0;
}
