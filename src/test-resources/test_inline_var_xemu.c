// Test: __inline_var (#776, step 3): a local or parameter the source asks to
// be kept in the operands of the instructions that read it, where the
// optimizer would not choose it (-Os) or as it would (-O1, -O2): a byte in
// the immediates of a loop's reads (adc #k, cmp #n), a pointer in the
// address of each access (lda $nnnn,x). A parameter byte, a pointer
// parameter, a local set before its loop, the inner bound of a nested loop
// (stored again at each entry), the same function called with other values,
// and where it cannot be done (a warning; the code as without it): a
// recursive function, a function whose pragma turns it off, a byte the loop
// writes.
//
// Expected at $C0C0: 01 x 11, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char buf[64], out[64];

void addk(unsigned char *d, unsigned char n, __inline_var unsigned char k) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = d[i] + k;
}
void copy(const unsigned char *s, __inline_var unsigned char *d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = s[i];
}
// both: the bound and the pointer
void fill(__inline_var unsigned char *d, __inline_var unsigned char n, unsigned char v) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = v;
}
// a local set before its loop, then only read in it
unsigned char count(const unsigned char *s, unsigned char n) {
    __inline_var unsigned char m = s[0] + 1;
    unsigned char i, c = 0;
    for (i = 0; i < n; i++) if (s[i] == m) c++;
    return c;
}
// the inner bound: the outer counter, stored into the inner loop at each entry
unsigned int tri(unsigned char n) {
    __inline_var unsigned char r;
    unsigned char k;
    unsigned int t = 0;
    for (r = 0; r < n; r++)
        for (k = 0; k < r; k++) t++;
    return t;
}
// not possible: recursive (a stack frame), so as written
unsigned char deep(__inline_var unsigned char *d, unsigned char n) {
    unsigned char i;
    if (n == 0) return 0;
    for (i = 0; i < n; i++) d[i]++;
    return deep(d, n - 1) + 1;
}
// not possible: the loop writes it
unsigned char down(__inline_var unsigned char n) {
    unsigned char c = 0;
    while (n) { c += 2; n--; }
    return c;
}
#pragma cc45 optimize(no-inline-vars)
void subk(unsigned char *d, unsigned char n, __inline_var unsigned char k) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = d[i] - k;
}

void main(void) {
    unsigned char i;
    for (i = 0; i < 64; i++) buf[i] = i;

    addk(buf, 10, 7);
    RESULT(0) = buf[0] == 7 && buf[9] == 16 && buf[10] == 10;
    addk(buf, 3, 250);                          // (another k: stored again)
    RESULT(1) = buf[0] == 1 && buf[2] == 3 && buf[3] == 10;
    copy(buf, out, 20);
    RESULT(2) = out[0] == 1 && out[9] == 16 && out[19] == 19;
    copy(buf + 40, out + 30, 5);                // (another pointer)
    RESULT(3) = out[30] == 40 && out[34] == 44 && out[35] == 0 && out[29] == 0;
    fill(out, 8, 0x55);
    RESULT(4) = out[0] == 0x55 && out[7] == 0x55 && out[8] == 15;
    for (i = 0; i < 16; i++) out[i] = i & 3;
    RESULT(5) = count(out, 16) == 4;            // (s[0] = 0: the 1s)
    out[0] = 2;
    RESULT(6) = count(out, 16) == 4;            // (the 3s)
    RESULT(7) = tri(5) == 10 && tri(1) == 0 && tri(20) == 190;
    for (i = 0; i < 8; i++) out[i] = 0;
    RESULT(8) = deep(out, 4) == 4 && out[0] == 4 && out[3] == 1 && out[4] == 0;
    RESULT(9) = down(5) == 10 && down(0) == 0;
    subk(buf, 3, 1);
    RESULT(10) = buf[0] == 0 && buf[2] == 2 && buf[3] == 10;
    RESULT(11) = 0xAA;
}
