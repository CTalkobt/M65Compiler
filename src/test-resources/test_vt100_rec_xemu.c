/* test_vt100_rec_xemu.c — <vt100.h> against recorded programs (#913)
 *
 * What ls --color, busybox vi and less, vim and nano sent in an 80x25 tmux
 * pane in the OpenSSH test container (TERM=xterm), as
 * src/test/gen_vt100_test.py recorded it (vt100_rec.h): each stream through
 * vt_write, then the screen compared with the one tmux showed for it, cell
 * by cell (screen codes, the reverse bit too), and the colours (with the
 * attribute bits) of the cells that are not spaces by a sum.
 *
 * Results at $C0C0 (01 = pass): [0] ls, [1] vi, [2] vim, [3] nano,
 * [4] less, [5] $AA sentinel. A failure leaves at $C0D0 + 4 * n the first
 * cell that differs (offset low, high, the screen's code, the one wanted).
 */
#include <vt100.h>
#include <conio.h>
#include <string.h>
#include "vt100_rec.h"

#define OUT ((volatile unsigned char *)0xC0C0)
#define DIFF ((volatile unsigned char *)0xC0D0)
#define REG(a) (*(volatile unsigned char *)(a))

static vt_t vt;

static unsigned char check(unsigned char n, const unsigned char *rec, unsigned int len, const unsigned char *want,
                           unsigned int sum) {
    unsigned int i, s = 0;
    unsigned char x, y, v, c;
    vt_init(&vt);
    vt_write(&vt, rec, len);
    vt_write(&vt, a"\033[?25l", 6);
    i = 0;
    for (y = 0; y < 25; y++) {
        for (x = 0; x < 80; x++, i++) {
            v = *(unsigned char __far *)(vt.scr + y * vt.stride + x);
            c = *(unsigned char __far *)(vt.col + y * vt.stride + x);
            if (v != want[i]) {
                DIFF[n * 4] = (unsigned char)i;
                DIFF[n * 4 + 1] = (unsigned char)(i >> 8);
                DIFF[n * 4 + 2] = v;
                DIFF[n * 4 + 3] = want[i];
                return 0;
            }
            if (v != 0x20) s = s * 31 + c + i;
        }
    }
    if (s != sum) {
        DIFF[n * 4] = 0xFF;
        DIFF[n * 4 + 1] = 0xFF;
        DIFF[n * 4 + 2] = (unsigned char)s;
        DIFF[n * 4 + 3] = (unsigned char)(s >> 8);
        return 0;
    }
    return 1;
}

int main(void) {
    OUT[0] = check(0, rec_ls, sizeof rec_ls, scr_ls, SUM_LS);
    OUT[1] = check(1, rec_vi, sizeof rec_vi, scr_vi, SUM_VI);
    OUT[2] = check(2, rec_vim, sizeof rec_vim, scr_vim, SUM_VIM);
    OUT[3] = check(3, rec_nano, sizeof rec_nano, scr_nano, SUM_NANO);
    OUT[4] = check(4, rec_less, sizeof rec_less, scr_less, SUM_LESS);
    OUT[5] = 0xAA;
    vt_write(&vt, a"\033[?1049l", 8);
    REG(0xD031) &= ~0x20;
    REG(0xD069) &= ~0x08;
    textcolor(LIGHT_BLUE);
    bgcolor(BLUE);
    clrscr();
    return 0;
}
