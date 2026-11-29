/* test_flag_reload_xemu.c — count-down loops without the N/Z reload (#821)
 *
 * ca45 drops a load (or transfer) that only re-sets the flags the
 * instruction before it set from the same byte (dec $30 / lda $30 / bne,
 * dex / txa / bne), when the register is not read after and every path into
 * it has those flags. Loops over char counters counting down: for, while,
 * do / while (--c), nested, the counter used after the loop, a loop entered
 * with the counter 0 (do / while: 256 times), and a loop test reading a
 * variable the body changes (not the counter's flags).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

unsigned char n, last, gk;
unsigned int tot;

static void f1(void) { unsigned char j; for (j = 8; j; j--) n++; }
static void f2(unsigned char c) { do { tot += c; } while (--c); }
static void f3(void) { unsigned char i = 10; while (i) { n += i; i--; } }
static unsigned char f4(unsigned char k) {
    unsigned char j = k;
    while (j) { if (j == 3) break; j--; }
    return j;   /* used after the loop */
}
static void f5(void) {
    unsigned char a, b;
    for (a = 4; a; a--)
        for (b = 3; b; b--) n++;
}
static void f6(void) {
    /* the test reads gk, which the body changes; not the counter */
    unsigned char j;
    gk = 5;
    for (j = 20; gk; j--) { gk--; n++; }
    last = j;
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    n = 0; f1();
    RESULT(0) = n == 8 ? 1 : 0;

    tot = 0; f2(10);
    RESULT(1) = tot == 55 ? 2 : 0;

    n = 0; f3();
    RESULT(2) = n == 55 ? 3 : 0;

    RESULT(3) = (f4(9) == 3 && f4(2) == 0 && f4(0) == 0) ? 4 : 0;

    n = 0; f5();
    RESULT(4) = n == 12 ? 5 : 0;

    tot = 0; f2(0);            /* do / while from 0: 256 passes, sum 0 + 255 + ... + 1 */
    RESULT(5) = tot == 32640u ? 6 : 0;

    n = 0; f6();
    RESULT(6) = (n == 5 && last == 15 && gk == 0) ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
