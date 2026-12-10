/* test_fnptr_deref_xemu.c — a call through a dereferenced function
 * pointer that is an array element or a struct member: *t[i] designates
 * the function t[i] points to, so (*t[i])() == t[i]() (it was read through
 * as if t[i] pointed to a pointer: the program jumped to the function's
 * first bytes taken as an address; found by #1095, GCC's bcp-1 split one
 * function per file). (*t)() calls t[0]; (**fp)() == fp().
 *
 * Results at $C0C0 (01 = pass):
 *   [0] (*t[i])()      [1] (*t[0])()      [2] (**t)() and (*t)()
 *   [3] (*s.f)() and (*p->f)()  [4] (*t2[i][j])(), (*t2[i])() (t2[i][0])
 *   [5] (**fp)(), (***fp)(), (**f)()       [6] arguments through (*t[i])(x)
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

int f0(void) { return 10; }
int f1(void) { return 11; }
int f2(void) { return 12; }
int add1(int x) { return x + 1; }
int add2(int x) { return x + 2; }

int (*t[])(void) = { f0, f1, f2 };
int (* volatile vt[3])(void) = { f0, f1, f2 };
int (*t2[2][2])(void) = { { f0, f1 }, { f2, f0 } };
int (*ta[2])(int) = { add1, add2 };
struct S { char tag; int (*f)(void); } s = { 1, f2 }, *p = &s;
int (*fp)(void) = f1;
volatile int i = 1, j = 1;

int main(void) {
    OUT[0] = (*t[i])() == 11 && (*vt[i + 1])() == 12;
    OUT[1] = (*t[0])() == 10 && (*vt[0])() == 10;
    OUT[2] = (**t)() == 10 && (*t)() == 10;
    OUT[3] = (*s.f)() == 12 && (*p->f)() == 12;
    OUT[4] = (*t2[i][j])() == 10 && (*t2[i])() == 12 && (*t2[0][j])() == 11;
    OUT[5] = (**fp)() == 11 && (***fp)() == 11 && (**f2)() == 12;
    OUT[6] = (*ta[i])(40) == 42 && (*ta[0])(40) == 41;
    OUT[7] = 0xAA;
    return 0;
}
