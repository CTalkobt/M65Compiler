/* test_dma_builtin_xemu.c — the __dma_copy / __dma_fill builtins: the
 * copies and fills right, and the interrupt flag as it was before (they
 * start their job with interrupts held off, php / sei ... plp, #882)
 *   1 __dma_copy of 300 bytes
 *   2 __dma_fill of 200 bytes
 *   3 with interrupts on: on after
 *   4 with interrupts off (sei): off after
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#define R ((volatile unsigned char *)0xC0C0)
#define FLAGS (*(volatile unsigned char *)0xC0F0)

static unsigned char src[300], dst[300], fill[210];

int main(void) {
    unsigned int k;
    unsigned char ok;
    for (k = 0; k < 8; k++) R[k] = 0;
    for (k = 0; k < 300; k++) src[k] = (unsigned char)(k * 7 + 3);
    for (k = 0; k < 210; k++) fill[k] = 0x11;

    __dma_copy(dst, src, 300);
    for (ok = 1, k = 0; k < 300; k++)
        if (dst[k] != src[k]) ok = 0;
    R[0] = ok;

    __dma_fill(fill + 5, 200, 0x5A);
    for (ok = 1, k = 0; k < 210; k++)
        if (fill[k] != (k >= 5 && k < 205 ? 0x5A : 0x11)) ok = 0;
    R[1] = ok;

    __asm__("cli");
    __dma_copy(dst, src, 10);
    __asm__("php\n pla\n sta $C0F0");
    R[2] = (FLAGS & 4) == 0;

    __asm__("sei");
    __dma_fill(dst, 10, 0);
    __asm__("php\n pla\n sta $C0F0\n cli");
    R[3] = (FLAGS & 4) != 0 && dst[0] == 0 && dst[9] == 0 && dst[10] == src[10];

    R[4] = 0xAA;
    return 0;
}
