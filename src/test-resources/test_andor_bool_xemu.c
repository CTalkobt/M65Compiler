#pragma cc45 no_zp_save
/* test_andor_bool_xemu.c - && / || used as values whose last operand is a
 * _Bool already (#932): that operand is copied into the result on the path
 * that reaches it, instead of branched on to 1 / 0
 *
 * Expected at $C0C0: 01 x 20, AA
 */
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;

volatile u8 zero = 0, one = 1, five = 5;
volatile _Bool bt = 1, bf = 0;
_Bool arr[3] = {0, 1, 0};
struct S { u8 n; _Bool ok; } s = {7, 1};

_Bool is_odd(u8 v) { return v & 1; }   /* made 0/1 at the return */
_Bool is_big(u8 v) { return v > 4; }
_Bool (*pf)(u8) = is_odd;

static u8 and_b(u8 a, _Bool b) { return a && b; }
static u8 or_b(u8 a, _Bool b) { return a || b; }
static u8 calls;
static _Bool counted(_Bool v) { calls++; return v; }

static u8 ok;
static void check(u8 i, u8 got, u8 want) { R(i) = got == want ? 1 : 0x80 | got; }

void main(void) {
    u8 v;
    _Bool b;
    check(0, five && bt, 1);          /* a _Bool variable last */
    check(1, five && bf, 0);
    check(2, zero && bt, 0);          /* short-circuited: the constant 0 */
    check(3, zero || bt, 1);
    check(4, zero || bf, 0);
    check(5, one || bf, 1);           /* short-circuited: the constant 1 */
    check(6, five && is_odd(five), 1);    /* a _Bool function last */
    check(7, five && is_odd(4), 0);
    check(8, zero || is_big(five), 1);
    check(9, five && pf(3), 1);       /* through a function pointer */
    check(10, five && arr[1] && s.ok, 1); /* an element, a member, a chain */
    check(11, one && arr[2], 0);
    check(12, and_b(5, 1) + and_b(5, 0) * 2 + and_b(0, 1) * 4, 1);
    check(13, or_b(0, 1) + or_b(0, 0) * 2 + or_b(3, 0) * 4, 5);
    v = (five && bt) + (zero || bt) + (five && bf);   /* in arithmetic */
    check(14, v, 2);
    b = five && bt;                    /* into a _Bool */
    check(15, b, 1);
    calls = 0;                         /* the last operand evaluated only when reached */
    v = zero && counted(1);
    check(16, v + calls * 2, 0);
    v = one || counted(0);
    check(17, v + calls * 2, 1);
    v = one && counted(1);
    check(18, v + calls * 2, 3);
    check(19, !(five && bf), 1);       /* negated */
    R(20) = 0xAA;
}
