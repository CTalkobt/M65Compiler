/* test_vla_struct_inline_xemu.c — a struct with run-time member sizes in a
 * function that is inlined (#1359)
 *
 * The member's dimension (char b[n]) was moved out of the AST the first time
 * the function was lowered; inlining lowers its body again, found no
 * dimension, and took the struct for a fixed one: sizeof gave 1 (GTE
 * 20041218-2). The sizes and offsets are taken where the struct is defined,
 * so a later n++ doesn't change them.
 * Each check writes 1 at $C0C0 + i (0 if wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 01 01 01 01 01 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

volatile int vn = 123, vm = 5;

static int size1(int n)
{
    struct s { char b[n]; } __attribute__((packed));
    n++;
    return sizeof(struct s);
}

/* two run-time members: the second's offset is the first's size */
static int offs2(int n, int m)
{
    struct t { char a[n]; int c; char b[m]; } __attribute__((packed));
    n += 10; m = 0;
    return (int)__builtin_offsetof(struct t, b) * 100 + (int)sizeof(struct t);
}

static int usize(int n)
{
    union u { char a[n]; long l; };
    n = 1;
    return sizeof(union u);
}

static int size2d(int n)
{
    struct w { int b[2][n]; } __attribute__((packed));
    --n;
    return sizeof(struct w);
}

int main(void)
{
    RESULT(0) = size1(vn) == 123;
    RESULT(1) = size1(vm) == 5;               /* inlined a second time */
    RESULT(2) = offs2(vm, 3) == 7 * 100 + 10;   /* b at 5 + 2; 5 + 2 + 3 */
    RESULT(3) = usize(vm) == 5 && usize(2) == 4;
    RESULT(4) = size2d(vm) == 2 * 2 * 5;
    RESULT(5) = size1(7) == 7;                /* a constant argument */
    RESULT(6) = 0xAA;
    return 0;
}
