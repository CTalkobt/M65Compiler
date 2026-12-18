// Test: __assume(e) (#768): the code compiled with a fact does what the same
// code without it does, for every value the fact allows: a 16-bit index
// read as a byte (base,y), a byte index, a shift and an add that fit a
// byte, a compare of sums whose high bytes are known 0, a 32-bit value read
// in 16 bits, loops whose count comes from a fact (in budgets), a fact
// ended by a write, and facts on both sides of a branch.
//
// Expected at $C000: 01 01 01 01 01 01 01 01 01 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned int big[1000];
unsigned char buf[64];
volatile unsigned char sink;

unsigned int idx16(unsigned int k) { __assume(k < 100); return big[k]; }
unsigned int idx16_ref(unsigned int k) { return big[k]; }

unsigned int idx8(unsigned char k) { __assume(k < 120); return big[k]; }
unsigned int idx8_ref(unsigned char k) { return big[k]; }

unsigned int scale(unsigned char i) { __assume(i < 40); return i * 4 + 3; }
unsigned int scale_ref(unsigned char i) { return i * 4 + 3; }

unsigned char lowsum(unsigned int a, unsigned int b) { __assume(a < 100 && b < 100); return a + b < 150; }
unsigned char lowsum_ref(unsigned int a, unsigned int b) { return a + b < 150; }

unsigned long wide(unsigned long x) { __assume(x <= 60000); return x + x / 3; }
unsigned long wide_ref(unsigned long x) { return x + x / 3; }

// (the counts through a global: a budgeted function with parameters is not
// checked with -fno-zpcall, whose parameter copy loops it cannot count)
unsigned char count;

__budget(cycles = 20000) unsigned int fill(void) {
    unsigned int s = 0;
    unsigned char n = count;
    __assume(n <= 40);
    for (unsigned char i = 0; i < n; i++) { buf[i] = i; s += i; }
    return s;
}

__budget(cycles = 20000) unsigned char countdown(void) {
    unsigned char c = 0, n = count;
    __assume(n <= 40);
    while (n--) { c++; buf[n] = c; }
    return c;
}

// the fact ends at the write: k is read in full after it
unsigned int rewritten(unsigned int k) {
    __assume(k < 10);
    unsigned int a = big[k];
    k = k * 50;
    return a + big[k];
}

// each branch its own fact; after the join: the wider of the two
unsigned int joined(unsigned int k, unsigned char c) {
    if (c) __assume(k < 20); else __assume(k < 200);
    return big[k] + (k << 1);
}
unsigned int joined_ref(unsigned int k) { return big[k] + (k << 1); }

int main(void) {
    unsigned int k;
    unsigned char ok;
    for (k = 0; k < 1000; k++) big[k] = k * 7 + 1;

    ok = 1;
    for (k = 0; k < 100; k++) ok &= idx16(k) == idx16_ref(k);
    RESULT(0) = ok;

    ok = 1;
    for (k = 0; k < 120; k++) ok &= idx8((unsigned char)k) == idx8_ref((unsigned char)k);
    RESULT(1) = ok;

    ok = 1;
    for (k = 0; k < 40; k++) ok &= scale((unsigned char)k) == scale_ref((unsigned char)k);
    RESULT(2) = ok;

    ok = 1;
    for (unsigned int a = 0; a < 100; a += 3)
        for (unsigned int b = 0; b < 100; b += 7) ok &= lowsum(a, b) == lowsum_ref(a, b);
    RESULT(3) = ok;

    ok = 1;
    for (unsigned long x = 0; x <= 60000ul; x += 997) ok &= wide(x) == wide_ref(x);
    ok &= wide(60000ul) == wide_ref(60000ul);
    RESULT(4) = ok;

    ok = 1;
    count = 0;  ok &= fill() == 0;
    count = 1;  ok &= fill() == 0;
    count = 10; ok &= fill() == 45;
    count = 40; ok &= fill() == 780 && buf[39] == 39;
    RESULT(5) = ok;

    ok = 1;
    count = 0;  ok &= countdown() == 0;
    count = 7;  ok &= countdown() == 7 && buf[0] == 7;
    count = 40; ok &= countdown() == 40 && buf[0] == 40 && buf[39] == 1;
    RESULT(6) = ok;

    ok = rewritten(0) == big[0] + big[0] && rewritten(3) == big[3] + big[150] && rewritten(9) == big[9] + big[450];
    RESULT(7) = ok;

    ok = 1;
    for (k = 0; k < 20; k++) ok &= joined(k, 1) == joined_ref(k);
    for (k = 0; k < 200; k += 3) ok &= joined(k, 0) == joined_ref(k);
    RESULT(8) = ok;

    RESULT(9) = 0xAA;
    return 0;
}
