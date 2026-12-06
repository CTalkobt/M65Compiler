#pragma cc45 no_zp_save
/* test_encoding_types_xemu.c - character encodings as types (#778):
 * __petscii / __ascii / __screen qualify char; p"..." s"..." a"..." @"..."
 * (and p'x' s'x' a'x') have those types; plain char mixes with all. The
 * errors (one encoding converted to another) are in test_compiler.sh.
 *
 * Expected at $C0C0: 01 x 12, AA
 */
#include <stdio.h>
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;

typedef __screen char scr_t;            /* a typedef keeps it */
struct label { __petscii char *text; scr_t code; };

__screen char row[4] = s"AB";            /* an array of screen codes */
const __petscii char *name = p"AB";
__ascii char *host = a"ab";
scr_t first = s'A';
char plain[3] = "AB";                    /* plain: from any */

static __screen char *scr_of(__screen char *p) { return p + 1; }
static u8 len(const char *s) { u8 n = 0; while (*s++) n++; return n; }   /* plain: takes all */
static __petscii char up(__petscii char c) { return c; }

static void check(u8 i, u8 ok) { R(i) = ok ? 1 : 0x80 | i; }

void main(void) {
    struct label l = { p"OK", s'K' };
    __screen char buf[3];
    __screen char *sp = row;
    __petscii char c = p'a';
    char any;

    check(0, row[0] == 1 && row[1] == 2);              /* screen codes of A, B */
    check(1, name[0] == 0xC1 && host[0] == 0x61);      /* PETSCII A, ASCII a */
    check(2, first == 1 && l.code == 11);
    check(3, l.text[1] == 0xCB);
    check(4, *scr_of(sp) == 2);
    check(5, len(row) == 2 && len(name) == 2 && len(host) == 2);
    buf[0] = row[1]; buf[1] = s'C'; buf[2] = 0;         /* same encoding */
    check(6, buf[0] == 2 && buf[1] == 3);
    any = row[0];                                       /* to plain */
    buf[0] = any;                                       /* from plain */
    check(7, buf[0] == 1);
    check(8, up(c) == 0x41 && up('B') == 'B');
    buf[0] = (__screen char)(c - 0x40);                 /* a cast converts */
    check(9, buf[0] == 1);
    sp = (__screen char *)plain;
    check(10, sp[0] == plain[0]);
    check(11, (char *)name != (char *)row);             /* compared through casts */
    R(12) = 0xAA;
}
