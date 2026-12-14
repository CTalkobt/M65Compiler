/* test_const_store_xemu.c — constants stored from a register that holds
 * them (#1130): stx / sty / stz for lda #k / sta m, and a constant stored
 * several times loaded once into a free register
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a job filled field by field (zeros by stz), both ways out
 *   +1 a value read after its store; zeros in a loop whose counter and sum
 *      are in registers
 *   +2 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
unsigned char job[12], flag;
volatile unsigned char hw;

/* X is 0 from the return-0 path's ldx #0 */
unsigned char build(unsigned char s) {
    if (hw & 0x18) return 0;
    job[0] = 0x0B; job[1] = 0; job[2] = 0xFF; job[3] = 0;
    job[4] = 1; job[5] = 0; job[6] = 0x6C | (s & 1); job[7] = 0;
    return 1;
}
/* A read after the store: the value must survive */
unsigned char keep(void) {
    unsigned char i;
    for (i = 0; i < 3; i++) job[8 + i] = i;
    job[11] = 7;
    return job[11];
}
/* zeros stored in a loop whose counter and sum are in registers: the one
 * picked for the zeros must not be one of those */
unsigned char zl(unsigned char n) {
    unsigned char r = 0;
    while (n--) { job[0] = 0; r += 3; job[1] = 0; job[2] = 0; }
    return r;
}
int main(void) {
    unsigned char ok;
    hw = 0;
    ok = build(1) == 1 && job[0] == 0x0B && job[1] == 0 && job[2] == 0xFF && job[3] == 0 && job[4] == 1 &&
         job[5] == 0 && job[6] == 0x6D && job[7] == 0;
    job[1] = 0x55; hw = 0x10;
    ok = ok && build(0) == 0 && job[1] == 0x55;
    OUT[0] = ok;
    OUT[1] = keep() == 7 && job[8] == 0 && job[9] == 1 && job[10] == 2 && zl(5) == 15 && zl(0) == 0 && job[2] == 0;
    OUT[2] = 0xAA;
    return 0;
}
