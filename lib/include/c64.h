/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* c64.h — the C64's hardware for cc45 --target=c64: the VIC-II, SID and the
 * two CIAs as register structs, their bits, the colours, the memory map's
 * fixed addresses and the keyboard matrix's key codes (<cbm_keys.h>, for
 * key_pressed())
 *
 *   VIC.border = COLOR_BLACK;           (VIC-II, $D000)
 *   SID.voice[0].ctrl = SID_TRIANGLE | SID_GATE;
 *   CIA1.pra = 0xFF;                    (CIA 1, $DC00; CIA2 at $DD00)
 *
 * The C64's other libraries work through <conio.h> (the 40 x 25 screen),
 * <input.h> (keyboard, joysticks, paddles), <cbm.h> (the KERNAL), <time.h>
 * (the jiffy and time-of-day clocks).
 */

#pragma once

#ifndef __C64__
#error "<c64.h> is the C64's (cc45 --target=c64); the MEGA65's hardware is <mega65.h>"
#endif

#include <cbm_keys.h>

/* ===== Memory map ===== */

#define C64_SCREEN      0x0400  /* the default text screen (the KERNAL's page: $0288) */
#define C64_COLOR_RAM   0xD800  /* colour RAM: 1000 nibbles */
#define C64_SPRITE_PTRS 0x07F8  /* the default screen's sprite pointers (screen + $3F8) */
#define C64_BASIC_ROM   0xA000  /* $A000-$BFFF: BASIC (RAM below it, $01 bit 0) */
#define C64_KERNAL_ROM  0xE000  /* $E000-$FFFF: the KERNAL (RAM below it, $01 bit 1) */

/* The processor port ($01): which ROMs and I/O are seen */
#define C64_PORT        (*(volatile unsigned char *)0x01)
#define C64_PORT_LORAM  0x01    /* BASIC at $A000 */
#define C64_PORT_HIRAM  0x02    /* the KERNAL at $E000 */
#define C64_PORT_CHAREN 0x04    /* I/O (not the character ROM) at $D000 */

/* The KERNAL's variables a program may read */
#define C64_JIFFIES     ((volatile unsigned char *)0x00A0)  /* 3 bytes, big-endian, 60 Hz */
#define C64_KEY_COUNT   (*(volatile unsigned char *)0x00C6) /* keys in the buffer */
#define C64_KEY_BUFFER  ((volatile unsigned char *)0x0277)  /* 10 keys */
#define C64_SCREEN_PAGE (*(volatile unsigned char *)0x0288) /* the text screen's page */
#define C64_SHIFT_FLAGS (*(volatile unsigned char *)0x028D) /* bit 0 SHIFT, 1 C=, 2 CTRL */
#define C64_PAL         (*(volatile unsigned char *)0x02A6) /* 1: PAL, 0: NTSC */

/* ===== Colours ===== */

#define COLOR_BLACK     0
#define COLOR_WHITE     1
#define COLOR_RED       2
#define COLOR_CYAN      3
#define COLOR_PURPLE    4
#define COLOR_GREEN     5
#define COLOR_BLUE      6
#define COLOR_YELLOW    7
#define COLOR_ORANGE    8
#define COLOR_BROWN     9
#define COLOR_LIGHTRED  10
#define COLOR_GRAY1     11
#define COLOR_GRAY2     12
#define COLOR_LIGHTGREEN 13
#define COLOR_LIGHTBLUE 14
#define COLOR_GRAY3     15

/* ===== VIC-II ($D000-$D02E) ===== */

struct vic2_sprite_pos {
    unsigned char x;            /* bits 0-7 ($D010: bit 8) */
    unsigned char y;
};

struct vic2_regs {
    struct vic2_sprite_pos spr[8]; /* $00: sprite positions */
    unsigned char spr_x8;       /* $10: the sprites' x bit 8 */
    unsigned char ctrl1;        /* $11: VIC_RST8 ECM BMM DEN RSEL, y scroll (bits 0-2) */
    unsigned char raster;       /* $12: raster line bits 0-7 (write: the interrupt's) */
    unsigned char lp_x;         /* $13: light pen */
    unsigned char lp_y;         /* $14 */
    unsigned char spr_ena;      /* $15: sprites on */
    unsigned char ctrl2;        /* $16: MCM CSEL, x scroll (bits 0-2) */
    unsigned char spr_exp_y;    /* $17: sprites twice as tall */
    unsigned char addr;         /* $18: screen (bits 4-7) and character / bitmap (bits 1-3) addresses */
    unsigned char irr;          /* $19: interrupts happened (write 1s: acknowledged) */
    unsigned char imr;          /* $1A: interrupts enabled */
    unsigned char spr_bg_prio;  /* $1B: sprites behind the background */
    unsigned char spr_mcolor;   /* $1C: multicolour sprites */
    unsigned char spr_exp_x;    /* $1D: sprites twice as wide */
    unsigned char spr_coll;     /* $1E: sprite-sprite collisions (read clears) */
    unsigned char spr_bg_coll;  /* $1F: sprite-background collisions (read clears) */
    unsigned char border;       /* $20: border colour */
    unsigned char bgcolor0;     /* $21: background colour */
    unsigned char bgcolor1;     /* $22: multicolour / ECM backgrounds */
    unsigned char bgcolor2;     /* $23 */
    unsigned char bgcolor3;     /* $24 */
    unsigned char spr_mcolor0;  /* $25: the multicolour sprites' shared colours */
    unsigned char spr_mcolor1;  /* $26 */
    unsigned char spr_color[8]; /* $27: sprite colours */
};

#define VIC (*(volatile struct vic2_regs *)0xD000)

/* $D011 */
#define VIC_RST8        0x80    /* raster line bit 8 */
#define VIC_ECM         0x40    /* extended colour mode */
#define VIC_BMM         0x20    /* bitmap mode */
#define VIC_DEN         0x10    /* display on */
#define VIC_RSEL        0x08    /* 25 rows (else 24) */
/* $D016 */
#define VIC_MCM         0x10    /* multicolour mode */
#define VIC_CSEL        0x08    /* 40 columns (else 38) */
/* $D019 / $D01A */
#define VIC_IRQ_RASTER  0x01
#define VIC_IRQ_SPR_BG  0x02
#define VIC_IRQ_SPR_SPR 0x04
#define VIC_IRQ_LP      0x08

/* The VIC-II's 16 KB bank: CIA 2's port A bits 0-1, inverted (3: $0000, the
 * default; 0: $C000) */
#define VIC_BANK(n)     (CIA2.pra = (unsigned char)((CIA2.pra & 0xFC) | (3 - ((n) & 3))))
/* $D018 for a screen and a character set (or bitmap) at offsets in the bank */
#define VIC_ADDR(screen, chars) ((unsigned char)((((screen) >> 6) & 0xF0) | (((chars) >> 10) & 0x0E)))

/* ===== SID ($D400-$D41C) ===== */

struct sid_voice {
    unsigned int freq;          /* $00: frequency */
    unsigned int pw;            /* $02: pulse width (12 bits) */
    unsigned char ctrl;         /* $04: SID_ waveform and gate bits */
    unsigned char ad;           /* $05: attack (bits 4-7), decay */
    unsigned char sr;           /* $06: sustain (bits 4-7), release */
};

struct sid_regs {
    struct sid_voice voice[3];  /* $00, $07, $0E */
    unsigned char fc_lo;        /* $15: filter cutoff bits 0-2 */
    unsigned char fc_hi;        /* $16: bits 3-10 */
    unsigned char res_filt;     /* $17: resonance (bits 4-7), SID_FILT* */
    unsigned char mode_vol;     /* $18: SID_LP / BP / HP / MUTE3, volume (bits 0-3) */
    unsigned char pot_x;        /* $19: paddle X (the port CIA 1's port A bits 6-7 pick) */
    unsigned char pot_y;        /* $1A: paddle Y */
    unsigned char osc3;         /* $1B: voice 3's oscillator (noise: random bytes) */
    unsigned char env3;         /* $1C: voice 3's envelope */
};

#define SID (*(volatile struct sid_regs *)0xD400)

#ifndef SID_GATE
#define SID_GATE        0x01
#define SID_SYNC        0x02
#define SID_RINGMOD     0x04
#define SID_TEST        0x08
#define SID_TRIANGLE    0x10
#define SID_SAWTOOTH    0x20
#define SID_PULSE       0x40
#define SID_NOISE       0x80
#define SID_FILT1       0x01
#define SID_FILT2       0x02
#define SID_FILT3       0x04
#define SID_FILT_EXT    0x08
#define SID_LP          0x10
#define SID_BP          0x20
#define SID_HP          0x40
#define SID_MUTE3       0x80
#endif

/* ===== CIA 1 ($DC00: keyboard, joysticks, the KERNAL's interrupt) and
 * CIA 2 ($DD00: the serial bus, the VIC-II's bank, NMI) ===== */

struct cia6526_regs {
    unsigned char pra;          /* $00: port A (CIA 1: keyboard rows out, joystick 2) */
    unsigned char prb;          /* $01: port B (CIA 1: keyboard columns in, joystick 1) */
    unsigned char ddra;         /* $02: port A directions (1 = out) */
    unsigned char ddrb;         /* $03 */
    unsigned char ta_lo;        /* $04: timer A */
    unsigned char ta_hi;        /* $05 */
    unsigned char tb_lo;        /* $06: timer B */
    unsigned char tb_hi;        /* $07 */
    unsigned char tod_10ths;    /* $08: time of day, BCD (reading the hours latches it until the tenths) */
    unsigned char tod_sec;      /* $09 */
    unsigned char tod_min;      /* $0A */
    unsigned char tod_hr;       /* $0B: 1-12, bit 7 PM */
    unsigned char sdr;          /* $0C: serial data */
    unsigned char icr;          /* $0D: interrupts (read: happened, clears; write: CIA_ICR_SET | mask) */
    unsigned char cra;          /* $0E: control A */
    unsigned char crb;          /* $0F: control B */
};

#define CIA1 (*(volatile struct cia6526_regs *)0xDC00)
#define CIA2 (*(volatile struct cia6526_regs *)0xDD00)

#ifndef CIA_ICR_TA
#define CIA_ICR_TA      0x01
#define CIA_ICR_TB      0x02
#define CIA_ICR_ALRM    0x04
#define CIA_ICR_SP      0x08
#define CIA_ICR_FLAG    0x10
#define CIA_ICR_SET     0x80
#define CIA_CRA_START   0x01
#define CIA_CRA_ONESHOT 0x08
#define CIA_CRA_LOAD    0x10
#define CIA_CRA_TODIN   0x80    /* the TOD clock counts 50 Hz (else 60) */
#define CIA_CRB_START   0x01
#define CIA_CRB_ONESHOT 0x08
#define CIA_CRB_LOAD    0x10
#define CIA_CRB_ALARM   0x80    /* TOD writes set the alarm */
#endif

/* Joysticks: the JOY_ bits held (<input.h>'s input_joy() also reads them) */
#ifndef JOY_UP
#define JOY_UP          0x01
#define JOY_DOWN        0x02
#define JOY_LEFT        0x04
#define JOY_RIGHT       0x08
#define JOY_FIRE        0x10
#endif

/* 1 while the key (a KEY_ code of <cbm_keys.h>) is held down: CIA 1's
 * matrix scanned with interrupts off (a joystick shares its lines) */
__regparm unsigned char key_pressed(unsigned char keycode);

/* ===== Interrupt handlers =====
 * An __interrupt function saves the registers and the zero-page bytes it
 * (and what it calls) uses, and ends with RTI. Through the KERNAL's vector:
 *
 *   __interrupt void split(void) {
 *       VIC.irr = VIC_IRQ_RASTER;       (acknowledged)
 *       VIC.border = COLOR_RED;
 *   }
 *   c64_irq_set(split, 0);             (it runs on each IRQ)
 *   c64_raster_irq(100);               (the VIC-II's at line 100, CIA 1's off)
 *   ...
 *   c64_irq_reset();                   (the KERNAL's interrupt back)
 *
 * KERNAL = 1 runs the KERNAL's interrupt after the handler's (the keyboard
 * scan and jiffy clock: once per raster interrupt). With the KERNAL banked
 * out, write the handler's address to $FFFE/$FFFF (the RAM there) instead:
 * the handler is entered from the hardware directly. */
__fastcall__ void c64_irq_set(void (*handler)(void), unsigned char kernal);
__fastcall__ void c64_irq_reset(void);
__fastcall__ void c64_raster_irq(unsigned line);
