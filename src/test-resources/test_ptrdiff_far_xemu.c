/* test_ptrdiff_far_xemu.c — a pointer difference is the count of elements
 * whenever the count fits in a ptrdiff_t, even with the addresses 32768
 * bytes or more apart (#1238)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] int pointers $9000 bytes apart, both ways; long pointers
 *   [1] structs of 6 (2 x 3) and 3 bytes $9000 bytes apart, both ways
 *   [2] structs of 12 and 5 bytes, and rows of a 2-D array (8 bytes)
 *   [3] near differences stay right: small, negative, zero, char pointers
 *   [4] the difference used in an expression: divided, compared, widened
 *   [5] up to the ends of memory: $0002 .. $FFFE as ints, across $8000
 *   [6] constant pointers, folded at compile time or not: p + n and p - n
 *       step by elements, p - q counts them (int, long, char, struct)
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

typedef struct { unsigned char b[6]; } s6;
typedef struct { unsigned char b[3]; } s3;
typedef struct { unsigned char b[12]; } s12;
typedef struct { unsigned char b[5]; } s5;

volatile unsigned int lo = 0x1000, hi = 0xA000;
static signed int arr[10];
static s3 s3a[4];
static signed long w;

static unsigned char far_ints(void) {
    unsigned char ok = 1;
    signed int *ip = (signed int *)hi, *iq = (signed int *)lo;
    signed long *lp = (signed long *)hi, *lq = (signed long *)lo;
    unsigned int *up = (unsigned int *)hi, *uq = (unsigned int *)lo;
    ok &= ip - iq == 18432;
    ok &= iq - ip == -18432;
    ok &= lp - lq == 9216;
    ok &= lq - lp == -9216;
    ok &= up - uq == 18432;
    return ok;
}

static unsigned char far_structs(void) {
    unsigned char ok = 1;
    s6 *sp = (s6 *)hi, *sq = (s6 *)lo;
    s3 *tp = (s3 *)hi, *tq = (s3 *)lo;
    ok &= sp - sq == 6144;
    ok &= sq - sp == -6144;
    ok &= tp - tq == 12288;
    ok &= tq - tp == -12288;
    return ok;
}

static unsigned char far_others(void) {
    unsigned char ok = 1;
    s12 *a = (s12 *)hi, *b = (s12 *)lo;
    s5 *c = (s5 *)(hi + 1), *d = (s5 *)lo;     /* $9001 bytes = 5 x 7373 */
    unsigned char (*r)[8] = (unsigned char (*)[8])hi;
    unsigned char (*s)[8] = (unsigned char (*)[8])lo;
    ok &= a - b == 3072;
    ok &= b - a == -3072;
    ok &= c - d == 7373;
    ok &= d - c == -7373;
    ok &= r - s == 4608;
    ok &= s - r == -4608;
    return ok;
}

static unsigned char near_(unsigned char i) {
    unsigned char ok = 1;
    unsigned char *cp = (unsigned char *)hi, *cq = (unsigned char *)lo;
    ok &= &arr[i + 3] - &arr[i] == 3;
    ok &= &arr[i] - &arr[i + 3] == -3;
    ok &= &arr[i] - &arr[i] == 0;
    ok &= &s3a[3] - &s3a[i] == 2;
    ok &= &s3a[i] - &s3a[3] == -2;
    ok &= (cp - 20000) - cq == 16864;
    ok &= cq - (cp - 20000) == -16864;
    return ok;
}

static unsigned char used(void) {
    unsigned char ok = 1;
    signed int *ip = (signed int *)hi, *iq = (signed int *)lo;
    ok &= (ip - iq) / 2 == 9216;
    ok &= (iq - ip) / 2 == -9216;
    ok &= iq - ip < 0;
    ok &= ip - iq > 0;
    w = iq - ip;
    ok &= w == -18432L;
    return ok;
}

static unsigned char ends(void) {
    unsigned char ok = 1;
    signed int *top = (signed int *)0xFFFE, *bot = (signed int *)0x0002;
    ok &= top - bot == 32766;
    ok &= bot - top == -32766;
    ok &= (signed int *)0x8000 - (signed int *)0x7FFE == 1;
    ok &= (signed int *)0x7FFE - (signed int *)0x8000 == -1;
    return ok;
}

static unsigned char consts(void) {
    unsigned char ok = 1;
    ok &= (unsigned int)((signed int *)0x8000 + 1) == 0x8002;
    ok &= (unsigned int)(1 + (signed int *)0x8000) == 0x8002;
    ok &= (unsigned int)((signed long *)0x8000 - 1) == 0x7FFC;
    ok &= (unsigned int)((unsigned char *)0x8000 + 3) == 0x8003;
    ok &= (unsigned int)((s6 *)0x8000 + 2) == 0x800C;
    ok &= (signed long *)0x8000 - (signed long *)0x7FF0 == 4;
    ok &= (signed int *)0xA000 - (signed int *)0x1000 == 18432;
    ok &= (signed int *)0x1000 - (signed int *)0xA000 == -18432;
    ok &= (s6 *)0xA000 - (s6 *)0x1000 == 6144;
    ok &= (char *)0x8000 - (char *)0x7FFE == 2;
    return ok;
}

int main(void) {
    OUT[0] = far_ints();
    OUT[1] = far_structs();
    OUT[2] = far_others();
    OUT[3] = near_(1);
    OUT[4] = used();
    OUT[5] = ends();
    OUT[6] = consts();
    OUT[7] = 0xAA;
    return 0;
}
