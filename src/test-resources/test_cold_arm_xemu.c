// #1407: an if's arm inside a loop that holds a loop of its own is placed
// after the expected code (ColdLoopArms): sieve's outer loop, an arm that
// returns from inside its loop, an if/else with a loop in each arm, and an
// arm inside an inner loop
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
static U8 flags[2100];

static UI sieve(UI size) {
    UI i, prime, k, count = 1;
    for (i = 0; i < size; i++) flags[i] = 1;
    for (i = 0; i < size; i++) {
        if (flags[i]) {
            prime = i + i + 3;
            k = i + prime;
            while (k < size) {
                flags[k] = 0;
                k += prime;
            }
            count++;
        }
    }
    return count;
}
// the arm returns from inside its loop
static UI findrun(const U8* p, UI n, U8 want) {
    UI i, j;
    for (i = 0; i < n; i++) {
        if (p[i] == want) {
            for (j = i; j < n; j++)
                if (p[j] != want) {
                    if (j - i >= 3) return (UI)(i * 100 + j);
                    break;
                }
        }
    }
    return 0xFFFF;
}
// a loop in each arm of an if / else
static UI twoarms(const U8* p, UI n) {
    UI i, s = 0, j;
    for (i = 0; i < n; i++) {
        if (p[i] & 1) {
            for (j = 0; j < (UI)(p[i] & 7); j++) s = (UI)(s * 3 + j);
        } else {
            for (j = 0; j < (UI)(p[i] & 3); j++) s = (UI)(s + j * 7 + 1);
        }
        s ^= i;
    }
    return s;
}
// the arm inside an inner loop
static UI nested(const U8* p, U8 rows, U8 cols) {
    U8 r, c, k;
    UI s = 0;
    for (r = 0; r < rows; r++)
        for (c = 0; c < cols; c++) {
            if (p[r * cols + c] > 200) {
                for (k = 0; k < c; k++) s = (UI)(s + p[r * cols + k]);
                s = (UI)(s << 1);
            }
            s += c;
        }
    return s;
}

int main(void) {
    UI i, a, b, c, d, e, f, g;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    a = sieve(2000);
    b = sieve(77);
    for (i = 0; i < 300; i++) flags[i] = (U8)((i * 37 + (i >> 3)) % 5);
    for (i = 40; i < 46; i++) flags[i] = 9;
    c = findrun(flags, 300, 9);
    d = findrun(flags, 300, 7);
    e = twoarms(flags, 300);
    for (i = 0; i < 120; i++) flags[i] = (U8)(i * 53 + 11);
    f = nested(flags, 10, 12);
    g = nested(flags, 1, 1);
#ifdef HOST
    printf("%u %u %04X %04X %04X %04X %04X\n", a, b, c, d, e, f, g);
#endif
    OUT[0] = a == 551;
    OUT[1] = b == 36;
    OUT[2] = c == 0x0FCE && d == 0xFFFF;
    OUT[3] = e == 0xEC1B;
    OUT[4] = f == 0x126D && g == 0;
    OUT[7] = 0xAA;
#ifdef HOST
    for (i = 0; i < 8; i++) printf("%02X ", OUT[i]);
    printf("\n");
#endif
    return 0;
}
