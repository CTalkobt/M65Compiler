// Test: a budget's code as its limit prefers (#1166): bytes = n only as -Os
// (multiplies as calls), cycles = n only as -O2 (inline multiplies, loops
// rotated), the function's or a block's, nested both ways; each still
// computes what the same code with no budget does.
//
// Expected at $C000: 01 01 01 01 01 01 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned int a[8], b[8];
unsigned long la[8];

__budget(bytes = 400) unsigned int dot_small(void) {
    unsigned int r = 0;
    for (unsigned char i = 0; i < 8; i++) r += a[i] * b[i];
    return r;
}

__budget(cycles = 6000) unsigned int dot_fast(void) {
    unsigned int r = 0;
    for (unsigned char i = 0; i < 8; i++) r += a[i] * b[i];
    return r;
}

unsigned int dot_plain(void) {
    unsigned int r = 0;
    for (unsigned char i = 0; i < 8; i++) r += a[i] * b[i];
    return r;
}

// a cycles block, then the same loop outside it
unsigned int dot_block(void) {
    unsigned int r = 0, s = 0;
    unsigned char n = 8;
    __budget(cycles = 6000) {
        while (n) { n--; r += a[n] * b[n]; }
    }
    for (unsigned char i = 0; i < 8; i++) s += a[i] * b[i];
    return r == s ? r : 0;
}

// a bytes block in a cycles function, and the 32-bit products
__budget(cycles = 20000) unsigned long nested(void) {
    unsigned long r = 0;
    unsigned char n = 8;
    __budget(bytes = 400) {
        while (n) { n--; r += la[n] * b[n]; }
    }
    for (unsigned char i = 0; i < 8; i++) r += la[i] * a[i];
    return r;
}

unsigned long nested_plain(void) {
    unsigned long r = 0;
    for (unsigned char i = 0; i < 8; i++) r += la[i] * b[i];
    for (unsigned char i = 0; i < 8; i++) r += la[i] * a[i];
    return r;
}

int main(void) {
    for (unsigned char i = 0; i < 8; i++) {
        a[i] = 3u + i * 257u;
        b[i] = 1000u - i * 77u;
        la[i] = 70000ul + i * 12345ul;
    }
    unsigned int want = dot_plain();
    RESULT(0) = dot_small() == want;
    RESULT(1) = dot_fast() == want;
    RESULT(2) = dot_block() == want;
    RESULT(3) = nested() == nested_plain();
    // (the values themselves: not 0, so no multiply was lost)
    RESULT(4) = want != 0 && nested_plain() != 0;
    // and again, the arrays changed
    for (unsigned char i = 0; i < 8; i++) { a[i] = 65535u - i; b[i] = i + 2; }
    RESULT(5) = dot_small() == dot_plain() && dot_fast() == dot_plain() && dot_block() == dot_plain();
    RESULT(6) = 0xAA;
    return 0;
}
