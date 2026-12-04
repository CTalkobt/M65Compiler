/* vt100.h — a VT100 / xterm terminal on the text screen (lib/stdlib/vt100.c,
 * #913)
 *
 * What a remote shell sends (an <ssh.h> session's ssh_recv, a serial line,
 * telnet) shown through <conio.h>, and the keys turned into what a terminal
 * sends:
 *
 *     vt_t vt;
 *     vt_init(&vt);
 *     for (;;) {
 *         n = ssh_recv(&c, buf, sizeof buf);       (non-blocking: EAGAIN)
 *         if (n > 0) vt_write(&vt, buf, n);
 *         if (kbhit() && (k = vt_key(cgetc(), out)) != 0) ssh_send(&c, out, k);
 *     }
 *
 * Understood (the rest of the sequences read and ignored):
 *   - characters: ASCII, as the nearest PETSCII on the lower-case character
 *     set (\ shows as the pound sign, ^ as the up arrow, { } as ( ), ~ as -,
 *     ` as '); a UTF-8 character beyond ASCII as '?'
 *   - controls: CR, LF / VT / FF (down a row, scrolling at the bottom), BS,
 *     TAB (stops every 8 columns), BEL ignored
 *   - the cursor: CSI A / B / C / D (up, down, right, left), E / F (rows
 *     down / up, column 0), G and ` (column), d (row), H and f (row;column),
 *     s / u and ESC 7 / ESC 8 (save, restore), ESC D (index), ESC E (next
 *     line), ESC M (up a row, at the top staying there), ESC c (reset);
 *     a character written in the last column wraps with the next one
 *   - erasing: CSI J (0 below, 1 above, 2 / 3 all) and K (0 to the end of
 *     the row, 1 to its start, 2 all of it)
 *   - attributes, CSI m: 0 normal, 1 / 22 bold on / off, 4 / 24 underline,
 *     5 / 25 blink, 7 / 27 reverse; 30-37 / 90-97 and 38;5;n (n < 16) the
 *     foreground colour, 39 the default. Bold, underline and blink are the
 *     VIC-III's attributes (as the KERNAL's ESC S, CTRL+B, CTRL+O: colour
 *     RAM bits 6, 7 and 4; vt_init turns them on, $D031 bit 5), reverse is
 *     conio's revers. Text mode has no background per character: 40-49 and
 *     100-107 are ignored.
 * Erased cells are spaces in the colour, without attributes.
 *
 * Not (yet): scroll regions, insert / delete of lines and characters, the
 * alternate screen, DEC line drawing, a visible cursor, the background
 * colours.
 */
#pragma once

/* Attribute bits (colour RAM bits 4-7, as textcolor takes them) */
#define VT_BLINK        0x10
#define VT_BOLD         0x40
#define VT_UNDERLINE    0x80

typedef struct {
    unsigned char x, y;         /* the cursor */
    unsigned char w, h;         /* the screen's size (columns, rows) */
    unsigned char fg;           /* the colour (0-15) */
    unsigned char at;           /* VT_BOLD, VT_UNDERLINE, VT_BLINK */
    unsigned char rev;          /* reverse */
    unsigned char wrap;         /* the last column written: the next character wraps */
    unsigned char st;           /* the parser's state */
    unsigned char np;           /* parameters given (less one) */
    unsigned char priv;         /* a private sequence (CSI ? ...): ignored */
    unsigned char p[8];         /* the parameters (up to 255) */
    unsigned char sx, sy, sfg, sat, srev; /* saved: ESC 7 / CSI s */
} vt_t;

/* The screen as conio has it (its size from screensize): black, the
 * lower-case character set, the VIC-III attributes on, cleared; the cursor
 * at the top left */
void vt_init(vt_t *t);
/* n bytes the other end sent */
void vt_write(vt_t *t, const unsigned char *s, unsigned int n);
/* One byte */
void vt_putc(vt_t *t, unsigned char c);
/* A key as cgetc / input_key give it, as the bytes a terminal sends, in
 * out (4 bytes at least): their count, 0 for a key that sends nothing.
 * Letters as ASCII, RETURN CR, DEL 127, the cursor keys ESC [ A-D, HOME
 * ESC [ H, F1-F4 ESC O P-S, RUN/STOP 3 (CTRL+C), other ASCII as it is.
 * (CTRL+Q, S, T and ] give the cursor down, HOME, DEL and cursor right's
 * codes, so they send those.) */
unsigned char vt_key(unsigned char key, unsigned char *out);
