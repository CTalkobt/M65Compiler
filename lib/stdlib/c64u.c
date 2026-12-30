/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* c64u.c — a C64 Ultimate's turbo and Ultimate Command Interface (#1241;
 * <c64u.h>)
 *
 * The turbo (1541u-documentation config/turbo_mode): $D031 bits 0-3 the
 * speed's index, bit 7 bad lines off; with "TurboEnable Bit", $D030 bit 0
 * switches between 1 MHz and $D031's speed. Off (or "Manual"), $D030 /
 * $D031 are the VIC-II's unused registers, which read $FF.
 *
 * The UCI (uci/core_uci_architecture): $DF1C control / status (status: 7
 * data, 6 status text, 5-4 the state: 00 idle, 01 busy, 10 the last data,
 * 11 more to come; 3 error), $DF1D the command bytes (reads $C9, $49 with
 * the IRQ on), $DF1E the reply's data, $DF1F its status text.
 */
#ifdef __C64__
#include <c64u.h>

#define D030  (*(volatile unsigned char *)0xD030)
#define D031  (*(volatile unsigned char *)0xD031)
#define UCTRL (*(volatile unsigned char *)0xDF1C)
#define UCMD  (*(volatile unsigned char *)0xDF1D)
#define URESP (*(volatile unsigned char *)0xDF1E)
#define USTAT (*(volatile unsigned char *)0xDF1F)

static const unsigned char speeds[16] = {1, 2, 3, 4, 6, 8, 10, 12, 14, 16, 20, 24, 32, 40, 48, 64};

unsigned char c64u_turbo_regs(void) {
    unsigned char v = D031;
    if (v != 0xFF) return 1;
    /* (64 MHz without bad lines reads $FF too: a write of 48 MHz read back) */
    D031 = 0x8E;
    v = D031;
    if (v != 0xFE) return 0;
    D031 = 0x8F;
    return 1;
}

unsigned char c64u_turbo(void) {
    if (!c64u_turbo_regs() || !(D030 & 1)) return 1;
    return speeds[D031 & 15];
}

unsigned char c64u_turbo_set(unsigned char mhz) {
    unsigned char i = 15;
    if (!c64u_turbo_regs()) return 0;
    while (i && speeds[i] > mhz) --i;
    D031 = (D031 & 0x80) | i;
    D030 = i ? 1 : 0;           /* (TurboEnable Bit: on; with the registers alone ignored) */
    return speeds[i];
}

void c64u_badlines(unsigned char on) {
    if (!c64u_turbo_regs()) return;
    D031 = (D031 & 15) | (on ? 0 : 0x80);
}

unsigned char uci_present(void) {
    return (UCMD & 0x7F) == 0x49;
}

int uci_command(const void *cmd, unsigned char len, void *resp, unsigned int max,
                char *status, unsigned char smax) {
    const unsigned char *c = (const unsigned char *)cmd;
    unsigned char *r = (unsigned char *)resp;
    unsigned int n = 0;
    unsigned char s = 0, st, i, b;
    if (!uci_present()) return -1;
    if (UCTRL & 0x30) {                     /* (a command left half done: aborted) */
        UCTRL = 0x04;
        while (UCTRL & 0x30) {}
    }
    if (UCTRL & 0x08) UCTRL = 0x08;
    for (i = 0; i < len; ++i) UCMD = c[i];
    UCTRL = 0x01;
    for (;;) {
        do st = UCTRL; while ((st & 0x30) == 0x10);
        if (st & 0x08) {
            UCTRL = 0x08;
            if (status && smax) status[0] = 0;
            return -1;
        }
        if (!(st & 0x20)) break;
        while (UCTRL & 0x80) {
            b = URESP;
            if (n < max) r[n++] = b;
        }
        while (UCTRL & 0x40) {
            b = USTAT;
            if (status && s + 1 < smax) status[s++] = b;
        }
        UCTRL = 0x02;                       /* (data accepted: the next part, or idle) */
        if ((st & 0x30) != 0x30) break;
    }
    if (status && smax) status[s] = 0;
    return (int)n;
}

int uci_identify(unsigned char target, char *buf, unsigned int max) {
    unsigned char cmd[2];
    int n;
    if (!max) return -1;
    cmd[0] = target;
    cmd[1] = 0x01;
    n = uci_command(cmd, 2, buf, max - 1, 0, 0);
    buf[n < 0 ? 0 : n] = 0;
    return n;
}
#endif
