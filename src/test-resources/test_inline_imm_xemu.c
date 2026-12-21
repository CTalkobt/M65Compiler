// Test: bytes in immediates (#776, step 2): a byte a loop only reads (a
// bound, an addend, a mask) kept in the immediate of each instruction reading
// it (cmp #n, adc #k), stored there where the loop is entered. An inner loop
// bounded by the outer one's counter (a new value at each entry), the same
// function called with other values, a byte set just before the loop, and
// every operation with an immediate form.
//
// Expected at $C0C0: 01 x 11, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char buf[64], out[64];

unsigned char count(unsigned char n) {          // cmp #n
    unsigned char i, c = 0;
    for (i = 0; i < n; i++) c += 2;
    return c;
}
void addk(unsigned char *d, unsigned char n, unsigned char k) {   // adc #k
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = d[i] + k;
}
void subk(unsigned char *d, unsigned char n, unsigned char k) {   // sbc #k
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = d[i] - k;
}
void masks(unsigned char *d, unsigned char n, unsigned char a, unsigned char o, unsigned char x) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = ((d[i] & a) | o) ^ x;
}
// the inner bound is the outer counter: stored again at each entry
unsigned int tri(unsigned char n) {
    unsigned char r, k;
    unsigned int t = 0;
    for (r = 0; r < n; r++)
        for (k = 0; k < r; k++) t++;
    return t;
}
// a byte computed before the loop, then only read in it
unsigned char before(const unsigned char *s, unsigned char n) {
    unsigned char i, m = s[0] + 1, c = 0;
    for (i = 0; i < n; i++) if (s[i] == m) c++;
    return c;
}
// the bound read as a load (lda #n), the count down to it
unsigned char fill(unsigned char *d, unsigned char n, unsigned char v) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = v;
    return d[n - 1];
}
unsigned char maxof(const unsigned char *s, unsigned char n, unsigned char floor) {
    unsigned char i, m = floor;
    for (i = 0; i < n; i++) if (s[i] > m) m = s[i];
    return m;
}

void main(void) {
    unsigned char i;
    for (i = 0; i < 64; i++) buf[i] = i;

    RESULT(0) = count(5) == 10 && count(0) == 0 && count(100) == 200;
    addk(buf, 10, 7);
    RESULT(1) = buf[0] == 7 && buf[9] == 16 && buf[10] == 10;
    subk(buf, 10, 7);
    RESULT(2) = buf[0] == 0 && buf[9] == 9;
    for (i = 0; i < 8; i++) out[i] = 0xFF;
    masks(out, 8, 0x0F, 0x30, 0x01);            // (($FF & $0F) | $30) ^ $01 = $3E
    RESULT(3) = out[0] == 0x3E && out[7] == 0x3E;
    masks(out, 4, 0xF0, 0x01, 0xFF);            // (($3E & $F0) | $01) ^ $FF = $CE
    RESULT(4) = out[0] == 0xCE && out[3] == 0xCE && out[4] == 0x3E;
    RESULT(5) = tri(5) == 10 && tri(1) == 0 && tri(20) == 190;
    for (i = 0; i < 16; i++) out[i] = i & 3;
    RESULT(6) = before(out, 16) == 4;           // (s[0] = 0: counts the 1s)
    out[0] = 2;
    RESULT(7) = before(out, 16) == 4;           // (the 3s: 4 of them)
    RESULT(8) = fill(out, 20, 9) == 9 && out[19] == 9 && out[20] == 0;
    RESULT(9) = maxof(buf, 20, 3) == 19 && maxof(buf, 2, 50) == 50;
    RESULT(10) = fill(out, 1, 4) == 4 && out[1] == 9;
    RESULT(11) = 0xAA;
}
