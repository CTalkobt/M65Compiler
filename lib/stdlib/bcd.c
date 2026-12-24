/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bcd.c — packed BCD conversions and text (<bcd.h>, #771) */
#include <bcd.h>

/* the value's bytes as an unsigned long (no conversion) */
static unsigned long bcd_bits(bcd32_t *v) { return *(unsigned long *)v; }

unsigned int __bin2bcd16(unsigned int v) {
    unsigned int r = 0;
    unsigned char s;
    for (s = 0; s < 16; s += 4) {
        r |= (unsigned int)(v % 10) << s;
        v /= 10;
    }
    return r;
}

unsigned long __bin2bcd32(unsigned long v) {
    unsigned long r = 0;
    unsigned char s;
    for (s = 0; s < 32; s += 4) {
        r |= (unsigned long)(v % 10) << s;
        v /= 10;
    }
    return r;
}

unsigned int __bcd2bin16(unsigned int v) {
    unsigned int r = 0;
    signed char s;
    for (s = 12; s >= 0; s -= 4) r = r * 10 + ((v >> s) & 15);
    return r;
}

unsigned long __bcd2bin32(unsigned long v) {
    unsigned long r = 0;
    signed char s;
    for (s = 28; s >= 0; s -= 4) r = r * 10 + ((v >> s) & 15);
    return r;
}

unsigned char __bcd_digit(bcd32_t v, unsigned char n) {
    return (unsigned char)(bcd_bits(&v) >> (4 * n)) & 15;
}

char *bcd_str(char *buf, bcd32_t v, unsigned char digits) {
    unsigned long b = bcd_bits(&v);
    unsigned char i;
    if (digits > 8) digits = 8;
    for (i = 0; i < digits; i++) buf[i] = '0' + (unsigned char)((b >> (4 * (digits - 1 - i))) & 15);
    buf[digits] = 0;
    return buf;
}
