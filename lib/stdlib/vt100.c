/* vt100.c — a VT100 / xterm terminal on the text screen (<vt100.h>, #913)
 *
 * Bytes as a remote shell sends them, through conio: characters with cputch
 * at the cursor kept here, erasing with cclear / cputch / clrscr, scrolling
 * with conio's (a '\n' at the bottom row). Characters are written in the
 * colour with the attribute bits (textcolor's bits 4-7) and revers; erased
 * cells and the row scrolled in plain. Values are written as numbers, not
 * character constants: cc45's are PETSCII, the stream is ASCII.
 */
#include <vt100.h>
#include <conio.h>
#include <string.h>

#define REG(a) (*(volatile unsigned char *)(a))

#define DEF_FG LIGHT_GRAY

enum { S_TEXT, S_ESC, S_CSI, S_STR, S_STR_ESC, S_SKIP1 };

/* ANSI colours 0-15 as the screen's */
static const unsigned char ansi[16] = {
    DARK_GRAY, RED, GREEN, ORANGE, BLUE, PURPLE, CYAN, LIGHT_GRAY,
    MEDIUM_GRAY, LIGHT_RED, LIGHT_GREEN, YELLOW, LIGHT_BLUE, PURPLE, CYAN, WHITE
};

static void style(vt_t *t) {
    textcolor(t->fg | t->at);
    revers(t->rev);
}

static void plain(vt_t *t) {
    textcolor(t->fg);
    revers(0);
}

/* Down a row; at the bottom the screen scrolls */
static void lf(vt_t *t) {
    if (t->y + 1 < t->h) {
        t->y++;
        return;
    }
    plain(t);
    gotoxy(0, t->h - 1);
    cputc((char)0x0D);
    style(t);
}

/* Columns x0 .. x1 - 1 of row y as spaces (cclear stops before the last
 * cell: at the end of the bottom row it would scroll) */
static void erase(vt_t *t, unsigned char y, unsigned char x0, unsigned char x1) {
    if (x0 >= x1) return;
    plain(t);
    if (x1 - x0 > 1) {
        gotoxy(x0, y);
        cclear(x1 - x0 - 1);
    }
    cputch(x1 - 1, y, ' ');
    style(t);
}

static void erase_rows(vt_t *t, unsigned char y0, unsigned char y1) {
    for (; y0 < y1; y0++) erase(t, y0, 0, t->w);
}

/* ASCII as PETSCII on the lower-case character set */
static unsigned char pet(unsigned char c) {
    if (c >= 0x61 && c <= 0x7A) return c - 0x20;
    if (c >= 0x41 && c <= 0x5A) return c + 0x80;
    switch (c) {
    case 0x5F: return 0xA4;     /* _ : the low bar */
    case 0x60: return 0x27;     /* ` */
    case 0x7B: return 0x28;     /* { */
    case 0x7C: return 0xDD;     /* | : the vertical bar */
    case 0x7D: return 0x29;     /* } */
    case 0x7E: return 0x2D;     /* ~ */
    }
    return c;
}

static void put(vt_t *t, unsigned char c) {
    if (t->wrap) {
        t->wrap = 0;
        t->x = 0;
        lf(t);
    }
    cputch(t->x, t->y, pet(c));
    if (t->x + 1 < t->w) t->x++;
    else t->wrap = 1;
}

static unsigned char clampx(vt_t *t, unsigned int x) {
    return x < t->w ? (unsigned char)x : t->w - 1;
}

static unsigned char clampy(vt_t *t, unsigned int y) {
    return y < t->h ? (unsigned char)y : t->h - 1;
}

static void save(vt_t *t) {
    t->sx = t->x;
    t->sy = t->y;
    t->sfg = t->fg;
    t->sat = t->at;
    t->srev = t->rev;
}

static void restore(vt_t *t) {
    t->x = t->sx;
    t->y = t->sy;
    t->fg = t->sfg;
    t->at = t->sat;
    t->rev = t->srev;
    t->wrap = 0;
    style(t);
}

static void sgr(vt_t *t) {
    unsigned char i, c;
    for (i = 0; i <= t->np; i++) {
        c = t->p[i];
        if (c == 0) {
            t->fg = DEF_FG;
            t->at = 0;
            t->rev = 0;
        } else if (c == 1) t->at |= VT_BOLD;
        else if (c == 4) t->at |= VT_UNDERLINE;
        else if (c == 5 || c == 6) t->at |= VT_BLINK;
        else if (c == 7) t->rev = 1;
        else if (c == 22) t->at &= ~VT_BOLD;
        else if (c == 24) t->at &= ~VT_UNDERLINE;
        else if (c == 25) t->at &= ~VT_BLINK;
        else if (c == 27) t->rev = 0;
        else if (c >= 30 && c <= 37) t->fg = ansi[c - 30];
        else if (c == 39) t->fg = DEF_FG;
        else if (c >= 90 && c <= 97) t->fg = ansi[c - 90 + 8];
        else if (c == 38 || c == 48) {
            /* 38;5;n, 38;2;r;g;b (48: the background, ignored) */
            if (i < t->np && t->p[i + 1] == 5) {
                if (c == 38 && i + 2 <= t->np && t->p[i + 2] < 16) t->fg = ansi[t->p[i + 2]];
                i += 2;
            } else if (i < t->np && t->p[i + 1] == 2) {
                i += 4;
            }
        }
    }
    style(t);
}

static void csi(vt_t *t, unsigned char f) {
    unsigned char a = t->p[0] ? t->p[0] : 1;
    unsigned char b = t->p[1] ? t->p[1] : 1;
    if (t->priv) return;
    switch (f) {
    case 0x41:                  /* A: up */
        t->y = t->y > a ? t->y - a : 0;
        break;
    case 0x42:                  /* B: down */
    case 0x65:                  /* e */
        t->y = clampy(t, (unsigned int)t->y + a);
        break;
    case 0x43:                  /* C: right */
    case 0x61:                  /* a */
        t->x = clampx(t, (unsigned int)t->x + a);
        break;
    case 0x44:                  /* D: left */
        t->x = t->x > a ? t->x - a : 0;
        break;
    case 0x45:                  /* E: rows down, column 0 */
        t->y = clampy(t, (unsigned int)t->y + a);
        t->x = 0;
        break;
    case 0x46:                  /* F: rows up, column 0 */
        t->y = t->y > a ? t->y - a : 0;
        t->x = 0;
        break;
    case 0x47:                  /* G: column */
    case 0x60:                  /* ` */
        t->x = clampx(t, a - 1);
        break;
    case 0x64:                  /* d: row */
        t->y = clampy(t, a - 1);
        break;
    case 0x48:                  /* H: row;column */
    case 0x66:                  /* f */
        t->y = clampy(t, a - 1);
        t->x = clampx(t, b - 1);
        break;
    case 0x4A:                  /* J: erase in the screen */
        if (t->p[0] == 0) {
            erase(t, t->y, t->x, t->w);
            erase_rows(t, t->y + 1, t->h);
        } else if (t->p[0] == 1) {
            erase_rows(t, 0, t->y);
            erase(t, t->y, 0, t->x + 1);
        } else {
            plain(t);
            clrscr();
            style(t);
        }
        return;                 /* (the cursor stays, its wrap too) */
    case 0x4B:                  /* K: erase in the row */
        if (t->p[0] == 0) erase(t, t->y, t->x, t->w);
        else if (t->p[0] == 1) erase(t, t->y, 0, t->x + 1);
        else erase(t, t->y, 0, t->w);
        return;
    case 0x6D:                  /* m: attributes */
        sgr(t);
        return;
    case 0x73:                  /* s */
        save(t);
        return;
    case 0x75:                  /* u */
        restore(t);
        return;
    default:
        return;
    }
    t->wrap = 0;
}

static void esc(vt_t *t, unsigned char c) {
    t->st = S_TEXT;
    switch (c) {
    case 0x5B:                  /* [ */
        memset(t->p, 0, sizeof t->p);
        t->np = 0;
        t->priv = 0;
        t->st = S_CSI;
        break;
    case 0x5D:                  /* ] OSC, P DCS, X SOS, ^ PM, _ APC: to ST / BEL */
    case 0x50:
    case 0x58:
    case 0x5E:
    case 0x5F:
        t->st = S_STR;
        break;
    case 0x28:                  /* ( ) * + # % and a byte: character sets, ... */
    case 0x29:
    case 0x2A:
    case 0x2B:
    case 0x23:
    case 0x25:
        t->st = S_SKIP1;
        break;
    case 0x37:                  /* 7 */
        save(t);
        break;
    case 0x38:                  /* 8 */
        restore(t);
        break;
    case 0x44:                  /* D: index */
        t->wrap = 0;
        lf(t);
        break;
    case 0x45:                  /* E: next line */
        t->wrap = 0;
        t->x = 0;
        lf(t);
        break;
    case 0x4D:                  /* M: up a row */
        t->wrap = 0;
        if (t->y) t->y--;
        break;
    case 0x63:                  /* c: reset */
        vt_init(t);
        break;
    }
}

void vt_putc(vt_t *t, unsigned char c) {
    if (c == 0x18 || c == 0x1A) {           /* CAN, SUB: the sequence ends */
        t->st = S_TEXT;
        return;
    }
    if (c == 0x1B && t->st != S_STR) {
        t->st = S_ESC;
        return;
    }
    switch (t->st) {
    case S_ESC:
        esc(t, c);
        return;
    case S_SKIP1:
        t->st = S_TEXT;
        return;
    case S_STR:
        if (c == 0x07) t->st = S_TEXT;
        else if (c == 0x1B) t->st = S_STR_ESC;
        return;
    case S_STR_ESC:                         /* ESC \ ends it */
        t->st = c == 0x5C ? S_TEXT : S_STR;
        return;
    case S_CSI:
        if (c >= 0x30 && c <= 0x39) {
            unsigned int v = t->p[t->np] * 10u + (c - 0x30);
            t->p[t->np] = v > 255 ? 255 : (unsigned char)v;
        } else if (c == 0x3B || c == 0x3A) {
            if (t->np < sizeof t->p - 1) t->np++;
        } else if (c >= 0x3C && c <= 0x3F) {
            t->priv = 1;                    /* < = > ? */
        } else if (c >= 0x20 && c <= 0x2F) {
            t->priv = 1;                    /* intermediates: not these */
        } else if (c >= 0x40 && c <= 0x7E) {
            t->st = S_TEXT;
            csi(t, c);
        } else if (c < 0x20) {
            break;                          /* a control within: done as it is */
        }
        return;
    }
    if (c >= 0x20 && c < 0x7F) {
        put(t, c);
        return;
    }
    if (c >= 0xC0) {                        /* UTF-8: a character beyond ASCII */
        put(t, 0x3F);
        return;
    }
    switch (c) {
    case 0x0D:                              /* CR */
        t->x = 0;
        t->wrap = 0;
        break;
    case 0x0A:                              /* LF, VT, FF */
    case 0x0B:
    case 0x0C:
        t->wrap = 0;
        lf(t);
        break;
    case 0x08:                              /* BS */
        if (t->x) t->x--;
        t->wrap = 0;
        break;
    case 0x09:                              /* TAB */
        t->x = clampx(t, (unsigned int)(t->x | 7) + 1);
        break;
    }
}

void vt_write(vt_t *t, const unsigned char *s, unsigned int n) {
    while (n--) vt_putc(t, *s++);
}

void vt_init(vt_t *t) {
    unsigned char w, h;
    memset(t, 0, sizeof *t);
    screensize(&w, &h);
    t->w = w;
    t->h = h;
    t->fg = DEF_FG;
    save(t);
    REG(0xD069) |= 0x08;                    /* the lower-case character set */
    REG(0xD031) |= 0x20;                    /* the VIC-III attributes */
    bgcolor(BLACK);
    plain(t);
    clrscr();
}

unsigned char vt_key(unsigned char key, unsigned char *out) {
    unsigned char f;
    if (key >= 0x41 && key <= 0x5A) {       /* a: $41 in cc45 */
        out[0] = key + 0x20;
        return 1;
    }
    if (key >= 0xC1 && key <= 0xDA) {       /* A: $C1 */
        out[0] = key - 0x80;
        return 1;
    }
    f = 0;
    switch (key) {
    case 0x0D: out[0] = 0x0D; return 1;     /* RETURN */
    case 0x14: out[0] = 0x7F; return 1;     /* DEL */
    case 0x91: f = 0x41; break;             /* up */
    case 0x11: f = 0x42; break;             /* down */
    case 0x1D: f = 0x43; break;             /* right */
    case 0x9D: f = 0x44; break;             /* left */
    case 0x13: f = 0x48; break;             /* HOME */
    }
    if (f) {
        out[0] = 0x1B;
        out[1] = 0x5B;
        out[2] = f;
        return 3;
    }
    if (key >= 0xF1 && key <= 0xF4) {       /* F1-F4: ESC O P-S */
        out[0] = 0x1B;
        out[1] = 0x4F;
        out[2] = key - 0xF1 + 0x50;
        return 3;
    }
    if (key && key < 0x80) {
        out[0] = key;
        return 1;
    }
    return 0;
}
