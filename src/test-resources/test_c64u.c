// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64u.c - a C64 Ultimate's turbo and its command interface (#1241)
//
// -DTURBO: the menu's Turbo Control is "U64 Turbo Registers" (the case's
// machine sets it): the speed set and read back, the nearest speed below,
// a loop timed by CIA 1 (its 1 MHz) at 1 and 48 MHz, bad lines off and on.
// -DUCI: the Command Interface is on: the control and DOS targets'
// names, the hardware's, an unknown command's status (ASCII: a"" literals). Without them (a C64,
// or a C64 Ultimate with both off) every call finds nothing. Then the random
// source (#1334): the Ultimate's, or c64u_random's fallback.
#include <c64u.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define CIA1_TA ((volatile unsigned char *)0xDC04)
#define CIA1_CRA (*(volatile unsigned char *)0xDC0E)
#define D031 (*(volatile unsigned char *)0xD031)

#ifdef TURBO
static volatile unsigned int spin;

static unsigned int timed(void) {
    unsigned int t0, t1, i;
    unsigned char cra = CIA1_CRA;
    CIA1_CRA = 0;
    CIA1_TA[0] = 0xFF;
    CIA1_TA[1] = 0xFF;
    CIA1_CRA = 0x11;
    t0 = CIA1_TA[0] | CIA1_TA[1] << 8;
    for (i = 0; i < 1000; i++) spin++;
    t1 = CIA1_TA[0] | CIA1_TA[1] << 8;
    CIA1_CRA = 0;
    CIA1_TA[0] = 0x25;
    CIA1_TA[1] = 0x40;
    CIA1_CRA = cra | 0x10;
    return t0 - t1;
}
#endif

int main(void) {
    char buf[40], status[24];
    int n;
#ifdef TURBO
    unsigned int slow, fast;
    OUT[0] = c64u_turbo_regs() == 1;
    OUT[1] = c64u_turbo_set(48) == 48 && c64u_turbo() == 48;
    OUT[2] = c64u_turbo_set(50) == 48 && c64u_turbo_set(5) == 4 && c64u_turbo() == 4 &&
             c64u_turbo_set(0) == 1 && c64u_turbo() == 1;
    slow = timed();
    c64u_turbo_set(48);
    fast = timed();
    c64u_turbo_set(1);
    OUT[3] = fast * 10 < slow;
    c64u_badlines(0);
    n = D031 & 0x80;
    c64u_badlines(1);
    OUT[4] = n && !(D031 & 0x80);
#else
    OUT[0] = c64u_turbo_regs() == 0;
    OUT[1] = c64u_turbo_set(48) == 0 && c64u_turbo() == 1;
    OUT[2] = 1;
    OUT[3] = 1;
    OUT[4] = 1;
#endif
#ifdef UCI
    OUT[5] = uci_present() == 1;
    n = uci_identify(UCI_CONTROL, buf, sizeof buf);
    OUT[6] = n == 19 && !strcmp(buf, a"CONTROL TARGET V1.1") &&
             uci_identify(UCI_DOS1, buf, sizeof buf) == 20 && !strcmp(buf, a"ULTIMATE-II DOS V1.2") &&
             uci_identify(UCI_CONTROL, buf, 8) == 7 && !strcmp(buf, a"CONTROL");   /* (cut to fit) */
    {
        static const unsigned char hw[3] = {UCI_CONTROL, 0x28, 0};
        static const unsigned char bad[2] = {UCI_CONTROL, 0x77};
        n = uci_command(hw, 3, buf, sizeof buf, status, sizeof status);
        OUT[7] = n == 14 && !memcmp(buf, a"Ultimate 64-II", 14) && !strcmp(status, a"00,OK") &&
                 uci_command(bad, 2, buf, sizeof buf, status, sizeof status) == 0 &&
                 !strcmp(status, a"21,UNKNOWN COMMAND");
    }
#else
    OUT[5] = uci_present() == 0;
    OUT[6] = uci_identify(UCI_CONTROL, buf, sizeof buf) == -1 && buf[0] == 0;
    OUT[7] = 1;
#endif
    {
        /* the random source (#1334): mmemu's Ultimate has no GET_RANDOM, a C64 no
         * interface: the fallback; on an Ultimate with Wi-Fi on, its bytes */
        static unsigned char r1[16], r2[16];
        int u = uci_random(r1, sizeof r1);
        unsigned char c = c64u_random(r1, sizeof r1);
        c64u_random(r2, sizeof r2);
        OUT[8] = ((u == -1 && c == 0) || (u == 16 && c == 1)) && memcmp(r1, r2, sizeof r1) &&
                 c64u_random(r2, 0) == 1;
    }
    OUT[9] = 0xAA;
    return 0;
}
