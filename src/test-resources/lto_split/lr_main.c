/* lto_split/lr_main.c — loads of x[3] after a store through a pointer to x
 * and after bump_x, inlined from lr_lib.c, changed it: the IR passes run
 * again at link time saw the loads as @_x+6 and the stores as into _x, and
 * reused the first load (#1095, test_load_reuse split).
 * Results at $C0C0: [0] the three values  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
unsigned int x[4] = { 100, 200, 300, 400 };
void bump_x(unsigned char k);
int main(void) {
    unsigned int a, b, c, *q = x;
    a = x[3];
    q[3] = 33;
    b = x[3];
    bump_x(3);
    c = x[3];
    OUT[0] = a == 400 && b == 33 && c == 1033;
    OUT[1] = 0xAA;
    return 0;
}
