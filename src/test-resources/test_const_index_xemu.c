// #1417: a[K + i] with a at a link-time address, K a constant and i a byte
// is a+K,y (the byte the index, not i + K added to a in 16 bits); and a
// constant pointer's p[i] / p[i + K] is $nnnn,y. Offsets below and above
// 255, indexes up to 255 (the element across a page), loads and stores, a
// signed byte index (left as it was)
#ifdef HOST
#include <stdio.h>
#include <stdint.h>
typedef uint8_t U8;
typedef int8_t S8;
typedef uint16_t UI;
static U8 OUT[8];
static U8 cbuf[0x400];
#define CP ((U8*)cbuf)
#else
typedef unsigned char U8;
typedef signed char S8;
typedef unsigned int UI;
#define OUT ((volatile U8*)0xC0C0)
#define CP ((U8*)0xC200)
#endif
static U8 g[700];

static void fill(U8 n, U8 v) {
    U8 i;
    for (i = 0; i < n; ++i) g[280 + i] = (U8)(v + i);
    for (i = 0; i < n; ++i) g[i + 17] ^= (U8)(i * 3);
}
static UI sumg(void) {
    UI i, s = 0;
    for (i = 0; i < 700; i++) s = (UI)(s * 5 + g[i]);
    return s;
}
static UI rd(U8 n) {
    U8 i;
    UI s = 0;
    for (i = 0; i < n; ++i) s = (UI)(s * 3 + g[300 + i] + g[i + 1]);
    return s;
}
static void cfill(U8 n, U8 v) {
    U8 i;
    for (i = 0; i < n; ++i) CP[i] = (U8)(v ^ i);
    for (i = 0; i < n; ++i) CP[i + 300] = (U8)(v + i);
}
static UI csum(U8 n) {
    U8 i;
    UI s = 0;
    for (i = 0; i < n; ++i) s = (UI)(s * 7 + CP[i] + CP[i + 300]);
    return s;
}
static UI sgn(void) {
    S8 i;
    UI s = 0;
    for (i = -20; i < 20; ++i) s = (UI)(s * 3 + g[300 + i]);
    return s;
}

int main(void) {
    UI i, a, b, c, d, e;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    for (i = 0; i < 700; i++) g[i] = (U8)i;
    fill(40, 9); fill(255, 0x5A);
    a = sumg();
    b = rd(255);
    cfill(255, 0x33); cfill(10, 0xC5);
    c = csum(255);
    d = sgn();
    fill(0, 1); cfill(0, 1);
    e = (UI)(sumg() ^ csum(1));
#ifdef HOST
    printf("%04X %04X %04X %04X %04X\n", a, b, c, d, e);
#endif
    OUT[0] = a == 0xD72B;
    OUT[1] = b == 0x3136;
    OUT[2] = c == 0x770E;
    OUT[3] = d == 0xC794;
    OUT[4] = e == 0xD6A1;
    OUT[7] = 0xAA;
    return 0;
}
