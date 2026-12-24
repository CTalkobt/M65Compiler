/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bcd.h — packed BCD integers (cc45, #771)
 *
 * __bcd(D)  an unsigned number of D decimal digits (2, 4 or 8), packed two
 *           to a byte, the low digits first: __bcd(4) s = 1250; is $50 $12
 * bcd8_t, bcd16_t, bcd32_t  __bcd(2), __bcd(4), __bcd(8)
 *
 * cc45 knows the types (no include needed; this header comes with them):
 * integer constants are encoded when compiled (more digits than the type
 * holds is an error), a run-time integer converts by __bin2bcd16/32, a BCD
 * value converts to an integer only by a cast ((unsigned)s, __bcd2bin16/32).
 * + - += -= ++ -- add in decimal mode (php / sei / sed ... plp: a MEGA65
 * does not clear D on an interrupt), wrapping at 10^D; comparisons are the
 * bytes' (unsigned); other operators are errors. printf's %x / %lx print
 * the digits.
 */
#pragma once

/* a + b, a - b in decimal mode (cc45 calls them for + - ++ -- on BCD) */
__fastcall__ unsigned char __bcd_add8(unsigned char a, unsigned char b);
__fastcall__ unsigned char __bcd_sub8(unsigned char a, unsigned char b);
__fastcall__ unsigned int __bcd_add16(unsigned int a, unsigned int b);
__fastcall__ unsigned int __bcd_sub16(unsigned int a, unsigned int b);
__fastcall__ unsigned long __bcd_add32(unsigned long a, unsigned long b);
__fastcall__ unsigned long __bcd_sub32(unsigned long a, unsigned long b);
/* an integer to its BCD bytes (modulo 10^4 / 10^8) and back (cc45 calls them
 * for conversions) */
unsigned int __bin2bcd16(unsigned int v);
unsigned long __bin2bcd32(unsigned long v);
unsigned int __bcd2bin16(unsigned int v);
unsigned long __bcd2bin32(unsigned long v);

typedef __bcd(2) bcd8_t;
typedef __bcd(4) bcd16_t;
typedef __bcd(8) bcd32_t;

/* the digits of v as text (PETSCII '0'-'9'), the lowest 'digits' of them
 * (1-8), leading zeros kept, and a 0 after them: buf */
char *bcd_str(char *buf, bcd32_t v, unsigned char digits);
/* digit n of v (0 the lowest) */
unsigned char __bcd_digit(bcd32_t v, unsigned char n);
#define bcd_digit(v, n) __bcd_digit((v), (n))
