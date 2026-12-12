/* test_loop_globals_xemu.c — loops as #1128 makes them: a counter tested
 * before its update (while (n--)), a global the loop reads and writes kept
 * in a temp for it, a base-page long stepped in place (inw for the carry),
 * consecutive far stores of one value (A kept, Z stepped)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 the issue's fill_span: bytes written at p, p+1 every 8, across a page
 *      (the carry into the address's middle bytes), span_ptr after the loop
 *   +1 while (n--) with n read after the loop: 255
 *   +2 an int counter (300 times), and a long counter
 *   +3 a loop left by break and by its test: the global stored on both ways
 *   +4 a base-page long + 8 in place across $FFFF and $FFFFFF
 *   +5 p[0] = a; p[1] = a; p[2] = b: the bytes as written
 *   +6 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned char __far *span_ptr;
unsigned long total;
unsigned int steps;

void fill_span(unsigned char n, unsigned char v) {
    while (n--) { span_ptr[0] = v; span_ptr[1] = v; span_ptr += 8; }
}

unsigned char count_down(unsigned char n) {
    unsigned char k = 0;
    while (n--) k++;
    return (unsigned char)(k + n);   /* n is 255 after the loop */
}

unsigned int count_int(unsigned int n) {
    unsigned int k = 0;
    while (n--) k++;
    return k;
}

unsigned long count_long(unsigned long n) {
    unsigned long k = 0;
    while (n--) k += 2;
    return k;
}

/* steps counted in the global, the loop left early when limit is reached */
void walk(unsigned char n, unsigned int limit) {
    while (n--) {
        steps++;
        if (steps == limit) break;
    }
}

unsigned long step_long(unsigned long x, unsigned char n) {
    while (n--) x += 8;
    return x;
}

void three(unsigned char __far *p, unsigned char a, unsigned char b) {
    p[0] = a;
    p[1] = a;
    p[2] = b;
}

int main(void) {
    unsigned char __far *q = (unsigned char __far *)0x400F0UL;
    unsigned char ok, i;

    /* +0: 40 spans from $400F0: up to $40230, across $40100 and $40200 */
    for (i = 0; i < 0x200 / 8; i++) { q[i * 8] = 0; q[i * 8 + 1] = 0; q[i * 8 + 2] = 0x5A; }
    span_ptr = q;
    fill_span(40, 0x77);
    ok = span_ptr == (unsigned char __far *)(0x400F0UL + 40 * 8);
    for (i = 0; i < 40; i++)
        if (q[i * 8] != 0x77 || q[i * 8 + 1] != 0x77 || q[i * 8 + 2] != 0x5A) ok = 0;
    span_ptr = q;
    fill_span(0, 0x11);   /* no times: unchanged */
    if (span_ptr != q || q[0] != 0x77) ok = 0;
    OUT[0] = ok;

    /* +1 */
    OUT[1] = count_down(10) == (unsigned char)(10 + 255) && count_down(0) == 255;

    /* +2 */
    OUT[2] = count_int(300) == 300 && count_int(0) == 0 && count_long(70000UL) == 140000UL;

    /* +3 */
    steps = 0;
    walk(10, 5);
    ok = steps == 5;
    walk(3, 100);
    ok = ok && steps == 8;
    OUT[3] = ok;

    /* +4 */
    OUT[4] = step_long(0xFFF8UL, 1) == 0x10000UL && step_long(0xFFFFF0UL, 3) == 0x1000008UL &&
             step_long(0x123456F8UL, 2) == 0x12345708UL && step_long(5, 0) == 5;

    /* +5 */
    three(q, 0x31, 0x32);
    three(q + 3, 0x33, 0x33);
    OUT[5] = q[0] == 0x31 && q[1] == 0x31 && q[2] == 0x32 && q[3] == 0x33 && q[4] == 0x33 && q[5] == 0x33;

    OUT[6] = 0xAA;
    return 0;
}
