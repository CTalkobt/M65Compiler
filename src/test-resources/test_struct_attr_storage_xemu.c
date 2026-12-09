/* test_struct_attr_storage_xemu.c — a struct or union definition with an
 * attribute after its keyword, declaring variables, after a storage class
 * or qualifier: extern / static / const struct __attribute__((packed)) S
 * { ... } v; was taken for a function's declaration ("Expected return
 * type"; #1095, GCC's pr57344-1 split one function per file).
 *
 * Results at $C0C0 (01 = pass):
 *   [0] extern then defined   [1] static   [2] const, initialized
 *   [3] union                 [4] sizes    [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

extern struct __attribute__((packed)) S { int a : 11; int b : 5; char c; } s[2];
struct S s[2];
static struct __attribute__((packed)) T { char x; long y; } t = { 3, 70000L };
const struct __attribute__((packed)) C { char k; int v; } c[2] = { { 1, 300 }, { 2, 400 } };
static union __attribute__((packed)) U { long l; char b[4]; } u;

int main(void) {
    s[1].a = 1000; s[1].b = 17; s[1].c = 'q';
    OUT[0] = s[1].a == 1000 && s[1].b == 17 && s[1].c == 'q';
    OUT[1] = t.x == 3 && t.y == 70000L;
    OUT[2] = c[1].k == 2 && c[1].v == 400 && c[0].v == 300;
    u.l = 0x04030201L;
    OUT[3] = u.b[0] == 1 && u.b[3] == 4;
    OUT[4] = sizeof(struct S) == 3 && sizeof(struct T) == 5 && sizeof c == 6 && sizeof u == 4;
    OUT[5] = 0xAA;
    return 0;
}
