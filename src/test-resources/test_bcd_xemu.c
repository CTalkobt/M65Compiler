#pragma cc45 no_zp_save
/* test_bcd_xemu.c - packed BCD integers (#771): __bcd(D) / bcd8_t,
 * bcd16_t, bcd32_t; constants encoded, + - += -= ++ -- in decimal mode
 * (carries across bytes, wrapping at 10^D, borrows), comparisons,
 * conversions both ways, bcd_str, the D flag clear after
 *
 * Expected at $C0C0: 01 x 21, AA
 */
#include <bcd.h>
#include <string.h>
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;

__bcd(4) score = 1250;                 /* $50 $12 */
bcd32_t big = 99999999;
bcd8_t table[3] = {7, 42, 99};
struct hud { bcd16_t lives; bcd32_t points; } hud = {3, 1000};

static bcd16_t add_points(bcd16_t a, bcd16_t b) { return a + b; }
static bcd16_t ten(void) { return 10; }   /* a constant result, encoded */
u8 pflags;
static u8 flags(void) {                /* the processor flags */
    __asm__("php\n pla\n sta _pflags");
    return pflags;
}
static unsigned char bytes_of(void *p, u8 i) { return ((unsigned char *)p)[i]; }

static void check(u8 i, u8 ok) { R(i) = ok ? 1 : 0x80 | i; }

void main(void) {
    bcd16_t s = 1999;
    bcd32_t l;
    bcd8_t c = 9;
    char buf[10];
    unsigned int n = 4321;
    unsigned int back;

    check(0, bytes_of(&score, 0) == 0x50 && bytes_of(&score, 1) == 0x12);
    s = s + 1;                                         /* carries across a byte */
    check(1, bytes_of(&s, 0) == 0x00 && bytes_of(&s, 1) == 0x20 && s == 2000);
    s = 9999; s += 1;                                  /* wraps at 10^4 */
    check(2, s == 0);
    s = 1000; s -= 1;                                  /* borrows */
    check(3, s == 999);
    s = 0; s--;                                        /* below 0 wraps */
    check(4, s == 9999);
    c++;                                               /* 9 + 1 = $10 */
    check(5, c == 10 && bytes_of(&c, 0) == 0x10);
    l = big; l++;
    check(6, l == 0);
    l = 12345678; l = l + 87654321;                   /* 99999999 */
    check(7, l == 99999999);
    check(8, table[1] == 42 && bytes_of(table, 1) == 0x42 && table[2] > table[0]);
    check(9, hud.lives == 3 && hud.points == 1000 && bytes_of(&hud.points, 1) == 0x10);
    hud.points = hud.points + hud.lives;               /* a narrower one widened */
    check(10, hud.points == 1003);
    check(11, add_points(score, 50) == 1300 && ten() == 10);
    s = n;                                             /* a run-time integer: its digits */
    check(12, bytes_of(&s, 0) == 0x21 && bytes_of(&s, 1) == 0x43);
    back = (unsigned)s;                                /* and back */
    check(13, back == 4321 && (unsigned long)l == 99999999UL);
    s = 4999;
    check(14, s < 5000 && s > 4998 && s >= score && !(s == score) && score <= s);
    check(15, strcmp(bcd_str(buf, score, 6), "001250") == 0);
    check(16, bcd_digit(score, 1) == 5 && bcd_digit(score, 3) == 1);
    s = 5; check(17, (s++) == 5 && s == 6 && (++s) == 7);
    s = s + 1;
    check(18, (flags() & 0x08) == 0);                  /* D clear after */
    l = (bcd32_t)(bcd16_t)1234;                        /* widened: digits kept */
    check(19, l == 1234 && (bcd8_t)l == 34);           /* narrowed: high digits dropped */
    s = 77;
    check(20, (n ? s : 5) == 77 && (n == 0 ? s : 5) == 5 && (_Bool)s && bytes_of(&s, 0) == 0x77);
    R(21) = 0xAA;
}
