/* test_cbm_xemu.c — the <cbm.h> KERNAL wrappers (__jsr calls through
 * __rom_call) at run time
 *
 * Results at $C0C0 (01 = pass):
 *   [0] cbm_gotoxy + cbm_chrout: the characters in screen RAM there
 *   [1] cbm_wherexy: the cursor after them
 *   [2] cbm_screen: the last column and row of the 80x25 screen (79, 24:
 *       the MEGA65's KERNAL SCREEN)
 *   [3] cbm_stop / cbm_getin: no STOP, no key
 *   [4] a file on the screen (device 3): setlfs, setnam, open, chkout,
 *       chrout to it, clrchn, close; the character where the cursor was
 *   [5] cbm_rdtim: the time of day as 0xHHMMSSTT, packed BCD (the MEGA65
 *       KERNAL's RDTIM: Y hours, X minutes, A seconds, Z tenths, #742)
 *   [6] cbm_rdtim at 12:30 PM (CIA 1's TOD set to $92 30 15 0): 0x1230....,
 *       not the KERNAL's $24 (#908)
 *   [7] ... at 12:30 AM ($12): 0x0030...., not $12
 *   [8] ... at 1:30 PM ($81): 0x1330.... (the KERNAL's conversion)
 *   [9] $AA sentinel
 */
#include <cbm.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define SCREEN ((volatile unsigned char *)0x0800)

/* CIA 1's TOD set to hours (12-hour BCD, bit 7 PM) :30:15.0 and read back
 * by cbm_rdtim: its hours and minutes (0xHHMM) */
static unsigned int tod_at(unsigned char hours) {
    volatile unsigned char *cia = (volatile unsigned char *)0xDC00;
    unsigned long t;
    cia[0x0F] &= 0x7F;                  /* (CRB bit 7 clear: the clock, not the alarm) */
    cia[0x0B] = hours;                  /* (hours first: the clock stops until tenths) */
    cia[0x0A] = 0x30;
    cia[0x09] = 0x15;
    cia[0x08] = 0x00;
    t = cbm_rdtim();
    return (unsigned int)(t >> 16);
}

int main(void) {
    unsigned int pos;
    unsigned char ok;

    cbm_gotoxy(5, 2);                         /* column 5, row 2 */
    cbm_chrout('a');
    cbm_chrout('b');
    OUT[0] = SCREEN[2 * 80 + 5] == 1 && SCREEN[2 * 80 + 6] == 2;
    pos = cbm_wherexy();
    OUT[1] = pos == (7 | (2 << 8));
    OUT[2] = cbm_screen() == (79 | (24 << 8));
    OUT[3] = cbm_stop() == 0 && cbm_getin() == 0;

    ok = 1;
    cbm_gotoxy(10, 4);
    cbm_setlfs(1, 3, 0);
    cbm_setnam("", 0);
    if (cbm_k_open() != 0) ok = 0;
    if (cbm_chkout(1) != 0) ok = 0;
    cbm_chrout('z');
    cbm_clrchn();
    cbm_k_close(1);
    OUT[4] = ok && SCREEN[4 * 80 + 10] == 26;

    {
        unsigned long t = cbm_rdtim();
        unsigned char h = t >> 24, m = t >> 16, s = t >> 8, d = t;
        OUT[5] = (h & 15) <= 9 && h <= 0x23 && (m & 15) <= 9 && m <= 0x59 && (s & 15) <= 9 && s <= 0x59 && d <= 9;
    }

    OUT[6] = tod_at(0x92) == 0x1230;
    OUT[7] = tod_at(0x12) == 0x0030;
    OUT[8] = tod_at(0x81) == 0x1330;
    OUT[9] = 0xAA;
    return 0;
}
