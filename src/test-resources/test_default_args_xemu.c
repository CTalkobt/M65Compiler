/* test_default_args_xemu.c — default function arguments (#808)
 *
 * int f(int a, int b = 2): a call with fewer arguments gets the trailing
 * ones' defaults, evaluated at the call (no change to the calling
 * conventions). Checks: a prototype's defaults used by calls to its
 * definition, defaults of several types (char, long, a string, a pointer, an
 * enumerator), a default evaluated at each call (a call, a global's current
 * value), methods (., ->, a base struct's, a static one), a call through a
 * function pointer passing every argument, defaults added by a later
 * declaration.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 AA
 */

#include <string.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

enum Colour { BLACK, WHITE, RED };

int counter;
int level = 4;
char buffer[8] = "xyz";

int draw(int x, int y, char colour = WHITE);
int draw(int x, int y, char colour) { return x * 100 + y * 10 + colour; }

static __attribute__((noinline)) int next(void) { return ++counter; }

static __attribute__((noinline)) int mix(int a = 5, long b = 70000L, int c = next()) {
    return a + (int)(b - 69990L) + c;
}

static __attribute__((noinline)) int text(const char *s = "hello", char *dst = buffer, int n = level) {
    return (int)strlen(s) * 10 + dst[0] - 'x' + n;
}

int later(int a, int b);
int later(int a, int b = 9);             /* a default added by a later declaration */
int later(int a, int b) { return a * 10 + b; }

struct Ball {
    int x;
    int move(int dx = 2, int dy = 3) { return this->x + dx * 10 + dy; }
    static int scale(int v, int by = 3) { return v * by; }
};
struct Big : Ball { int z; };

int main(void) {
    for (int i = 0; i < 9; i++) RESULT(i) = 0;

    /* 1: the prototype's default, and one given */
    RESULT(0) = (draw(3, 4) == 341 && draw(3, 4, RED) == 342) ? 1 : 0;

    /* 2: several defaults; a call as a default, evaluated at each call */
    counter = 0;
    int m0 = mix(), m1 = mix(1), m2 = mix(1, 69991L), m3 = mix(1, 69991L, 50);
    RESULT(1) = (m0 == 5 + 10 + 1 && m1 == 1 + 10 + 2 && m2 == 1 + 1 + 3 && m3 == 52 && counter == 3) ? 2 : 0;

    /* 3: a string, a pointer and a global's value as defaults */
    level = 4;
    int t0 = text();
    level = 7;
    int t1 = text("ab");
    RESULT(2) = (t0 == 54 && t1 == 27) ? 3 : 0;

    /* 4: methods through . and -> */
    struct Ball b;
    b.x = 100;
    struct Ball *bp = &b;
    RESULT(3) = (b.move() == 123 && bp->move(1) == 113 && b.move(0, 0) == 100) ? 4 : 0;

    /* 5: a base struct's method on a derived object; a static method */
    struct Big g;
    g.x = 1;
    RESULT(4) = (g.move() == 24 && Ball::scale(5) == 15 && Ball::scale(5, 2) == 10) ? 5 : 0;

    /* 6: through a function pointer every argument is passed */
    int (*fp)(int, int, char) = draw;
    RESULT(5) = (fp(1, 2, 3) == 123) ? 6 : 0;

    /* 7: a default added by a later declaration */
    RESULT(6) = (later(2) == 29 && later(2, 1) == 21) ? 7 : 0;

    /* 8: defaults in an argument of another call, and in a condition */
    int nested = draw(draw(0, 0, 1), 0);
    RESULT(7) = (nested == 101 && (draw(0, 0) ? 1 : 0)) ? 8 : 0;

    RESULT(8) = 0xAA;
    return 0;
}
