/* test_loop_sink_xemu.c — a loop's transfer sunk past its branch, dead
 * transfers, tax / stx as sta, a commuted memory operand (#1398)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] CRC-8 (poly $1D) of 256 bytes against a reference with no fused forms
 *   [1] a bit loop whose byte is read through X after it: the value right
 *   [2] sta T / lda M / eor|ora|and|adc T: each against volatile operands
 *   [3] a loop using X as an index: X's value kept
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char crc8(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, t, j; unsigned int i;
    for (i = 0; i < n; i++) {
        t = *d;
        c ^= t;
        for (j = 8; j; j--) { if ((c & 0x80) != 0) c = (c << 1) ^ 0x1d; else c <<= 1; }
        d++;
    }
    return c;
}

volatile unsigned char vpoly = 0x1d, v8 = 8;
static unsigned char crc8ref(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, j, hi; unsigned int i;
    for (i = 0; i < n; i++) {
        c = c ^ d[i];
        for (j = v8; j; j--) { hi = c >= 128; c = (unsigned char)(c + c); if (hi) c = c ^ vpoly; }
    }
    return c;
}

unsigned char tbl[8] = {3, 1, 4, 1, 5, 9, 2, 6};
__attribute__((noinline)) unsigned char idx(unsigned char c, unsigned char n) {
    unsigned char k = 0;
    while (n) { c = (unsigned char)((c << 1) ^ tbl[k & 7]); k++; n--; }
    return c + tbl[k & 7];
}

volatile unsigned char va = 0x5C, vb = 0xA3;
__attribute__((noinline)) unsigned char ops(const unsigned char *p, unsigned char m) {
    unsigned char t, r = 0;
    t = *p; m ^= t; r += m;
    t = p[1]; m |= t; r ^= m;
    t = p[2]; m &= t; r += m;
    t = p[3]; m += t; r ^= m;
    return r;
}

int main(void) {
    static unsigned char buf[256];
    unsigned int k;
    unsigned char i, m, r, p[4];
    for (i = 0; i < 5; i++) OUT[i] = 0;
    for (k = 0; k < 256; k++) buf[k] = (unsigned char)(k * 37 + 11);
    OUT[0] = crc8(buf, 256) == crc8ref(buf, 256) ? 1 : 2;
    {
        unsigned char c = 0x81, n;
        for (n = 0; n < 5; n++) c = (unsigned char)((c << 1) ^ tbl[n]);
        OUT[1] = idx(0x81, 5) == (unsigned char)(c + tbl[5]) ? 1 : 2;
    }
    p[0] = va; p[1] = vb; p[2] = (unsigned char)(va ^ vb); p[3] = (unsigned char)(va + 7);
    m = 0x36;
    {
        unsigned char mm = m, rr = 0;
        mm = mm ^ p[0]; rr = rr + mm;
        mm = mm | p[1]; rr = rr ^ mm;
        mm = mm & p[2]; rr = rr + mm;
        mm = mm + p[3]; rr = rr ^ mm;
        r = rr;
    }
    OUT[2] = ops(p, m) == r ? 1 : 2;
    {
        unsigned char x = 0, s = 0, n;
        for (n = 0; n < 8; n++) { s += tbl[x]; x = (unsigned char)((x + 3) & 7); }
        OUT[3] = s == (unsigned char)(3 + 1 + 4 + 1 + 5 + 9 + 2 + 6) ? 1 : 2;
    }
    OUT[4] = 0xAA;
    return 0;
}
