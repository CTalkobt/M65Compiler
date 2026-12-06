/* fits.c — a program that fits below the mapped overlays' window keeps the
 * usual layout (#944's regression, reported by astrocrash).
 *
 * ln45's first estimate of the program's end is an upper bound: it counts a
 * stub for each function in an overlay and BSS before the SAC storage is
 * overlaid. The far file test_xemu.sh generates has 300 __far functions, all
 * called only from far code (one stub, 300 counted), and bulk[N] (-DN) puts
 * the real end below the window but the estimate above it. The map must show
 * no UNDER line. Checks, at $C0C0: the far call (01), then $AA.
 */
extern __far int fall(int x);
const unsigned char bulk[N] = {1};

int main(void) {
    volatile unsigned char *res = (volatile unsigned char *)0xC0C0;
    res[0] = fall(0) == (int)44850u && bulk[0] == 1 && bulk[N - 1] == 0;
    res[1] = 0xAA;
    return 0;
}
