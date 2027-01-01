// #1407: a pointer walk that stores a byte, as LoopPointerBound leaves
// sieve's mark loop: p's low byte kept in Y, (p),y with p's own low byte 0.
// Bounds with < and <=, steps across pages and above 255, a start at the
// end, a loop that does not run
#ifdef HOST
#include <stdio.h>
#include <stdint.h>
typedef uint8_t U8;
typedef uint16_t UI;
static U8 OUT[8];
#else
typedef unsigned char U8;
typedef unsigned int UI;
#define OUT ((volatile U8*)0xC0C0)
#endif
#define N 3000
static U8 arr[N];

static void clr(void) {
    UI i;
    for (i = 0; i < N; i++) arr[i] = 1;
}
static UI sum(void) {
    UI i, s = 0;
    for (i = 0; i < N; i++) s = (UI)(s * 3 + arr[i] + (i & 7));
    return s;
}
// k < N
static void markl(UI k0, UI step) {
    UI k = k0;
    while (k < N) {
        arr[k] = 0;
        k += step;
    }
}
// k <= N - 1
static void markle(UI k0, UI step) {
    UI k = k0;
    while (k <= N - 1) {
        arr[k] = 7;
        k += step;
    }
}
// sieve's shape: the step made in the loop around
static void marks(UI first, UI last) {
    UI i, k, st;
    for (i = first; i < last; i++) {
        st = i + i + 3;
        k = i + st;
        while (k < N) {
            arr[k] = 0;
            k += st;
        }
    }
}

int main(void) {
    UI i, a, b, c, d, e;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    clr();
    markl(0, 3); markl(1, 254); markl(2, 255); markl(5, 256); markl(9, 257);
    a = sum();
    clr();
    markle(0, 7); markle(100, 511); markle(N - 1, 1); markle(N - 2, 1000); markle(N, 1);
    b = sum();
    clr();
    markl(N - 1, 5); markl(N, 2); markl(0xFFF0u, 1); markl(1, 2999); markl(0, 3000);
    c = sum();
    clr();
    marks(0, 60);
    d = sum();
    clr();
    markle(3, 1); e = sum();
#ifdef HOST
    printf("%04X %04X %04X %04X %04X\n", a, b, c, d, e);
#endif
    OUT[0] = a == 0xE0C4;
    OUT[1] = b == 0x14AE;
    OUT[2] = c == 0xA947;
    OUT[3] = d == 0xE650;
    OUT[4] = e == 0x2442;
    OUT[7] = 0xAA;
#ifdef HOST
    for (i = 0; i < 8; i++) printf("%02X ", OUT[i]);
    printf("\n");
#endif
    return 0;
}
