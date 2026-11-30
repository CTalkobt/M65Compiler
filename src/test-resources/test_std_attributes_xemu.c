/* test_std_attributes_xemu.c — [[attribute]] syntax (#803)
 *
 * Standard attributes in the places C23 puts them, each doing what its
 * __attribute__ form does: before a declaration (function, variable, struct
 * member, parameter), after a declarator's name, [[fallthrough]] as a
 * statement, gnu:: and cc45:: names, several in one list, [[noreturn]] on a
 * function the program leaves through, [[unsequenced]] / [[reproducible]].
 * (The warnings nodiscard / deprecated give are checked in test_compiler.sh.)
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 AA
 */

#include <setjmp.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

[[nodiscard]] static int twice(int v) { return v * 2; }
[[gnu::noinline]] static int inc(int v) { return v + 1; }
[[cc45::noinline, maybe_unused]] static int keep(int v) { return v + 2; }
[[unsequenced]] static int sq(int v) { return v * v; }
[[reproducible]] static int pl(int v) { return v + 3; }
[[deprecated("old")]] int legacy = 5;

struct S { [[maybe_unused]] unsigned char a; unsigned int b [[maybe_unused]]; };

static jmp_buf jb;
[[noreturn]] static void leave(void) { longjmp(jb, 7); }

static int sum([[maybe_unused]] int unused, int x) { return x; }

static unsigned char fall(unsigned char k) {
    unsigned char r = 0;
    switch (k) {
    case 1: r += 1;
        [[fallthrough]];
    case 2: r += 2;
        break;
    default: r = 9;
    }
    return r;
}

int main(void) {
    unsigned char i;
    int v [[maybe_unused]] = 4;
    for (i = 0; i < 9; i++) RESULT(i) = 0;

    RESULT(0) = twice(21) == 42 ? 1 : 0;
    RESULT(1) = (inc(1) == 2 && keep(1) == 3) ? 2 : 0;
    RESULT(2) = (sq(5) == 25 && pl(1) == 4) ? 3 : 0;
    RESULT(3) = legacy == 5 ? 4 : 0;
    {
        struct S s = {9, 300};
        RESULT(4) = (sizeof(struct S) == 3 && s.a == 9 && s.b == 300) ? 5 : 0;
    }
    RESULT(5) = (sum(1, 6) == 6 && v == 4) ? 6 : 0;
    RESULT(6) = (fall(1) == 3 && fall(2) == 2 && fall(5) == 9) ? 7 : 0;
    {
        int r = setjmp(jb);
        if (r == 0) leave();
        RESULT(7) = r == 7 ? 8 : 0;
    }

    RESULT(8) = 0xAA;
    return 0;
}
