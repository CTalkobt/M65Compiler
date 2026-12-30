/* test_c64_conio.c — <conio.h> on the C64's 40 x 25 screen (cc45
 * --target=c64: screen RAM at the KERNAL's screen page, $0400, colour RAM
 * at $D800)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] cputs at gotoxy: screen codes, the text colour, the cursor after
 *   [1] screensize / screenwidth: 40 x 25
 *   [2] cputcxy moves the cursor
 *   [3] a new row at the bottom scrolls screen and colour RAM up
 *   [4] revers: the screen code's bit 7
 *   [5] cpeekc / cpeekrevers
 *   [6] chlinexy
 *   [7] cclearxy
 *   [8] cprintf
 *   [9] videomode / conio_set_width: 40 x 25 only
 *   [10] bgcolor returns the old colour (4 bits)
 *   [11] clrscr clears and homes the cursor
 *   [12] $AA sentinel
 */
#include <conio.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define SCR(x, y) (*(volatile unsigned char *)(0x0400 + (y) * 40 + (x)))
#define CRAM(x, y) (*(volatile unsigned char *)(0xD800 + (y) * 40 + (x)) & 15)

int main(void) {
    unsigned char w, h;
    clrscr();
    textcolor(RED);
    gotoxy(3, 2);
    cputs("abc");
    OUT[0] = SCR(3, 2) == 1 && SCR(5, 2) == 3 && CRAM(4, 2) == RED && wherex() == 6 && wherey() == 2;
    screensize(&w, &h);
    OUT[1] = w == 40 && h == 25 && screenwidth() == 40 && screenheight() == 25;
    cputcxy(38, 24, 'z');
    OUT[2] = SCR(38, 24) == 26 && wherex() == 39 && wherey() == 24;
    gotoxy(0, 24);
    textcolor(GREEN);
    cputs("last\r\n");
    OUT[3] = SCR(3, 1) == 1 && SCR(0, 23) == 12 && SCR(0, 24) == 32 && CRAM(0, 23) == GREEN && SCR(38, 23) == 26 &&
             CRAM(4, 1) == RED;
    revers(1);
    gotoxy(0, 0);
    cputc('a');
    revers(0);
    OUT[4] = SCR(0, 0) == 0x81;
    gotoxy(0, 0);
    OUT[5] = cpeekc() == 'a' && cpeekrevers() == 1;
    chlinexy(0, 10, 40);
    OUT[6] = SCR(0, 10) == 64 && SCR(39, 10) == 64;
    cclearxy(0, 10, 40);
    OUT[7] = SCR(20, 10) == 32;
    gotoxy(0, 12);
    cprintf("%d-%s", 42, "ok");
    OUT[8] = SCR(0, 12) == '4' && SCR(3, 12) == 15 && SCR(4, 12) == 11;
    OUT[9] = videomode(0) == 0 && videomode(0x80) == 0xFF && conio_set_width(80) == 0;
    bgcolor(BLUE);
    OUT[10] = bgcolor(BLACK) == BLUE;
    clrscr();
    OUT[11] = SCR(0, 0) == 32 && SCR(39, 24) == 32 && wherex() == 0 && wherey() == 0;
    OUT[12] = 0xAA;
    return 0;
}
