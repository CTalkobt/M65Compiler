/* test_extern_def_xemu.c — a function defined with extern is a definition
 * (C11 6.2.2p5, 6.9.1; #832)
 *
 * extern int g(int a){...} used to lose its body: no code, the call to an
 * undefined _g. Each is called and through a pointer (its address, so the
 * body must exist even where a call is inlined): an extern definition, one
 * returning a pointer, a K&R one, and gnu89's extern inline followed by the
 * plain definition (the plain one is the function).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

extern int g(int a) { return a + 1; }
extern char *p(char *s) { return s + 1; }
extern int kr(a) int a; { return a * 2; }
extern inline int h(int a) { return a; }
int h(int a) { return a + 2; }
extern inline char *q(char *s) { return s; }
char *q(char *s) { return s + 2; }

int (*volatile gp)(int) = g;
int (*volatile hp)(int) = h;
char *(*volatile qp)(char *) = q;

char text[8] = "abcdef";

int main(void) {
    unsigned char i;
    for (i = 0; i < 7; i++) RESULT(i) = 0;
    RESULT(0) = (g(4) == 5) ? 1 : 0;
    RESULT(1) = (gp(9) == 10) ? 2 : 0;
    RESULT(2) = (*p(text) == 'b') ? 3 : 0;
    RESULT(3) = (kr(21) == 42) ? 4 : 0;
    RESULT(4) = (h(1) == 3 && hp(5) == 7) ? 5 : 0;
    RESULT(5) = (*q(text) == 'c' && *qp(text + 1) == 'd') ? 6 : 0;
    RESULT(6) = 0xAA;
    return 0;
}
