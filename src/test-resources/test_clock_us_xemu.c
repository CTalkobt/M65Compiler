/* test_clock_us_xemu.c — <time.h>'s clock_us (stdlib/clock_us.c)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] never goes back over 3000 reads (across frames)
 *   [1] finer than a frame: several different values while clock() stays
 *   [2] 50 frames (clock()) are 50 frames of microseconds, within one frame
 *   [3] $AA sentinel
 */
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)

int main(void) {
    unsigned long a, b, frame = 1000000UL / CLOCKS_PER_SEC;
    unsigned int i, n;
    clock_t c;
    unsigned char ok;

    /* [0] */
    ok = 1;
    a = clock_us();
    for (i = 0; i < 3000; i++) {
        b = clock_us();
        if (b < a) ok = 0;
        a = b;
    }
    OUT[0] = ok;

    /* [1] */
    c = clock();
    while (clock() == c) { }
    c = clock();
    a = clock_us();
    n = 0;
    while (clock() == c) {
        b = clock_us();
        if (b != a) n++;
        a = b;
    }
    OUT[1] = n >= 4;

    /* [2] */
    c = clock();
    while (clock() == c) { }
    c = clock();
    a = clock_us();
    while (clock() - c < 50) { }
    b = clock_us() - a;
    OUT[2] = b + frame >= 50 * frame && b <= 51 * frame;

    OUT[3] = 0xAA;
    return 0;
}
