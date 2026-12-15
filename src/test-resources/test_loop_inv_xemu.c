/* test_loop_inv_xemu.c — loop-invariant bytes and counters in registers,
 * inc / dec pairs that cancel (#1140, follow-up)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a parameter only read in a loop kept in a register (fill2: v);
 *      a counter the body reads (clear: tab[n]); a counter in Z (sum3: X
 *      returned, Y taken); a counter still read after the loop (left: n
 *      ends at 255); 0 and 255 times
 *   +1 ++n ... n-- and --n ... n++ on a parameter: cancelled, loads of n
 *      between them reading n + 1 / n - 1 (inc a / dex ...), at 0 and 255
 *   +2 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned char buf[64], tab[16];

/* v is only read in the loop */
void fill2(unsigned char n, unsigned char v) {
    unsigned char *p = buf;
    while (n--) { p[0] = v; p += 2; }
}

/* the body reads the counter */
void clear(unsigned char n) {
    while (n--) tab[n] = 0;
}

/* r in Y, the result in A and X: the counter takes Z */
unsigned char sum3(unsigned char n) {
    unsigned char r = 0;
    while (n--) r += 3;
    return r;
}

/* n is read after the loop: 255 then, not 0 */
unsigned char left(unsigned char n) {
    unsigned char r = 0;
    while (n--) r++;
    return (unsigned char)(n + r);
}

unsigned char p1(unsigned char n) { ++n; tab[1] = 5; n--; return n; }
unsigned char p2(unsigned char n) { ++n; tab[0] = n; n--; return (unsigned char)(n + tab[0]); }
unsigned char p3(unsigned char n) { --n; tab[n & 15] = 7; n++; return n; }
unsigned char p4(unsigned char n) { --n; buf[0] = n; n++; return (unsigned char)(n ^ buf[0]); }

int main(void) {
    unsigned char ok, i;

    /* +0 */
    for (i = 0; i < 64; i++) buf[i] = 0;
    fill2(5, 0x5A);
    ok = buf[0] == 0x5A && buf[8] == 0x5A && buf[1] == 0 && buf[10] == 0;
    fill2(0, 0x11);
    ok = ok && buf[0] == 0x5A;
    fill2(32, 0x22);
    ok = ok && buf[62] == 0x22 && buf[63] == 0;
    for (i = 0; i < 16; i++) tab[i] = 9;
    clear(6);
    ok = ok && tab[0] == 0 && tab[5] == 0 && tab[6] == 9;
    clear(0);
    ok = ok && tab[6] == 9;
    ok = ok && sum3(0) == 0 && sum3(4) == 12 && sum3(255) == (unsigned char)(255 * 3);
    ok = ok && left(0) == 255 && left(3) == 2 && left(255) == 254;
    OUT[0] = ok;

    /* +1 */
    tab[1] = 0;
    ok = p1(0) == 0 && p1(255) == 255 && tab[1] == 5;
    ok = ok && p2(4) == 9 && tab[0] == 5 && p2(255) == 255;   /* 255 + 0 */
    for (i = 0; i < 16; i++) tab[i] = 0;
    ok = ok && p3(3) == 3 && tab[2] == 7 && p3(0) == 0 && tab[15] == 7;
    ok = ok && p4(9) == (9 ^ 8) && buf[0] == 8 && p4(0) == (0 ^ 255);
    OUT[1] = ok;

    OUT[2] = 0xAA;
    return 0;
}
