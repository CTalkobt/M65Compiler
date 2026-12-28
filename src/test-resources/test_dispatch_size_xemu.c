/* test_dispatch_size_xemu.c — dispatch's size: inline asm of only sei / cli
 * (and the like) leaves a function's parameters in the parameter block; a
 * long variable's bytes read where it is kept ((u8)(x >> 8) as lda x+1); a
 * call through a pointer has its jsr set before the arguments are copied;
 * a long set to a constant byte by byte; abs,y of a table not taken as
 * reading the base page (the pool's dead stores around it removed)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a parameter read after sei / cli (no entry thunk copy)
 *   +1 the four bytes of a long parameter and of a long local
 *   +2 calls through a table of pointers, the arguments the loop's values
 *   +3 a call through a pointer parameter (kept in the parameter block)
 *   +4 longs set to constants (0, $12345678, $FFFFFFFF), then summed
 *   +5 a signed long's bytes ((u8)(x >> 24) of a negative)
 *   +6 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned int (*op_t)(unsigned int, unsigned int);

volatile unsigned int seed = 7;
volatile unsigned char sink[8];

static unsigned int guarded(unsigned int a, unsigned int b) {
    unsigned int r;
    __asm__("sei");
    r = a * 3u + b;
    __asm__("cli");
    __asm__("clc\n sec");
    return r + a;
}

static void bytes_of(unsigned long p) {
    unsigned long q = p ^ 0x0F0F0F0FUL;
    sink[0] = (unsigned char)p; sink[1] = (unsigned char)(p >> 8);
    sink[2] = (unsigned char)(p >> 16); sink[3] = (unsigned char)(p >> 24);
    sink[4] = (unsigned char)q; sink[5] = (unsigned char)(q >> 8);
    sink[6] = (unsigned char)(q >> 16); sink[7] = (unsigned char)(q >> 24);
}

unsigned int op_add(unsigned int a, unsigned int b) { return a + b; }
unsigned int op_xor(unsigned int a, unsigned int b) { return a ^ b; }
unsigned int op_sub(unsigned int a, unsigned int b) { return a - b; }
unsigned int op_mul(unsigned int a, unsigned int b) { return a * (b & 7); }
op_t ops[4] = { op_add, op_xor, op_sub, op_mul };

static unsigned int apply(op_t f, unsigned int a, unsigned int b) { return f(b, a) + 1; }

int main(void) {
    unsigned int i, v, s = seed;
    unsigned long l1, l2, l3, tot;
    signed long neg;
    unsigned char ok;

    /* a = 7, b = 5: 7 * 3 + 5 + 7 = 33 */
    OUT[0] = guarded(s, 5) == 33;

    bytes_of(0x12345678UL + s);   /* 0x1234567F */
    ok = sink[0] == 0x7F && sink[1] == 0x56 && sink[2] == 0x34 && sink[3] == 0x12;
    ok = ok && sink[4] == 0x70 && sink[5] == 0x59 && sink[6] == 0x3B && sink[7] == 0x1D;
    OUT[1] = ok;

    /* v = ops[i & 3](v, i), as dispatch's; the same computed directly */
    v = s;
    for (i = 0; i < 100; i++) v = ops[i & 3](v, i);
    {
        unsigned int w = s, j;
        for (j = 0; j < 100; j++) {
            switch (j & 3) {
                case 0: w = w + j; break;
                case 1: w = w ^ j; break;
                case 2: w = w - j; break;
                default: w = w * (j & 7); break;
            }
        }
        OUT[2] = v == w;
    }

    /* apply(f, a, b) = f(b, a) + 1: op_sub(9, 4) + 1 = 6 */
    OUT[3] = apply(op_sub, 4, 9) == 6 && apply(op_add, s, 1) == 9;

    l1 = 0; l2 = 0x12345678UL; l3 = 0xFFFFFFFFUL;
    tot = l1 + l2 + l3 + s;   /* 0x12345678 - 1 + 7 */
    OUT[4] = tot == 0x1234567EUL && l1 == 0 && (unsigned char)(l3 >> 16) == 0xFF;

    neg = -2L - (signed long)s;   /* -9: $FFFFFFF7 */
    OUT[5] = (unsigned char)(neg >> 24) == 0xFF && (unsigned char)neg == 0xF7 &&
             (unsigned char)(neg >> 8) == 0xFF;

    OUT[6] = 0xAA;
    return 0;
}
