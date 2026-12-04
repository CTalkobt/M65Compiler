/* test_vt100_xemu.c — <vt100.h>: a VT100 / xterm stream on the 80x25 screen
 * (#913)
 *
 * Streams as a remote shell sends them (ASCII: cc45's a"..." strings; ESC as
 * \033, octal, so a letter after it is not taken as a hex digit); the
 * screen read back as screen codes (the lower-case set: 'a' $01, 'A' $41),
 * colours and attributes from colour RAM.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] characters: letters, digits, the ones PETSCII lacks (_ |), CR / LF,
 *       BS, TAB; the lower-case set and the VIC-III attributes on
 *   [1] the cursor: CSI H / f, A / B / C / D (clamped), G, d, E / F,
 *       save / restore (CSI s / u, ESC 7 / 8)
 *   [2] erasing: CSI K 0 / 1 / 2, J 0 / 1 / 2, the bottom row's end erased
 *       without scrolling, erased cells without attributes
 *   [3] attributes: bold, underline, blink (colour RAM bits 6, 7, 4), reverse
 *       (the screen code's bit 7), colours 31 / 92 / 38;5;12 / 39, 0 and
 *       22 / 24 / 25 / 27 resetting
 *   [4] wrapping in the last column (the cursor stays until the next
 *       character), scrolling at the bottom (the new row without
 *       attributes)
 *   [5] what is ignored: OSC (a title, to BEL and to ESC \), CSI ? 25 l,
 *       ESC ( B, background colours; UTF-8 beyond ASCII as '?'
 *   [6] vt_key: letters, RETURN, DEL, the cursor keys, HOME, F1, RUN/STOP
 *   [7] $AA sentinel
 */
#include <vt100.h>
#include <conio.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

static vt_t vt;

static void W(const char *s) {
    vt_write(&vt, (const unsigned char *)s, strlen(s));
}

static unsigned char at(unsigned char x, unsigned char y) {
    return (unsigned char)getch_xy(x, y);
}

static unsigned char col(unsigned char x, unsigned char y) {
    return (unsigned char)getattr_xy(x, y);
}

static unsigned char cur(unsigned char x, unsigned char y) {
    return vt.x == x && vt.y == y;
}

static unsigned char t_chars(void) {
    unsigned char ok;
    vt_init(&vt);
    ok = (REG(0xD069) & 0x08) && (REG(0xD031) & 0x20) && vt.w == 80 && vt.h == 25 && cur(0, 0);
    W(a"Hi 9_|\r\nab\bc\tX");
    ok = ok && at(0, 0) == 0x48 && at(1, 0) == 0x09 && at(2, 0) == 0x20 && at(3, 0) == 0x39 &&
         at(4, 0) == 0x64 && at(5, 0) == 0x5D;
    /* "ab", BS, "c" over the b, TAB to column 8 */
    ok = ok && at(0, 1) == 0x01 && at(1, 1) == 0x03 && at(8, 1) == 0x58 && cur(9, 1);
    ok = ok && (col(0, 0) & 0x0F) == LIGHT_GRAY;
    /* LF alone: down, the column kept */
    W(a"\n");
    return ok && cur(9, 2);
}

static unsigned char t_cursor(void) {
    unsigned char ok;
    vt_init(&vt);
    W(a"\033[5;10HX");
    ok = at(9, 4) == 0x58 && cur(10, 4);
    W(a"\033[2A");
    ok = ok && cur(10, 2);
    W(a"\033[99A");
    ok = ok && cur(10, 0);
    W(a"\033[3B\033[4C");
    ok = ok && cur(14, 3);
    W(a"\033[D");
    ok = ok && cur(13, 3);
    W(a"\033[200C\033[200B");
    ok = ok && cur(79, 24);
    W(a"\033[H");
    ok = ok && cur(0, 0);
    W(a"\033[7;3f");
    ok = ok && cur(2, 6);
    W(a"\033[20G");
    ok = ok && cur(19, 6);
    W(a"\033[12d");
    ok = ok && cur(19, 11);
    W(a"\033[2E");
    ok = ok && cur(0, 13);
    W(a"\033[5C\033[3F");
    ok = ok && cur(0, 10);
    W(a"\033[4;6H\033[s\033[H\033[u");
    ok = ok && cur(5, 3);
    W(a"\033[1;31m\033[9;9H\0337\033[0m\033[H\0338");
    return ok && cur(8, 8) && vt.fg == RED && vt.at == VT_BOLD;
}

static unsigned char row_blank(unsigned char y, unsigned char x0, unsigned char x1) {
    for (; x0 < x1; x0++)
        if (at(x0, y) != 0x20) return 0;
    return 1;
}

static unsigned char t_erase(void) {
    unsigned char ok, y;
    vt_init(&vt);
    for (y = 0; y < 25; y++) W(a"\033[4mabcdefgh\r\n");
    /* K 0 from column 3 of row 0; the erased cells plain */
    W(a"\033[1;4H\033[K");
    ok = at(2, 0) == 0x03 && row_blank(0, 3, 80) && col(3, 0) == LIGHT_GRAY && col(2, 0) == (LIGHT_GRAY | 0x80);
    /* K 1 to column 1 of row 1, K 2 of row 2 */
    W(a"\033[2;2H\033[1K");
    ok = ok && row_blank(1, 0, 2) && at(2, 1) == 0x03;
    W(a"\033[3;5H\033[2K");
    ok = ok && row_blank(2, 0, 80) && cur(4, 2);
    /* the bottom row's end: no scroll (row 3 still "abcdefgh") */
    W(a"\033[25;1H\033[K");
    ok = ok && row_blank(24, 0, 80) && at(0, 3) == 0x01 && at(7, 3) == 0x08;
    /* J 0 from row 10, column 4 */
    W(a"\033[11;5H\033[J");
    ok = ok && at(3, 10) == 0x04 && row_blank(10, 4, 80) && row_blank(15, 0, 80) && row_blank(23, 0, 80) &&
         at(0, 9) == 0x01;
    /* J 1 to row 5, column 2 */
    W(a"\033[6;3H\033[1J");
    ok = ok && row_blank(0, 0, 80) && row_blank(4, 0, 80) && row_blank(5, 0, 3) && at(3, 5) == 0x04 &&
         at(0, 6) == 0x01;
    /* J 2: all, the cursor kept */
    W(a"\033[2J");
    return ok && row_blank(6, 0, 80) && row_blank(9, 0, 80) && cur(2, 5);
}

static unsigned char t_attr(void) {
    unsigned char ok;
    vt_init(&vt);
    W(a"\033[1;4;31mA\033[22mB\033[24mC\033[5mD\033[25;7mE\033[27mF\033[0mG");
    ok = at(0, 0) == 0x41 && col(0, 0) == (RED | VT_BOLD | VT_UNDERLINE);
    ok = ok && col(1, 0) == (RED | VT_UNDERLINE) && col(2, 0) == RED && col(3, 0) == (RED | VT_BLINK);
    ok = ok && at(4, 0) == (0x45 | 0x80) && col(4, 0) == RED && at(5, 0) == 0x46 && col(5, 0) == RED;
    ok = ok && at(6, 0) == 0x47 && col(6, 0) == LIGHT_GRAY;
    W(a"\033[92mH\033[38;5;12mI\033[39mJ\033[34;1mK\033[mL");
    return ok && col(7, 0) == LIGHT_GREEN && col(8, 0) == LIGHT_BLUE && col(9, 0) == LIGHT_GRAY &&
           col(10, 0) == (BLUE | VT_BOLD) && col(11, 0) == LIGHT_GRAY && cur(12, 0);
}

static unsigned char t_wrap(void) {
    unsigned char ok, i;
    vt_init(&vt);
    W(a"top\033[25;1H");
    for (i = 0; i < 80; i++) W(a"a");
    /* the last column written: the cursor stays, nothing scrolled */
    ok = cur(79, 24) && vt.wrap && at(79, 24) == 0x01 && at(0, 0) == 0x14;
    W(a"\033[4mb");
    /* scrolled: the a's on row 23, b at row 24, the top row gone */
    ok = ok && at(0, 23) == 0x01 && at(79, 23) == 0x01 && at(0, 24) == 0x02 && cur(1, 24) && at(0, 0) == 0x20;
    ok = ok && col(0, 24) == (LIGHT_GRAY | VT_UNDERLINE) && col(1, 24) == LIGHT_GRAY;
    /* a wrap on a row above the bottom: no scroll */
    W(a"\033[0m\033[1;79Hxyz");
    return ok && at(78, 0) == 0x18 && at(79, 0) == 0x19 && at(0, 1) == 0x1A && cur(1, 1);
}

static unsigned char t_ignored(void) {
    vt_init(&vt);
    W(a"\033]0;title\007a\033]2;x\033\\b\033[?25l\033(Bc\033[41md\303\251e");
    return at(0, 0) == 0x01 && at(1, 0) == 0x02 && at(2, 0) == 0x03 && at(3, 0) == 0x04 &&
           col(3, 0) == LIGHT_GRAY && at(4, 0) == 0x3F && at(5, 0) == 0x05 && cur(6, 0);
}

static unsigned char key_is(unsigned char key, const char *want) {
    unsigned char out[4];
    unsigned char n = vt_key(key, out);
    return n == strlen(want) && memcmp(out, want, n) == 0;
}

static unsigned char t_key(void) {
    unsigned char out[4];
    return key_is('a', a"a") && key_is('A', a"A") && key_is('1', a"1") && key_is(0x0D, a"\r") &&
           key_is(0x14, a"\177") && key_is(0x91, a"\033[A") && key_is(0x11, a"\033[B") &&
           key_is(0x1D, a"\033[C") && key_is(0x9D, a"\033[D") && key_is(0x13, a"\033[H") &&
           key_is(0xF1, a"\033OP") && key_is(0x03, a"\003") && key_is(0x1B, a"\033") && vt_key(0xA0, out) == 0;
}

int main(void) {
    OUT[0] = t_chars();
    OUT[1] = t_cursor();
    OUT[2] = t_erase();
    OUT[3] = t_attr();
    OUT[4] = t_wrap();
    OUT[5] = t_ignored();
    OUT[6] = t_key();
    OUT[7] = 0xAA;
    REG(0xD031) &= ~0x20;
    REG(0xD069) &= ~0x08;
    textcolor(LIGHT_BLUE);
    bgcolor(BLUE);
    clrscr();
    return 0;
}
