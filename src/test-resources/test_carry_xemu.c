// Test: __carry (#770): a bool function whose result is the carry flag.
// Its returns (a constant, a compare, a call of another __carry function, a
// value in a variable; with a stack frame, whose epilogue keeps it in A to
// the end) and its callers (a branch on it, !f(), &&, its value stored, a
// __carry function returning another's result) agree on it.
//
// Expected at $C0C0: 01 x 23, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char g = 7;
volatile unsigned char vz;

__carry bool yes(void) { return 1; }
__carry bool no(void) { return 0; }
__carry bool atLeast5(unsigned char a) { return a >= 5; }
__carry bool below3(unsigned char a) { return a < 3; }
__carry bool isG(unsigned char a) { return a == g; }
__carry bool notG(unsigned char a) { return a != g; }
__carry bool over9(unsigned char a) { return a > 9; }
__carry bool odd(unsigned char a) { return a & 1; }
__carry bool fromVar(void) { bool b = vz; return b; }
__attribute__((noinline)) __carry bool far5(unsigned char a) { return a >= 5; }
__carry bool fwd(unsigned char a) { return far5(a); }
__carry bool pick(unsigned char a) { if (a & 1) return 0; return a > 9; }
__carry bool wide(unsigned int w) { return w >= 1000; }
// a stack frame (recursion): its epilogue adds, the result stays in A to its rts
__carry bool rec(unsigned char a) {
    unsigned char t[3];
    t[0] = a; t[1] = a + 1; t[2] = a + 2;
    if (a == 0) return t[2] == 2;
    return rec(a - 1) && t[1] > 1;
}
// declared first, defined after its use
__carry bool later(unsigned char a);
// hand-written: its assembly leaves the result in the carry, as a ROM routine's
__naked __carry bool gAtLeast7(void) { asm("lda _g"); asm("cmp #7"); asm("rts"); }

unsigned char asValue(unsigned char a) { return far5(a); }

void main() {
    unsigned char i = 0;
    RESULT(i++) = yes() ? 1 : 0;
    RESULT(i++) = no() ? 0 : 1;
    RESULT(i++) = atLeast5(5) && !atLeast5(4);
    RESULT(i++) = below3(2) && !below3(3);
    RESULT(i++) = isG(7) && !isG(8);
    RESULT(i++) = notG(8) && !notG(7);
    RESULT(i++) = over9(10) && !over9(9);
    RESULT(i++) = odd(3) && !odd(4);
    vz = 1;
    RESULT(i++) = fromVar() ? 1 : 0;
    vz = 0;
    RESULT(i++) = fromVar() ? 0 : 1;
    RESULT(i++) = fwd(200) && !fwd(0);
    RESULT(i++) = pick(12) && !pick(13) && !pick(8);
    RESULT(i++) = wide(1000) && !wide(999);
    RESULT(i++) = rec(4) ? 1 : 0;
    RESULT(i++) = asValue(9) == 1 && asValue(1) == 0;
    {
        bool b = far5(6);
        RESULT(i++) = b == 1;
        b = far5(2);
        RESULT(i++) = b == 0;
    }
    {
        unsigned char n = 0, k;
        for (k = 0; k < 10; k++) if (far5(k)) n++;
        RESULT(i++) = n == 5;
    }
    {
        unsigned char k = 0, n = 0;
        do { k++; n++; } while (!far5(k));
        while (far5(k)) { k--; n++; }
        RESULT(i++) = k == 4 && n == 6;
    }
    RESULT(i++) = later(1) && !later(2);
    RESULT(i++) = gAtLeast7() ? 1 : 0;
    g = 6;
    RESULT(i++) = gAtLeast7() ? 0 : 1;
    // the carry as the caller left it does not leak into the result
    __flags.Carry = 1;
    RESULT(i++) = no() ? 0 : 1;
    RESULT(i) = 0xAA;
}

__carry bool later(unsigned char a) { return a == 1; }
