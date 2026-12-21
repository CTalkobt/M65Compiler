// Test: __inline_var (#776, step 3): the variables asked for kept in their
// instructions' operands whatever -finline-vars says (built with -Os and
// -fno-inline-vars too, where nothing else is): a pointer parameter in the
// accesses' addresses, a byte parameter and a byte local in immediates, and
// a function holding both kinds.
//
// Expected at $C0C0: 01 x 7, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char buf[32], out[32];

void copy(const unsigned char *__inline_var s, unsigned char *__inline_var d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = s[i];
}
unsigned char count(unsigned char __inline_var n) {
    unsigned char i, c = 0;
    for (i = 0; i < n; i++) c += 3;
    return c;
}
void addk(unsigned char *d, unsigned char n, unsigned char __inline_var k) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = d[i] + k;
}
// a local byte set before the loop, then only read in it
unsigned char hits(const unsigned char *s, unsigned char n) {
    unsigned char i, c = 0;
    unsigned char __inline_var want = s[0] + 2;
    for (i = 0; i < n; i++) if (s[i] == want) c++;
    return c;
}
// an inner bound asked for: stored again at each entry
unsigned int tri(unsigned char n) {
    unsigned char r, k;
    unsigned char __inline_var lim;
    unsigned int t = 0;
    for (r = 0; r < n; r++) {
        lim = r;
        for (k = 0; k < lim; k++) t++;
    }
    return t;
}

void main(void) {
    unsigned char i;
    for (i = 0; i < 32; i++) buf[i] = i;

    copy(buf, out, 32);
    RESULT(0) = out[0] == 0 && out[31] == 31;
    copy(buf + 4, out, 3);
    RESULT(1) = out[0] == 4 && out[2] == 6 && out[3] == 3;
    RESULT(2) = count(7) == 21 && count(0) == 0;
    addk(out, 4, 10);
    RESULT(3) = out[0] == 14 && out[3] == 13 && out[4] == 4;
    for (i = 0; i < 16; i++) out[i] = i & 3;
    RESULT(4) = hits(out, 16) == 4;
    out[0] = 1;
    RESULT(5) = hits(out, 16) == 4;
    RESULT(6) = tri(6) == 15 && tri(1) == 0;
    RESULT(7) = 0xAA;
}
