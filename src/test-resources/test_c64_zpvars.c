// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64_zpvars.c - __zp variables on the C64: those without an initial
// value start at 0 (crt0_c64 fills the program's zero page as BSS is; it
// held BASIC's bytes before), those with one get it (__zp_init)
__zp unsigned int ticks;
static __zp unsigned char history[2] = {7, 9};

#define OUT ((volatile unsigned char *)0xC0C0)

int main(void) {
    unsigned char i;
    OUT[0] = ticks == 0;
    OUT[1] = history[0] == 7 && history[1] == 9;
    for (i = 0; i < 200; i++) {
        ticks += 3;
        history[i & 1] = (unsigned char)ticks;
    }
    OUT[2] = ticks == 600 && history[0] == (597 & 0xFF) && history[1] == (600 & 0xFF);
    OUT[3] = 0xAA;
    return 0;
}
