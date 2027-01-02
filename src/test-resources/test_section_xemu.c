/* test_section_xemu.c — sections (#70): #pragma section("NAME", address)
 * and __section("NAME") variables, placed by ln45 at the section's address
 * (screen RAM at $0800 in 80-column mode)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] an array in a section: at the address, written through the
 *       variable and read through a pointer; the next variable follows it
 *   [1] initial values copied there at startup (a string, an int table)
 *   [2] a file static and a function's static (= 0: copied too) in a
 *       section, in declaration order after the others; the static counts
 *       across calls
 *   [3] GCC's __attribute__((section("NAME"))): placed when NAME is
 *       declared, an ordinary variable when it is not
 *   [4] a struct in a section, through a pointer to it
 *   [5] functions in a section: their code runs at its address (copied
 *       there at startup), called directly and through a pointer; the
 *       section's variables follow the code
 *   [6] $AA sentinel
 */
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define AT(a) ((volatile unsigned char *)(a))

#ifdef __C64__
/* (the C64, #1421: the program loads at $0801; the sections at $C200 up) */
#pragma section("SCREEN", 0xC200)
#pragma section("TABLES", $C600)
#pragma section("CODE", 0xC800)
#define SCR 0xC200u
#define TAB 0xC600u
#define COD 0xC800u
#else
#pragma section("SCREEN", 0x0800)
#pragma section("TABLES", $0C00)
#pragma section("CODE", 0x0E00)
#define SCR 0x0800u
#define TAB 0x0C00u
#define COD 0x0E00u
#endif

__section("SCREEN") char screen[400];
__section("SCREEN") char row[80];
__section("TABLES") char msg[] = "HELLO";
__section("TABLES") const signed int squares[4] = { 0, 1, 4, -9 };
static __section("TABLES") unsigned char mark = 7;
char gcc_placed[2] __attribute__((section("TABLES")));
char gcc_ignored[2] __attribute__((section("ELSEWHERE")));

struct pt { signed int x, y; };
__section("SCREEN") struct pt where;

static unsigned char count(void) {
    static __section("TABLES") unsigned char n = 0;   /* (copied: section memory is not cleared) */
    return ++n;
}

static void move(struct pt *p, signed int dx) { p->x += dx; p->y -= dx; }

__section("CODE") static unsigned int checksum(const char *p) {
    unsigned int sum = 0;
    while (*p) sum = sum * 3 + (unsigned char)*p++;
    return sum;
}
__section("CODE") unsigned char twice(unsigned char v) { return v * 2; }
__section("CODE") unsigned char code_var = 5;

int main(void) {
    unsigned char ok, i;

    for (i = 0; i < 4; i++) screen[i] = i + 1;
    row[0] = 0x55;
    OUT[0] = (unsigned)screen == SCR && *AT(SCR) == 1 && *AT(SCR + 3) == 4 && (unsigned)row == SCR + 400 &&
             *AT(SCR + 400) == 0x55 && sizeof screen == 400;

    ok = (unsigned)msg == TAB && strcmp((const char *)AT(TAB), "HELLO") == 0 && sizeof msg == 6;
    if ((unsigned)squares != TAB + 6 || squares[2] != 4 || squares[3] != -9 || *AT(TAB + 6 + 6) != (unsigned char)-9) ok = 0;
    OUT[1] = ok;

    ok = (unsigned)&mark == TAB + 0x0E && mark == 7;
    mark = 9;
    if (*AT(TAB + 0x0E) != 9) ok = 0;
    if (count() != 1 || count() != 2 || *AT(TAB + 0x11) != 2) ok = 0;
    OUT[2] = ok;

    OUT[3] = (unsigned)gcc_placed == TAB + 0x0F && ((unsigned)gcc_ignored < SCR || (unsigned)gcc_ignored > COD + 0x1FF);

    where.x = 10;
    where.y = 20;
    move(&where, 5);
    OUT[4] = (unsigned)&where == SCR + 480 && where.x == 15 && where.y == 15 && *AT(SCR + 480) == 15;
    {
        unsigned char (*fp)(unsigned char) = twice;
        ok = (unsigned)checksum == COD && checksum("ABC") == ((unsigned)'A' * 3 + 'B') * 3 + 'C';
        if ((unsigned)twice <= COD || (unsigned)twice >= COD + 0x100 || fp(21) != 42) ok = 0;
        if ((unsigned)&code_var <= (unsigned)twice || code_var != 5) ok = 0;
        OUT[5] = ok;
    }
    OUT[6] = 0xAA;
    return 0;
}
