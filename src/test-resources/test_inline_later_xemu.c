/* test_inline_later_xemu.c — functions defined after their callers (#822)
 *
 * cc45 builds a function defined after a function that calls it first (only
 * function declarations between), so it can be inlined like one defined
 * before. The values are what matter: a callee defined after its caller, a
 * chain a -> b -> c defined in reverse order, a callee with a static local
 * (one variable, however many copies inline), a #pragma weak callee (not
 * inlined, still called), mutual recursion (not inlined), and a callee after
 * a global between (built in order, as before).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

void Proc_7(int x, int y, int *r);
int la(int v);
int lb(int v);
int lc(int v);
unsigned char counted(void);
int weakf(int v);
int isEven(unsigned char n);
int isOdd(unsigned char n);
int afterGlobal(int v);

int g7;

static void call7(void) { Proc_7(2, 3, &g7); }
static int chain(int v) { return la(v); }
static unsigned char count3(void) { counted(); counted(); return counted(); }

void Proc_7(int x, int y, int *r) { int t = x + 2; *r = y + t; }
int la(int v) { return lb(v) + 1; }
int lb(int v) { return lc(v) * 2; }
int lc(int v) { return v + 3; }
unsigned char counted(void) { static unsigned char n; return ++n; }

#pragma weak weakf
int weakf(int v) { return v * 3; }
static int callWeak(int v) { return weakf(v); }

int isEven(unsigned char n) { return n == 0 ? 1 : isOdd(n - 1); }
int isOdd(unsigned char n) { return n == 0 ? 0 : isEven(n - 1); }

static int callAfterGlobal(void) { return afterGlobal(2); }
int gBetween = 40;   /* between the caller and the callee: built in order */
int afterGlobal(int v) { return gBetween + v; }

int main(void) {
    unsigned char i;
    for (i = 0; i < 7; i++) RESULT(i) = 0;

    call7();
    RESULT(0) = g7 == 7 ? 1 : 0;

    RESULT(1) = (chain(1) == 9 && chain(10) == 27) ? 2 : 0;   /* (v + 3) * 2 + 1 */

    RESULT(2) = (count3() == 3 && count3() == 6 && counted() == 7) ? 3 : 0;

    RESULT(3) = callWeak(5) == 15 ? 4 : 0;

    RESULT(4) = (isEven(10) == 1 && isOdd(7) == 1 && isEven(3) == 0) ? 5 : 0;

    RESULT(5) = callAfterGlobal() == 42 ? 6 : 0;

    RESULT(6) = 0xAA;
    return 0;
}
