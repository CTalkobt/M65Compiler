/* test_const_arg_spec_xemu.c — a static function's constant arguments (#823)
 *
 * When every call of a static function passes the same constant for a
 * parameter (an integer, a global's address), cc45 compiles its body with
 * the parameter as that constant (-fconst-args). The values are what
 * matter: a constant pointer parameter and integer parameters (p8 of the
 * issue, Dhrystone's Proc_8), a parameter one call passes another value
 * for, a function whose address is taken, a parameter the body assigns, one
 * whose address it takes, a recursive function, and a non-static function
 * (noinline: a function inlined everywhere is gone before the pass).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

signed int A1[50];
signed int A2[50][50];

static void p8(signed int *a, signed int (*b)[50], signed int v, signed int w) {
    signed int l = v + 5;
    a[l] = w;
    a[l + 1] = a[l];
    a[l + 30] = l;
    b[l][l] = l;
    b[l + 20][l] = a[l];
}

/* the second parameter differs between the calls: only the first is constant */
static __attribute__((noinline)) signed int scale(signed int k, signed int x) { return k * x + k; }

/* address taken: called through a pointer too, with other values */
static __attribute__((noinline)) signed int twice(signed int x) { return x + x; }
signed int (*volatile tp)(signed int) = twice;

/* the body assigns the parameter / takes its address */
static __attribute__((noinline)) signed int bump(signed int x) { x += 4; return x; }
static __attribute__((noinline)) void setp(signed int *q, signed int v) { *q = v; }
static __attribute__((noinline)) signed int viaaddr(signed int x) { setp(&x, x + 1); return x; }

/* recursive, the same constant in every call from outside and its own
 * calls passing other values */
static __attribute__((noinline)) unsigned int fact(unsigned char n) { return n <= 1 ? 1 : n * fact(n - 1); }

/* not static: other files may call it with anything */
signed int addk(signed int k, signed int x) { return k + x; }

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    p8(A1, A2, 3, 7);
    RESULT(0) = (A1[8] == 7 && A1[9] == 7 && A1[38] == 8 && A2[8][8] == 8 && A2[28][8] == 7) ? 1 : 0;

    RESULT(1) = (scale(3, 4) == 15 && scale(3, -2) == -3) ? 2 : 0;

    RESULT(2) = (twice(21) == 42 && tp(5) == 10) ? 3 : 0;

    RESULT(3) = (bump(1) == 5 && bump(1) == 5) ? 4 : 0;

    RESULT(4) = viaaddr(9) == 10 ? 5 : 0;

    RESULT(5) = (fact(5) == 120 && fact(5) == 120) ? 6 : 0;

    RESULT(6) = (addk(2, 40) == 42 && addk(2, 3) == 5) ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
