/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* c64u.h — a C64 Ultimate's turbo and its Ultimate Command Interface
 * (lib/stdlib/c64u.c; #1241)
 *
 * The C64 Ultimate (and the Ultimate 64) runs its 6510 at 1 to 64 MHz, and
 * answers commands at $DF1B-$DF1F: files on its USB storage, network
 * sockets, the hardware's name. Both are turned on in its menu; on another
 * C64 these calls find nothing and say so.
 *
 * The turbo. A program sets the speed only when the menu's Turbo Control is
 * "U64 Turbo Registers" or "TurboEnable Bit" (C64 and Cartridge Settings).
 *
 *   if (c64u_turbo_regs()) c64u_turbo_set(48);   // 48 MHz
 *
 * c64u_turbo_set picks the fastest speed of the Ultimate's table (1 2 3 4 6
 * 8 10 12 14 16 20 24 32 40 48 64 MHz) at or below mhz and returns it (0:
 * the registers are off, nothing set). c64u_turbo gives the speed now: 1
 * when the registers are off (with the menu's "Manual" turbo the CPU may
 * still run faster: a program cannot see that). c64u_badlines(0) lets the
 * CPU run through the VIC-II's bad lines (faster; the screen's timing
 * goes). The CIAs, the SIDs and the raster keep their 1 MHz: code that
 * times itself by counting cycles (a delay loop) runs that much faster,
 * code that waits on a CIA timer or the raster does not.
 *
 * The Ultimate Command Interface (UCI): on with the menu's "Command
 * Interface" (C64 and Cartridge Settings). A command is a target byte (1
 * and 2 DOS, 3 network, 4 control, 5 the software IEC drive, 6 HTTP), a
 * command byte and its arguments, as the Ultimate's documentation lists
 * them (1541u-documentation, uci/); the reply is data and a status text
 * ("00,OK"), in ASCII: compare it with a"..." literals (cc45's plain ones
 * are PETSCII), and write file names and host names in a"..." too.
 *
 *   char name[32];
 *   if (uci_present() && uci_identify(UCI_CONTROL, name, sizeof name) > 0)
 *       ...;                                     // a"CONTROL TARGET V1.1"
 *
 * uci_command sends len bytes and reads the reply: up to max bytes of data
 * into resp, the status into status (smax with its 0; status may be NULL);
 * it returns the reply's length (the bytes stored), -1 when there is no
 * interface or the Ultimate refused the command. It waits for the reply
 * (a network command's can take seconds). The interface sits in the REU's
 * register range ($DF00-$DF0A, mirrored to $DFFF): the REU's own registers
 * are not touched, <reu.h> works beside it.
 */
#ifndef C64U_H
#define C64U_H

#ifndef __C64__
#error "c64u.h is the C64 Ultimate's (cc45 --target=c64)"
#endif

/* the turbo */
unsigned char c64u_turbo_regs(void);                 /* 1: the program can set the speed */
unsigned char c64u_turbo(void);                      /* the MHz now (1 when unknown) */
unsigned char c64u_turbo_set(unsigned char mhz);     /* the MHz set, 0 when the registers are off */
void c64u_badlines(unsigned char on);                /* 0: the CPU runs through bad lines */

/* the Ultimate Command Interface */
#define UCI_DOS1     1
#define UCI_DOS2     2
#define UCI_NETWORK  3
#define UCI_CONTROL  4
#define UCI_SOFTIEC  5
#define UCI_HTTP     6

unsigned char uci_present(void);
int uci_command(const void *cmd, unsigned char len, void *resp, unsigned int max,
                char *status, unsigned char smax);
int uci_identify(unsigned char target, char *buf, unsigned int max);

#endif
