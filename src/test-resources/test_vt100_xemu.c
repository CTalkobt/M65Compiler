/* test_vt100_xemu.c — <vt100.h>: a VT100 / xterm stream on the 80x25 screen
 * (#913)
 *
 * Each test hides the cursor first (shown, the cell under it is reversed).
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
 *   [7] the scroll region (CSI r): a LF at its bottom, ESC M at its top;
 *       CSI L / M (insert / delete rows), S / T
 *   [8] CSI @ / P / X (insert / delete / erase characters)
 *   [9] the cursor shown (its cell reversed, put back as it moves), CSI ? 25 l;
 *       no wrapping (CSI ? 7 l)
 *   [10] the alternate screen (CSI ? 1049 h / l): the main one, its colours
 *       and the cursor back, the far memory freed
 *   [11] DEC line drawing: ESC ( 0, ESC ( B, SO / SI with ESC ) 0
 *   [12] answers (vt_reply): CSI 6 n, CSI c, CSI 5 n; the cursor keys in
 *       VT_APPKEYS mode (CSI ? 1 h)
 *   [13] vt_screen: the screen at $50000; vt_init (its write to $D031,
 *       which sets the VIC-IV's screen address again) keeps it there, and
 *       a character goes there, not to $0800
 *   [14] $AA sentinel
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

/* vt_init, the cursor hidden (shown, its cell's screen code has bit 7) */
static void init(void) {
    vt_init(&vt);
    W(a"\033[?25l");
}

static unsigned char cur(unsigned char x, unsigned char y) {
    return vt.x == x && vt.y == y;
}

static unsigned char t_chars(void) {
    unsigned char ok;
    init();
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
    init();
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
    init();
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
    init();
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
    init();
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
    init();
    W(a"\033]0;title\007a\033]2;x\033\\b\033[?25l\033(Bc\033[41md\303\251e");
    return at(0, 0) == 0x01 && at(1, 0) == 0x02 && at(2, 0) == 0x03 && at(3, 0) == 0x04 &&
           col(3, 0) == LIGHT_GRAY && at(4, 0) == 0x3F && at(5, 0) == 0x05 && cur(6, 0);
}

static unsigned char key_is(unsigned char key, const char *want) {
    unsigned char out[4];
    unsigned char n = vt_key(&vt, key, out);
    return n == strlen(want) && memcmp(out, want, n) == 0;
}

static unsigned char t_key(void) {
    unsigned char out[4];
    return key_is('a', a"a") && key_is('A', a"A") && key_is('1', a"1") && key_is(0x0D, a"\r") &&
           key_is(0x14, a"\177") && key_is(0x91, a"\033[A") && key_is(0x11, a"\033[B") &&
           key_is(0x1D, a"\033[C") && key_is(0x9D, a"\033[D") && key_is(0x13, a"\033[H") &&
           key_is(0xF1, a"\033OP") && key_is(0x03, a"\003") && key_is(0x1B, a"\033") && vt_key(&vt, 0xA0, out) == 0;
}

static unsigned char row_is(unsigned char y, const char *codes) {
    unsigned char i;
    for (i = 0; codes[i]; i++)
        if (at(i, y) != (unsigned char)codes[i]) return 0;
    return 1;
}

/* rows 0-9 "row0".."row9" (screen codes: r $12 o $0F w $17) */
static void rows(void) {
    unsigned char y;
    char b[8];
    W(a"\033[H\033[2J");
    for (y = 0; y < 10; y++) {
        memcpy(b, a"row0\r\n", 7);
        b[3] = (char)(0x30 + y);
        vt_write(&vt, (const unsigned char *)b, y < 9 ? 6 : 4);
    }
}

static unsigned char rowno(unsigned char y, unsigned char n) {
    return at(0, y) == 0x12 && at(3, y) == 0x30 + n;
}

static unsigned char t_region(void) {
    unsigned char ok;
    init();
    rows();
    /* region rows 3-6 (1-based 4;7): a LF at its bottom scrolls only it */
    W(a"\033[4;7r");
    ok = cur(0, 0) && vt.top == 3 && vt.bot == 6;
    W(a"\033[7;1H\n");
    ok = ok && rowno(2, 2) && rowno(3, 4) && rowno(5, 6) && at(0, 6) == 0x20 && rowno(7, 7) && cur(0, 6);
    /* ESC M at its top: down */
    W(a"\033[4;1H\033M");
    ok = ok && at(0, 3) == 0x20 && rowno(4, 4) && rowno(6, 6) && rowno(7, 7);
    /* the whole screen again; L / M at row 1 */
    W(a"\033[r");
    ok = ok && vt.top == 0 && vt.bot == 24;
    rows();
    W(a"\033[2;3H\033[2L");
    ok = ok && rowno(0, 0) && at(0, 1) == 0x20 && at(0, 2) == 0x20 && rowno(3, 1) && rowno(11, 9) && cur(0, 1);
    W(a"\033[3M");
    ok = ok && rowno(1, 2) && rowno(8, 9) && at(0, 9) == 0x20;
    /* S / T */
    rows();
    W(a"\033[2S");
    ok = ok && rowno(0, 2) && rowno(7, 9);
    W(a"\033[T");
    return ok && at(0, 0) == 0x20 && rowno(1, 2);
}

static unsigned char t_chars_edit(void) {
    unsigned char ok;
    init();
    W(a"abcdef\033[79Gxy\033[1;3H\033[2@");
    /* "ab  cdef", the row's end pushed off */
    ok = row_is(0, "\x01\x02  \x03\x04\x05\x06") && at(79, 0) == 0x20 && at(78, 0) == 0x20;
    W(a"\033[1;2H\033[3P");
    ok = ok && row_is(0, "\x01\x03\x04\x05\x06 ") && at(77, 0) == 0x20 && at(79, 0) == 0x20;
    W(a"\033[2X");
    return ok && row_is(0, "\x01  \x05\x06") && cur(1, 0);
}

static unsigned char t_cursor_modes(void) {
    unsigned char ok;
    vt_init(&vt);
    /* shown: the cell under it reversed, put back when it moves */
    ok = at(0, 0) == 0xA0 && vt.shown;
    W(a"ab");
    ok = ok && at(0, 0) == 0x01 && at(1, 0) == 0x02 && at(2, 0) == 0xA0;
    W(a"\033[?25l");
    ok = ok && at(2, 0) == 0x20 && !vt.shown;
    /* no wrapping: the last column written again */
    W(a"\033[?7l\033[1;79Hxyz");
    ok = ok && at(78, 0) == 0x18 && at(79, 0) == 0x1A && at(0, 1) == 0x20 && cur(79, 0);
    W(a"\033[?7h");
    return ok && (vt.mode & VT_AUTOWRAP);
}

static unsigned char t_alt(void) {
    unsigned char ok;
    init();
    W(a"\033[31mmain\033[3;5H");
    W(a"\033[?1049h");
    ok = (vt.mode & VT_ALTSCREEN) && at(0, 0) == 0x20 && (vt.altp[0] | vt.altp[1] | vt.altp[2]);
    W(a"\033[Halt\033[9;9H");
    W(a"\033[?1049l");
    /* the main screen, its colour and the cursor back */
    return ok && !(vt.mode & VT_ALTSCREEN) && at(0, 0) == 0x0D && at(3, 0) == 0x0E && col(0, 0) == RED &&
           cur(4, 2) && !(vt.altp[0] | vt.altp[1] | vt.altp[2]);
}

static unsigned char t_lines(void) {
    unsigned char ok;
    init();
    W(a"\033(0lqkx\033(Bq\016q\033)0\016q\017q");
    ok = at(0, 0) == 0x70 && at(1, 0) == 0x40 && at(2, 0) == 0x6E && at(3, 0) == 0x5D && at(4, 0) == 0x11;
    /* SO with G1 still ASCII: q; G1 line drawing: the line; SI: q */
    return ok && at(5, 0) == 0x11 && at(6, 0) == 0x40 && at(7, 0) == 0x11;
}

static unsigned char t_reply(void) {
    unsigned char out[12], n, ok;
    unsigned char k[4];
    init();
    W(a"\033[12;34H\033[6n");
    n = vt_reply(&vt, out);
    ok = n == 8 && memcmp(out, a"\033[12;34R", 8) == 0 && vt_reply(&vt, out) == 0;
    W(a"\033[c\033[5n");
    n = vt_reply(&vt, out);
    ok = ok && n == 11 && memcmp(out, a"\033[?1;2c\033[0n", 11) == 0;
    W(a"\033[?1h");
    ok = ok && vt_key(&vt, 0x91, k) == 3 && memcmp(k, a"\033OA", 3) == 0;
    W(a"\033[?1l");
    return ok && vt_key(&vt, 0x91, k) == 3 && memcmp(k, a"\033[A", 3) == 0;
}

static unsigned char t_screen(void) {
    unsigned char ok, keep = *(volatile unsigned char *)0x0800;
    vt_screen(0x50000UL);
    vt_init(&vt);
    W(a"\033[?25l\033[HZ");
    ok = REG(0xD060) == 0x00 && REG(0xD061) == 0x00 && REG(0xD062) == 0x05 && (REG(0xD063) & 0x0F) == 0 &&
         vt.scr == 0x50000UL && *(unsigned char __far *)0x50000UL == 0x5A &&
         *(volatile unsigned char *)0x0800 == keep;
    vt_screen(0x0800UL);
    return ok;
}

int main(void) {
    OUT[0] = t_chars();
    OUT[1] = t_cursor();
    OUT[2] = t_erase();
    OUT[3] = t_attr();
    OUT[4] = t_wrap();
    OUT[5] = t_ignored();
    OUT[6] = t_key();
    OUT[7] = t_region();
    OUT[8] = t_chars_edit();
    OUT[9] = t_cursor_modes();
    OUT[10] = t_alt();
    OUT[11] = t_lines();
    OUT[12] = t_reply();
    OUT[13] = t_screen();
    OUT[14] = 0xAA;
    REG(0xD031) &= ~0x20;
    REG(0xD069) &= ~0x08;
    textcolor(LIGHT_BLUE);
    bgcolor(BLUE);
    clrscr();
    return 0;
}
