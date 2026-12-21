// Test: txa / cmp #n -> cpx #n (#776): a loop counter in a register tested
// against a constant or a patched immediate, where A is not read after the
// test (a void function's rts reads no A). Not where A is read after it: a
// function returning the counter, which cc45 leaves in A by the txa.
//
// Expected at $C0C0: 01 x 7, AA

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char buf[40];
unsigned char seen;

// folded: the bound patched (step 2), the counter in X
void fill(unsigned char *d, unsigned char n, unsigned char v) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = v;
}
// folded: a constant bound
void clr8(unsigned char *d) {
    unsigned char i;
    for (i = 0; i < 8; i++) d[i] = 0;
}
// not folded: the loop's exit returns the counter (A read at the rts)
unsigned char firstz(const unsigned char *d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) if (d[i] == 0) break;
    return i;
}
// nested loops: both tests, the outer read by the inner's exit
void grid(unsigned char *d, unsigned char rows, unsigned char cols) {
    unsigned char r, c;
    for (r = 0; r < rows; r++)
        for (c = 0; c < cols; c++) d[r * 4 + c] += 1;
}
// a void function whose loop is followed by a store of the counter
void last(unsigned char *d, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) d[i] = i;
    seen = i;
}

int main(void) {
    unsigned char k, ok;
    for (k = 0; k < 8; k++) RESULT(k) = 0;

    fill(buf, 20, 7);
    ok = 1;
    for (k = 0; k < 20; k++) if (buf[k] != 7) ok = 0;
    if (buf[20] != 0) ok = 0;
    RESULT(0) = ok;

    clr8(buf + 2);
    RESULT(1) = (buf[1] == 7 && buf[2] == 0 && buf[9] == 0 && buf[10] == 7) ? 1 : 0;

    RESULT(2) = (firstz(buf, 20) == 2 && firstz(buf + 10, 10) == 10 && firstz(buf, 0) == 0) ? 1 : 0;

    for (k = 0; k < 40; k++) buf[k] = 0;
    grid(buf, 3, 2);
    ok = 1;
    for (k = 0; k < 16; k++) if (buf[k] != (((k & 3) < 2 && k < 12) ? 1 : 0)) ok = 0;
    RESULT(3) = ok;

    grid(buf, 0, 2);
    grid(buf, 3, 0);
    RESULT(4) = (buf[0] == 1 && buf[2] == 0) ? 1 : 0;

    seen = 0;
    last(buf, 9);
    RESULT(5) = (seen == 9 && buf[8] == 8 && buf[3] == 3) ? 1 : 0;
    last(buf + 20, 0);
    RESULT(6) = seen == 0 ? 1 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
