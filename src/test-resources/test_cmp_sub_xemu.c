/* test_cmp_sub_xemu.c — 16-bit < / >= by subtraction (cmp lo / lda hi /
 * sbc hi, C = not less), unsigned <= / > a constant as < / >= the next one,
 * a word constant stored from a register, a __regparm char argument in A
 * alone, a string's address pushed by phw
 *
 * Results at $C0C0 (01 = pass):
 *   +0 unsigned compares against constants at their edges (0, 255, 256,
 *      $FFFE, $FFFF), from memory and computed
 *   +1 signed compares at their edges; compares of two variables
 *   +2 loops counted by a 16-bit variable, its value read in the body and not
 *   +3 word constants into a call's parameters (stx then ldx), a regparm
 *      char, sprintf with string arguments
 *   +4 $AA
 */
#include <stdio.h>
#include <string.h>
#define OUT ((volatile unsigned char *)0xC0C0)

volatile unsigned int vu[8];
volatile signed int vs[8];  /* (cc45: int is unsigned without -fsigned-default) */
unsigned int ga, gb;

static unsigned char ult(unsigned int x) {
    unsigned char r = 0;
    if (x < 1) r |= 1;
    if (x < 255) r |= 2;
    if (x < 256) r |= 4;
    if (x <= 255) r |= 8;
    if (x > 255) r |= 16;
    if (x >= 0x1234) r |= 32;
    if (x <= 0xFFFE) r |= 64;
    if (x > 0xFFFE) r |= 128;
    return r;
}
static unsigned char slt(signed int x) {
    unsigned char r = 0;
    if (x < 0) r |= 1;
    if (x < 100) r |= 2;
    if (x >= -100) r |= 4;
    if (x <= 255) r |= 8;
    if (x > -1) r |= 16;
    if (x >= 32767) r |= 32;
    if (x < -32767) r |= 64;
    return r;
}
static unsigned int count_up(unsigned int n) {
    unsigned int i, s = 0;
    for (i = 0; i < n; i++) s += i;     /* i read in the body */
    return s;
}
static unsigned int count_plain(void) {
    unsigned int i, s = 0;
    for (i = 0; i < 300; i++) s++;      /* i not read in the body */
    return s;
}
static unsigned int count_le(void) {
    unsigned int i, s = 0;
    for (i = 250; i <= 260; i++) s += i & 1;
    return s;
}
static void fill(unsigned char *p, unsigned char v, unsigned int n) {
    while (n--) *p++ = v;
}
static unsigned char buf[600];
__regparm unsigned char twice(unsigned char c) { return (unsigned char)(c + c); }
static char line[40];

int main(void) {
    unsigned char ok = 1;
    unsigned char k;
    vu[0] = 0; vu[1] = 254; vu[2] = 255; vu[3] = 256; vu[4] = 0x1234; vu[5] = 0xFFFE; vu[6] = 0xFFFF; vu[7] = 1;
    ok = ok && ult(vu[0]) == (1 | 2 | 4 | 8 | 64);
    ok = ok && ult(vu[1]) == (2 | 4 | 8 | 64);
    ok = ok && ult(vu[2]) == (4 | 8 | 64);
    ok = ok && ult(vu[3]) == (16 | 64);
    ok = ok && ult(vu[4]) == (16 | 32 | 64);
    ok = ok && ult(vu[5]) == (16 | 32 | 64);
    ok = ok && ult(vu[6]) == (16 | 32 | 128);
    ok = ok && ult(vu[7] + vu[2]) == (16 | 64);
    OUT[0] = ok;

    ok = 1;
    vs[0] = 0; vs[1] = -1; vs[2] = 99; vs[3] = 100; vs[4] = -100; vs[5] = -101; vs[6] = 32767; vs[7] = -32768;
    ok = ok && slt(vs[0]) == (2 | 4 | 8 | 16);
    ok = ok && slt(vs[1]) == (1 | 2 | 4 | 8);
    ok = ok && slt(vs[2]) == (2 | 4 | 8 | 16);
    ok = ok && slt(vs[3]) == (4 | 8 | 16);
    ok = ok && slt(vs[4]) == (1 | 2 | 4 | 8);
    ok = ok && slt(vs[5]) == (1 | 2 | 8);
    ok = ok && slt(vs[6]) == (4 | 16 | 32);
    ok = ok && slt(vs[7]) == (1 | 2 | 8 | 64);
    ga = 300; gb = 299;
    ok = ok && !(ga < gb) && (gb < ga) && (ga >= gb) && !(gb >= ga);
    OUT[1] = ok;

    OUT[2] = count_up(0) == 0 && count_up(1) == 0 && count_up(300) == 44850u && count_plain() == 300 &&
             count_le() == 5;

    for (k = 0; k < 3; k++) fill(buf, (unsigned char)(k + 1), 512);
    ok = buf[0] == 3 && buf[511] == 3 && buf[512] == 0;
    ok = ok && twice(21) == 42 && twice(200) == 144;
    sprintf(line, "%s-%s:%d", "ab", "cd", (int)strlen("hello"));
    ok = ok && strcmp(line, "ab-cd:5") == 0;
    OUT[3] = ok;
    OUT[4] = 0xAA;
    return 0;
}
