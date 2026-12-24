/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* vt100.h — a VT100 / xterm terminal on the text screen
 * (lib/stdlib_asm/vt100.s45, #913)
 *
 * What a remote shell sends (an <ssh.h> session's ssh_recv, a serial line,
 * telnet) shown on the text screen conio has, and the keys turned into what
 * a terminal sends:
 *
 *     vt_t vt;
 *     vt_init(&vt);
 *     ssh_shell(&c, "xterm", vt.w, vt.h);
 *     for (;;) {
 *         n = ssh_recv(&c, buf, sizeof buf);       (non-blocking: EAGAIN)
 *         if (n > 0) vt_write(&vt, buf, n);
 *         if ((k = vt_reply(&vt, out)) != 0) ssh_send(&c, out, k);
 *         if (kbhit() && (k = vt_key(&vt, cgetc(), out)) != 0) ssh_send(&c, out, k);
 *     }
 *
 * The screen: the one the VIC-IV shows (its address, colour RAM, row length
 * and size read by vt_init: $D060-$D065, $D058/$D059, $D05E, $D07B; one
 * byte a cell, not CHR16): 80x25, 80x50, 40x25 as conio has them.
 *
 * Understood (the rest of the sequences read and ignored):
 *   - characters: ASCII, as the nearest character of the lower-case set
 *     (\ shows as the pound sign, ^ as the up arrow, { } as ( ), ~ as -,
 *     ` as '); a UTF-8 character beyond ASCII as '?'; DEC's line drawing
 *     (ESC ( 0 / ESC ) 0 with SO / SI; ESC ( B back) as the PETSCII lines
 *     and corners
 *   - controls: CR, LF / VT / FF (down a row, scrolling at the bottom of the
 *     scroll region), BS, TAB (stops every 8 columns), BEL ignored
 *   - the cursor: CSI A / B / C / D (up, down, right, left), E / F (rows
 *     down / up, column 0), G and ` (column), d (row), H and f (row;column),
 *     s / u and ESC 7 / ESC 8 (save, restore: with the attributes and the
 *     character sets), ESC D (index), ESC E (next line), ESC M (reverse
 *     index), ESC c (reset); a character written in the last column wraps
 *     with the next one (CSI ? 7 l: not)
 *   - editing: CSI r (the scroll region), L / M (insert / delete rows),
 *     @ / P / X (insert / delete / erase characters), S / T (scroll up /
 *     down), b (the last character again), J (0 below, 1 above, 2 / 3 all) and K (0 to the end of the row,
 *     1 to its start, 2 all of it)
 *   - attributes, CSI m: 0 normal, 1 / 22 bold on / off, 4 / 24 underline,
 *     5 / 25 blink, 7 / 27 reverse; 30-37 / 90-97 and 38;5;n (n < 16) the
 *     foreground colour, 39 the default. Bold, underline and blink are the
 *     VIC-III's attributes (colour RAM bits 6, 7 and 4, as the KERNAL's;
 *     vt_init turns them on, $D031 bit 5), reverse the screen code's bit 7.
 *     Text mode has no background per character: 40-49 and 100-107 are
 *     ignored. Erased and inserted cells are spaces in the colour, without
 *     attributes.
 *   - modes, CSI ? h / l: 25 the cursor shown (the cell under it reversed
 *     while vt_write is not running), 7 wrapping, 1 the cursor keys'
 *     sequences (ESC O A rather than ESC [ A), 1049 / 1047 / 47 the
 *     alternate screen (the main one kept in far memory, far_malloc'd in
 *     bank 5 or 4, and put back after; without the memory it is cleared)
 *   - answers, for vt_reply: CSI 6 n (the cursor's position), 5 n (status),
 *     CSI c (a VT100 with advanced video: ESC [ ? 1 ; 2 c)
 */
#pragma once

/* Attribute bits (colour RAM bits 4-7) */
#define VT_BLINK        0x10
#define VT_BOLD         0x40
#define VT_UNDERLINE    0x80

/* Modes (vt_t.mode) */
#define VT_CURSOR       0x01    /* the cursor shown (CSI ? 25 h) */
#define VT_AUTOWRAP     0x02    /* wrapping at the end of a row (CSI ? 7 h) */
#define VT_APPKEYS      0x04    /* the cursor keys as ESC O x (CSI ? 1 h) */
#define VT_ALTSCREEN    0x08    /* the alternate screen (CSI ? 1049 h) */

typedef struct {
    unsigned char x, y;         /* the cursor */
    unsigned char w, h;         /* the screen's size (columns, rows) */
    unsigned char top, bot;     /* the scroll region's rows */
    unsigned char fg;           /* the colour (0-15) */
    unsigned char at;           /* VT_BOLD, VT_UNDERLINE, VT_BLINK */
    unsigned char rev;          /* reverse */
    unsigned char wrap;         /* the last column written: the next character wraps */
    unsigned char mode;         /* VT_CURSOR, ... */
    unsigned char cs;           /* bit 0: G0 line drawing, 1: G1, 2: G1 shifted in (SO) */
    unsigned char st;           /* the parser's state */
    unsigned char np;           /* parameters given (less one) */
    unsigned char priv;         /* CSI's private marker ('?') or an intermediate */
    unsigned int p[8];          /* the parameters (up to 9999) */
    unsigned char sx, sy, sfg, sat, srev, scs; /* saved: ESC 7 / CSI s */
    unsigned char cx, cy, shown; /* the cell shown as the cursor */
    unsigned char last;         /* the last character written (CSI b repeats it) */
    unsigned char rlen;         /* an answer waiting (vt_reply) */
    unsigned char reply[12];
    unsigned int stride;        /* bytes from a row to the next */
    unsigned long scr, col;     /* row 0's screen and colour RAM (28-bit) */
    unsigned char altp[3];      /* the main screen kept (a far_ptr_t; 0: none) */
} vt_t;

/* The screen as conio has it: black, the lower-case character set, the
 * VIC-III attributes on, cleared; the cursor at the top left, shown */
/* The screen the VIC-IV shows moved to addr (28 bits: $D060-$D063), e.g. a
 * buffer far_malloc'd in bank 4 or 5 (80 x 25: 2000 bytes), freeing $0800
 * for <ssh.h>'s SSH_LOW_RAM; before vt_init. Colour RAM stays where it is. */
__fastcall__ void vt_screen(unsigned long addr);
__fastcall__ void vt_init(vt_t *t);
/* n bytes the other end sent */
__fastcall__ void vt_write(vt_t *t, const unsigned char *s, unsigned int n);
/* One byte */
__fastcall__ void vt_putc(vt_t *t, unsigned char c);
/* The answer to a query that came (CSI 6 n, CSI c), to be sent back, in
 * out (12 bytes at least): its length, 0 for none (then cleared) */
__fastcall__ unsigned char vt_reply(vt_t *t, unsigned char *out);
/* A key as cgetc / input_key give it, as the bytes a terminal sends, in
 * out (4 bytes at least): their count, 0 for a key that sends nothing.
 * Letters as ASCII, RETURN CR, DEL 127, the cursor keys ESC [ A-D (ESC O
 * A-D in VT_APPKEYS mode), HOME ESC [ H, F1-F4 ESC O P-S, RUN/STOP 3
 * (CTRL+C), other ASCII as it is. (CTRL+Q, S, T and ] give the cursor down,
 * HOME, DEL and cursor right's codes, so they send those.) */
__fastcall__ unsigned char vt_key(const vt_t *t, unsigned char key, unsigned char *out);
