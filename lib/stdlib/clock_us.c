/* clock_us.c — <time.h>'s clock_us: microseconds since power-on, from the
 * frame counter (clock()) and the raster line within the frame
 *
 * clock() counts frames in the KERNAL's interrupt, which comes at a fixed
 * raster line; between two of them the VIC-IV's physical raster line
 * ($D052, $D053 bits 0-3) says how far into the frame it is. The first
 * call measures the lines a frame and the line where clock() goes up
 * (about 3 frames); with interrupts off (clock() still) it gives up after
 * a few frames and counts from line 0. A time is good to about a raster
 * line: tens of microseconds. It wraps after 2^32 us, about 71 minutes.
 */

#include <time.h>

#define REG(a) (*(volatile unsigned char *)(a))

static unsigned long frame_us;          /* a frame's microseconds (0: not measured) */
static unsigned int lines;              /* physical raster lines a frame */
static unsigned int irq_line;           /* where clock() goes up */

static unsigned int raster(void) {
    unsigned char hi, lo;
    do {
        hi = REG(0xD053) & 0x0F;
        lo = REG(0xD052);
    } while (hi != (REG(0xD053) & 0x0F));
    return ((unsigned int)hi << 8) | lo;
}

static void measure(void) {
    clock_t c = clock();
    unsigned int r, last = raster(), top = 0;
    unsigned char wraps = 0;
    /* the line where clock() goes up (none: interrupts off, line 0) */
    while (clock() == c) {
        r = raster();
        if (r > top) top = r;
        if (r < last && ++wraps > 3) break;
        last = r;
    }
    irq_line = wraps > 3 ? 0 : raster();
    /* the lines a frame: the highest seen over a whole frame */
    wraps = 0;
    last = raster();
    while (wraps < 2) {
        r = raster();
        if (r > top) top = r;
        if (r < last) wraps++;
        last = r;
    }
    lines = top + 1;
    frame_us = 1000000UL / CLOCKS_PER_SEC;
}

__fastcall__ unsigned long clock_us(void) {
    clock_t c1, c2;
    unsigned int r;
    if (!frame_us) measure();
    do {
        c1 = clock();
        r = raster();
        c2 = clock();
    } while (c1 != c2);
    r = r >= irq_line ? r - irq_line : r + lines - irq_line;
    return c1 * frame_us + (unsigned long)r * frame_us / lines;
}
