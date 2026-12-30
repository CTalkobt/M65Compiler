/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* input.c — keyboard and joysticks on the MEGA65 (see <input.h>); on the
 * C64 (__C64__) the keys come from the KERNAL's buffer (GETIN), the
 * modifiers from its $028D and the paddles from SID's POT lines */

#include <input.h>
#include <stdio.h>

#define REG(a) (*(volatile unsigned char *)(a))

__regparm unsigned char key_pressed(unsigned char keycode);

/* ============================================================================
 * Keyboard
 * ========================================================================== */

#ifndef __C64__
/* A code from the hardware queue ($D610: ASCII) as cc45 sees characters */
static unsigned char from_queue(unsigned char c) {
    if (c >= 0x41 && c <= 0x5A) return c + 0x80;   /* SHIFT+letter: 'A' is $C1 in cc45 */
    if (c >= 0x61 && c <= 0x7A) return c - 0x20;   /* letter: 'a' is $41 */
    if (c == 0xA3) return 0x5C;                     /* pound */
    if (c == 0xAF) return 0x5E;                     /* up arrow */
    return c;
}
#endif

#ifdef __C64__
unsigned char input_waiting(void) {
    return REG(0x00C6) != 0;
}

unsigned char input_key(void) {
    return REG(0x00C6) ? (unsigned char)getchar() : 0;
}
#else
unsigned char input_waiting(void) {
    return REG(0x00D0) != 0 || REG(0xD610) != 0;
}

unsigned char input_key(void) {
    unsigned char c;
    /* keys a program or BASIC put into the KERNAL's buffer first */
    if (REG(0x00D0)) return (unsigned char)getchar();
    c = REG(0xD610);
    if (!c) return 0;
    REG(0xD610) = 0;                                /* take it from the queue */
    return from_queue(c);
}
#endif

unsigned char input_wait(void) {
    unsigned char c;
    while (!(c = input_key())) ;
    return c;
}

void input_flush(void) {
    while (input_key()) ;
}

unsigned char input_pressed(unsigned char keycode) {
    return key_pressed(keycode);
}

unsigned char input_modifiers(void) {
#ifdef __C64__
    /* $028D: bit 0 SHIFT, 1 C=, 2 CTRL, as $D611's left SHIFT, MEGA, CTRL */
    unsigned char f = REG(0x028D), m = 0;
    if (f & 1) m |= 0x02;
    if (f & 2) m |= 0x08;
    if (f & 4) m |= 0x04;
    return m;
#else
    return REG(0xD611);
#endif
}

/* ============================================================================
 * Joysticks
 * ========================================================================== */

static unsigned char joy_type[2];

void input_joy_type(unsigned char port, unsigned char type) {
    if (port == 1 || port == 2) joy_type[port - 1] = type;
}

/* A paddle line's button: a C64GS-style button ties the line to +5 V (it
 * charges at once: a low reading); a Sega pad pulls its C line to ground
 * when pressed (it never charges: $FF) and drives it high otherwise */
static unsigned char pot_button(unsigned char value, unsigned char type) {
    return type == JOYTYPE_SEGA ? value >= 0x80 : value < 0x80;
}

#ifdef __C64__
/* POT X / Y of a port: CIA 1's port A bits 6 / 7 connect port 1's / 2's
 * paddle lines to SID, which needs about 512 cycles to measure them */
static unsigned char c64_pot(unsigned char port, unsigned char n) {
    unsigned char old, ddr, v, i;
    __asm__("php\n sei");
    old = REG(0xDC00);
    ddr = REG(0xDC02);
    REG(0xDC02) = ddr | 0xC0;
    REG(0xDC00) = (old & 0x3F) | (port == 1 ? 0x40 : 0x80);
    for (i = 0; i < 100; i++) v = REG(0xD419 + n);   /* (settling) */
    v = REG(0xD419 + n);
    REG(0xDC00) = old;
    REG(0xDC02) = ddr;
    __asm__("plp");
    return v;
}
#endif

unsigned char input_paddle(unsigned char port, unsigned char n) {
    if ((port != 1 && port != 2) || n > 1) return 0;
#ifdef __C64__
    return c64_pot(port, n);
#else
    return REG(0xD620 + ((port - 1) << 1) + n);
#endif
}

unsigned char input_joy(unsigned char port) {
    unsigned char bits, type, potx, poty;
    if (port != 1 && port != 2) return 0;
    type = joy_type[port - 1];
    /* no keyboard row selected, so held keys don't show on port 1; with
       interrupts held off (the KERNAL's interrupt writes $DC00 too) */
    __asm__("php\n sei");
    REG(0xDC00) = 0xFF;
    bits = (unsigned char)(~(port == 1 ? REG(0xDC01) : REG(0xDC00)) & 0x1F);
    __asm__("plp");
#ifdef __C64__
    if (type == JOYTYPE_1BUTTON) return bits;
    potx = c64_pot(port, 0);
    poty = c64_pot(port, 1);
#else
    potx = REG(port == 1 ? 0xD620 : 0xD622);
    poty = REG(port == 1 ? 0xD621 : 0xD623);
    if (type == JOYTYPE_1BUTTON) return bits;
#endif
    if (pot_button(potx, type)) bits |= JOY_FIRE2;
    if (type != JOYTYPE_SEGA && pot_button(poty, type)) bits |= JOY_FIRE3;
    return bits;
}
