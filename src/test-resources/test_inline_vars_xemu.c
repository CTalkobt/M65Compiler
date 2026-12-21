// Test: variables in instruction operands (#776): a pointer a loop indexes,
// kept in the address of each instruction reading or writing through it
// (lda $nnnn,x, stored there on entry). Copies, a table lookup in place, two
// sources, a sum, a nested loop, the same function called with other
// pointers, a pointer also read outside its loop, overlapping buffers, and a
// pointer the loop steps (left as a base-page pointer).
//
// Expected at $C0C0: 01 x 11, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char tab[256];
unsigned char a[40], b[40], c[40];

void copy(const unsigned char *s, unsigned char *d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = s[i];
}
void xlat(unsigned char *d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = tab[d[i]];
}
void add2(const unsigned char *p, const unsigned char *q, unsigned char *r, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) r[i] = p[i] + q[i];
}
unsigned int sum(const unsigned char *s, unsigned char n) {
    unsigned int t = 0;
    unsigned char i;
    for (i = 0; i < n; i++) t += s[i];
    return t;
}
// rows of 8: a nested loop, the pointer read in the inner one
unsigned char rows(const unsigned char *s) {
    unsigned char r, k, m = 0;
    for (r = 0; r < 4; r++)
        for (k = 0; k < 8; k++)
            if (s[k] > m) m = s[k];
    return m;
}
// the pointer read before and after the loop too
unsigned char edges(unsigned char *d, unsigned char n) {
    unsigned char i, f = d[0];
    for (i = 1; i < n; i++) d[i] = d[i] + f;
    return d[n - 1];
}
// a pointer the loop steps: not kept in an address (it changes)
unsigned char stepped(const unsigned char *s, unsigned char n) {
    unsigned char t = 0;
    while (n--) t += *s++;
    return t;
}

void main(void) {
    unsigned int k;
    unsigned char i, ok;
    for (k = 0; k < 256; k++) tab[k] = (unsigned char)(255 - k);
    for (i = 0; i < 40; i++) { a[i] = i; b[i] = 2 * i; c[i] = 0; }

    copy(a, c, 40);
    ok = 1; for (i = 0; i < 40; i++) if (c[i] != i) ok = 0;
    RESULT(0) = ok;
    copy(b, c, 10);                 // the same function, other pointers
    RESULT(1) = c[9] == 18 && c[10] == 10;
    xlat(c, 40);
    RESULT(2) = c[0] == 255 && c[9] == 255 - 18 && c[39] == 255 - 39;
    add2(a, b, c, 40);
    RESULT(3) = c[0] == 0 && c[13] == 39 && c[39] == 117;
    RESULT(4) = sum(a, 40) == 780 && sum(b, 3) == 6;
    RESULT(5) = rows(b) == 14 && rows(a + 30) == 37;
    for (i = 0; i < 40; i++) c[i] = i;
    RESULT(6) = edges(c, 5) == 4 && c[1] == 1 && c[4] == 4;   // (c[0] is 0: adds 0)
    c[0] = 3;
    RESULT(7) = edges(c, 5) == 7 && c[2] == 5;
    copy(a, a + 1, 5);              // overlapping: as the loop reads and writes
    RESULT(8) = a[1] == 0 && a[5] == 0 && a[6] == 6;
    RESULT(9) = stepped(b, 4) == 12;
    RESULT(10) = sum(c, 0) == 0;
    RESULT(11) = 0xAA;
}
