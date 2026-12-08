/* test_ram_c000_xemu.c — $C000-$CFFF as the program's RAM (#1020; by
 * default, #1090)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the ROM mapped out ($D030 bit 5 clear); a section's initial values
 *       at $C200 read back (RAM, not the ROM's bytes)
 *   [1] a function placed at $C400 runs
 *   [2] the CPU stack is up there (its top moved to $CFFF; -DSTACK8, the
 *       8-bit stack: page 1)
 *   [3] a file written from a buffer at $C200 and read back into $C600
 *       (the KERNAL's disk code, in that ROM, called through __rom_call),
 *       the ROM mapped out again after each call
 *   [4] the KERNAL's interrupt keeps the clock going meanwhile; the bell
 *       (putchar(7): the KERNAL's beep is in that ROM, #1090) returns, the
 *       ROM mapped out again
 *   [5] $AA
 */
#include <mega65.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef STACK8
#pragma cc45 no_stack16
#else
#pragma cc45 stack_size(1024)     /* (the stack's share: $CC00-$CFFF) */
#endif

#pragma section("hidata", 0xC200)
#pragma section("hicode", 0xC400)
#pragma section("hibuf", 0xC600)

#define OUT ((volatile unsigned char *)0xC0C0)
#define N 200

__section("hidata") static unsigned char wbuf[N] = {0x11, 0x22, 0x33, 0x44};
__section("hibuf") static unsigned char rbuf[N] = {0};

__section("hicode") static unsigned int hi_sum(const unsigned char *p, unsigned char n) {
    unsigned int s = 0;
    while (n--) s += *p++;
    return s;
}

static unsigned char rom_out(void) {
    return (VREG_CTRL_A & 0x20) == 0;
}

/* the stack pointer's high byte */
unsigned char stkh;
static unsigned char stack_high(void) {
    asm("tsy\n sty _stkh");
    return stkh;
}

int main(void) {
    unsigned char r[5], i, sph;
    unsigned long t0;
    signed int n;
    fd_t fd;

    memset(r, 0, sizeof r);
    t0 = clock();
    r[0] = rom_out() && wbuf[0] == 0x11 && wbuf[3] == 0x44 && (unsigned int)wbuf == 0xC200;

    for (i = 4; i < N; i++) wbuf[i] = (unsigned char)(i * 7 + 1);
    r[1] = (unsigned int)hi_sum >= 0xC400 && (unsigned int)hi_sum < 0xC600 && hi_sum(wbuf, 4) == 0xAA;

    sph = stack_high();
#ifdef STACK8
    r[2] = sph == 0x01;
#else
    r[2] = sph >= 0xC0 && sph <= 0xCF;
#endif

    r[3] = 0;
    fd = cbm_open_ext(8, "ramtest,s,w", CBM_T_SEQ, 0xFF);
    if (fd >= 0) {
        n = cbm_write(fd, wbuf, N);
        cbm_close(fd);
        fd = cbm_open_ext(8, "ramtest,s,r", CBM_T_SEQ, 0xFF);
        if (n == N && rom_out() && fd >= 0) {
            n = cbm_read(fd, rbuf, N);
            cbm_close(fd);
            r[3] = n == N && rom_out() && !memcmp(rbuf, wbuf, N);
        }
    }

    while (clock() - t0 < 3)
        ;
    putchar(7);
    r[4] = rom_out();

    for (i = 0; i < 5; i++) OUT[i] = r[i];
    OUT[5] = 0xAA;
    return 0;
}
