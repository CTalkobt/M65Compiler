/* test_far_seg_xemu.c — far pointers kept in their 16 MB segment (#1140),
 * and counted loops (while (n--) with the counter in X or Y)
 *
 * By default far pointer + n may leave byte 3 of the address alone (an
 * object never crosses a 16 MB boundary); -ffar-span or #pragma cc45
 * far_span (-DSPAN: the pragma; -DSPAN_FLAG: the option given) carries
 * through all 32 bits.
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a far pointer stepped by 8 in a loop: across a page, a 64 KB bank
 *      ($4FFF8 -> $50008) and, at $00FFFFF8, the 16 MB boundary: byte 3
 *      kept ($00000000...) by default, carried ($01000000) when spanning
 *   +1 p + 8 into another variable: the same rule
 *   +2 counted loops: 0, 1, 255 times; a body that skips to the test
 *      (continue); left by break; a body that uses X (Y counts); fill_span
 *      across a 64 KB bank
 *   +3 $AA
 */
#ifdef SPAN
#pragma cc45 far_span
#endif
#if defined(SPAN) || defined(SPAN_FLAG)
#define SPANS 1
#else
#define SPANS 0
#endif

#define OUT ((volatile unsigned char *)0xC0C0)

typedef unsigned char __far *fp;

/* steps p by 8, n times (no access through it: any address will do) */
unsigned long step8(unsigned long a, unsigned char n) {
    fp p = (fp)a;
    while (n--) p += 8;
    return (unsigned long)p;
}

unsigned long plus8(unsigned long a) {
    fp p = (fp)a;
    fp q = p + 8;
    return (unsigned long)q;
}

unsigned char hits, skip, lim;
unsigned char tab[8];
unsigned char __far *span_ptr;

void count(unsigned char n) {
    while (n--) hits++;
}

/* skip set: straight to the test (continue) */
void count_unless(unsigned char n) {
    while (n--) {
        if (skip) continue;
        hits++;
    }
}

/* left when hits reaches lim */
void count_to(unsigned char n) {
    while (n--) {
        if (hits == lim) break;
        hits++;
    }
}

/* the body indexes with X (tab[k]): the counter takes Y */
void bump(unsigned char n, unsigned char k) {
    while (n--) tab[k]++;
}

void fill_span(unsigned char n, unsigned char v) {
    while (n--) { span_ptr[0] = v; span_ptr[1] = v; span_ptr += 8; }
}

int main(void) {
    unsigned char ok;

    /* +0 */
    ok = step8(0x400F0UL, 4) == 0x40110UL && step8(0x4FFF8UL, 2) == 0x50008UL && step8(0x12345UL, 0) == 0x12345UL;
    if (SPANS) ok = ok && step8(0x00FFFFF8UL, 1) == 0x01000000UL && step8(0x08FFFFF0UL, 3) == 0x09000008UL;
    else ok = ok && step8(0x00FFFFF8UL, 1) == 0x00000000UL && step8(0x08FFFFF0UL, 3) == 0x08000008UL;
    OUT[0] = ok;

    /* +1 */
    ok = plus8(0x4FFFCUL) == 0x50004UL;
    if (SPANS) ok = ok && plus8(0x08FFFFFCUL) == 0x09000004UL;
    else ok = ok && plus8(0x08FFFFFCUL) == 0x08000004UL;
    OUT[1] = ok;

    /* +2 */
    hits = 0; count(0);
    ok = hits == 0;
    count(1);
    ok = ok && hits == 1;
    count(255);
    ok = ok && hits == 0;   /* 256 */
    skip = 0; count_unless(7);
    ok = ok && hits == 7;
    skip = 1; count_unless(9);
    ok = ok && hits == 7;
    lim = 10; count_to(200);
    ok = ok && hits == 10;
    count_to(0);
    ok = ok && hits == 10;
    lim = 0; count_to(5);
    ok = ok && hits == 15;
    tab[3] = 0; bump(4, 3);
    ok = ok && tab[3] == 4 && tab[2] == 0;
    bump(0, 3);
    ok = ok && tab[3] == 4;
    span_ptr = (unsigned char __far *)0x4FFF0UL;
    fill_span(3, 0x66);
    fill_span(0, 0x99);   /* 0 times: not 256 */
    ok = ok && span_ptr == (unsigned char __far *)0x50008UL && ((unsigned char __far *)0x50008UL)[0] != 0x99 && ((unsigned char __far *)0x4FFF0UL)[8] == 0x66 &&
         ((unsigned char __far *)0x50000UL)[1] == 0x66;
    OUT[2] = ok;

    OUT[3] = 0xAA;
    return 0;
}
