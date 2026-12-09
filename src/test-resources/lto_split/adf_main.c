/* lto_split/adf_main.c — &f of a function only declared here (and &sq of a
 * static one): f is noted, an extern (it was _f with no .extern: the object
 * did not assemble; #1095, GCC's 921208-1 split).
 * Results at $C0C0: [0] the calls' results  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
int f(int x);
int Int(int (*g)(int), int a);
static int sq(int x) { return x * x; }
int main(void) {
    int (*q)(int) = &sq;
    OUT[0] = Int(&f, 2) == 4 && q(3) == 9 && (&sq)(2) == 4 && Int(&sq, 5) == 25;
    OUT[1] = 0xAA;
    return 0;
}
