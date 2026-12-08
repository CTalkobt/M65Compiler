/* test_stack16_xemu.c — the 16-bit CPU stack (E clear, SP topped at $CFFF)
 *
 * Results at $C0C0:
 *   [0] SPH inside main ($CF by default, #1090; $01 with -fno-stack16)
 *   [1] the stack's width inside main ($00 16-bit, E clear, by default; $20
 *       8-bit, E set, with -fno-stack16): with SP's low byte at $00 a push
 *       takes SPH down one (16-bit) or wraps within the page (8-bit). Not
 *       PHP's bit 5: on a real 45GS02 it reads 1 whatever E is (#949)
 *   [2] recursion DEPTH deep returns DEPTH (> 256 bytes of stack by default),
 *       with ROM IRQs taken at the bottom
 *   [3] variable-size alloca in a recursive function (asm alloca)
 *   [4] setjmp/longjmp through a nested call
 *   [5] sprintf %d
 *   [6] float multiply (BASIC ROM via JSRFAR)
 *   [7] KERNAL CHROUT (putchar) returns
 *   [8] $AA sentinel
 */
#include <stdio.h>
#include <string.h>
#include <setjmp.h>

#ifndef DEPTH
#define DEPTH 60     /* -fno-stack16: 4 (page 1 holds 256 bytes) */
#endif
#ifndef VA_N
#define VA_N 130     /* -fno-stack16: 50 */
#endif

#define OUT ((volatile unsigned char *)0xC0C0)
#define RASTER (*(volatile unsigned char *)0xD012)

void *alloca(unsigned int size);

unsigned char sph, spl_saved, sph_pushed;
static jmp_buf jb;

/* SPH, and SPH after a push from SPL $00 (the stack pointer and the flags
   put back after; interrupts off meanwhile) */
__attribute__((noinline)) void probe(void) {
    __asm__("php");
    __asm__("sei");
    __asm__("tsx");
    __asm__("tsy");
    __asm__("stx _spl_saved");
    __asm__("sty _sph");
    __asm__("ldx #$00");
    __asm__("txs");
    __asm__("pha");
    __asm__("tsy");
    __asm__("sty _sph_pushed");
    __asm__("ldy _sph");
    __asm__("tys");
    __asm__("ldx _spl_saved");
    __asm__("txs");
    __asm__("plp");
}

static void wait_frames(int n) {
    while (n--) {
        while (RASTER != 0) {}
        while (RASTER == 0) {}
    }
}

int deep(int n) {
    volatile char pad[16];
    pad[0] = n;
    if (n == 0) { wait_frames(3); return 0; }
    return deep(n - 1) + pad[0] - n + 1;
}

#pragma cc45 recurse
int va(int n) {
    char *p = alloca(n);
    memset(p, 7, n);
    if (n > 40) return va(n - 40) + p[0] + p[n - 1];
    return p[0] + p[n - 1];
}

void jumper(int v) { longjmp(jb, v); }

int main(void) {
    char buf[16];
    float f = 1.5f;
    int r;
    probe();
    OUT[0] = sph;
    OUT[1] = sph_pushed == sph ? 0x20 : 0x00;   /* (wrapped in its page: 8-bit) */
    r = deep(DEPTH);
    OUT[2] = r == DEPTH;
    r = va(VA_N);
    OUT[3] = r == 14 * ((VA_N + 39) / 40);
    r = setjmp(jb);
    if (r == 0) jumper(7);
    OUT[4] = r == 7;
    sprintf(buf, "%d", 12345);
    OUT[5] = strcmp(buf, "12345") == 0;
    f = f * 3.0f;
    OUT[6] = (int)f == 4;
    putchar('A');
    OUT[7] = 1;
    OUT[8] = 0xAA;
    return 0;
}
