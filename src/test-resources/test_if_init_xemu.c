/* test_if_init_xemu.c — if and switch with an initializer (#805)
 *
 * if (init; cond) and switch (init; value), the initializer a declaration
 * (one or several names, a typedef'd type) or an expression; the C++ form
 * if (T x = e), x the condition; else-if chains; the name in scope in both
 * branches and gone after (a variable of the same name outside unchanged);
 * the initializer run once, before the condition.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

typedef signed int sint;
unsigned char calls;
signed int g;

static __attribute__((noinline)) signed int f(signed int v) { calls++; return v; }

static __attribute__((noinline)) unsigned char pick(signed int v) {
    if (sint x = f(v); x > 2) return 1;
    else if (x < 0) return 2;
    else return x == 0 ? 3 : 4;
}

static __attribute__((noinline)) unsigned char sw(signed int v) {
    switch (signed int c = f(v) * 2; c) {
    case 2: return 10;
    case 4: return 20;
    default: return (unsigned char)c;
    }
}

static __attribute__((noinline)) unsigned char cpp(signed int v) {
    if (signed int y = f(v)) return (unsigned char)y;
    else return 99;
}

int main(void) {
    unsigned char i;
    signed int x = 77;
    for (i = 0; i < 10; i++) RESULT(i) = 0;

    calls = 0;
    RESULT(0) = (pick(5) == 1 && pick(-1) == 2 && pick(0) == 3 && pick(1) == 4 && calls == 4) ? 1 : 0;

    calls = 0;
    RESULT(1) = (sw(1) == 10 && sw(2) == 20 && sw(3) == 6 && calls == 3) ? 2 : 0;

    calls = 0;
    RESULT(2) = (cpp(7) == 7 && cpp(0) == 99 && calls == 2) ? 3 : 0;

    /* the initializer's x hides main's, which is unchanged after */
    if (signed int x = 5; x == 5) x = 6;
    RESULT(3) = x == 77 ? 4 : 0;

    /* an expression as the initializer */
    if (g = 40; g > 30) g++;
    RESULT(4) = g == 41 ? 5 : 0;

    /* several names */
    if (unsigned char a = 3, b = 4; a + b == 7) RESULT(5) = 6;

    /* in both branches */
    if (signed int z = -2; z > 0) RESULT(6) = 0; else RESULT(6) = z == -2 ? 7 : 0;

    /* a switch on an expression initializer, a struct declared there */
    switch (struct { unsigned char k; } s = {3}; s.k) {
    case 3: RESULT(7) = 8; break;
    default: break;
    }

    /* in a loop: a fresh x each time */
    {
        unsigned char n = 0;
        for (i = 0; i < 3; i++)
            if (unsigned char t = i * 2; t >= 2) n += t;
        RESULT(8) = n == 6 ? 9 : 0;
    }

    RESULT(9) = 0xAA;
    return 0;
}
