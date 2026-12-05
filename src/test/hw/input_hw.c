/* input_hw.c — #956's diagnostic: test_input_xemu.c's checks [0]-[2] on a
 * MEGA65 from the program's start (as the test runs them, before anything
 * else), each key input_key gives recorded with the frame it came at, then
 * logged (net_log, UDP 6666) once the network is up
 *
 *     src/test/hw/run_hw.sh src/test/hw/input_hw.c
 */
#include <input.h>
#include <mega65.h>
#include <net.h>
#include <stdio.h>

#define REG(a) (*(volatile unsigned char *)(a))
#define VK(k) ((unsigned char)((((k) & 7) << 3) | ((k) >> 3)))

static unsigned int fr;
static void frames(unsigned char n) {
    while (n--) {
        while (REG(0xD012) != 0xF0) ;
        while (REG(0xD012) == 0xF0) ;
        fr++;
    }
}

static unsigned char ev[64][4], nev;   /* step, key, frame lo, frame hi */
static unsigned char step;

static int key(void) {
    int c = input_key();
    if (nev < 64) { ev[nev][0] = step; ev[nev][1] = c; ev[nev][2] = fr; ev[nev][3] = fr >> 8; nev++; }
    return c;
}

static void tap2(unsigned char mod, unsigned char k) {
    if (mod != 0xFF) REG(0xD616) = VK(mod);
    REG(0xD615) = VK(k);
    frames(3);
    REG(0xD615) = 0x7F;
    REG(0xD616) = 0x7F;
    frames(3);
}

int main(void) {
    static const unsigned char keys[] = { KEY_RETURN, KEY_DELETE, KEY_HOME, KEY_DOWN, KEY_RIGHT, KEY_F1, KEY_STOP, KEY_POUND };
    unsigned char i, w0, w1, w2, k, late = 0;
    int c;
    /* [0] */
    step = 0; input_flush(); key();
    step = 1; tap2(0xFF, KEY_A); key(); key();
    step = 2; tap2(KEY_LSHIFT, KEY_B); key();
    /* [1] */
    for (i = 0; i < sizeof keys; i++) { step = 10 + i; tap2(0xFF, keys[i]); key(); }
    step = 20; tap2(KEY_LSHIFT, KEY_DOWN); key();
    step = 21; tap2(KEY_RSHIFT, KEY_RIGHT); key();
    step = 22; tap2(KEY_LSHIFT, KEY_F1); key();
    /* [2] */
    w0 = input_waiting();
    tap2(0xFF, KEY_X);
    w1 = input_waiting();
    tap2(0xFF, KEY_Y);
    input_flush();
    w2 = input_waiting();
    step = 30; key();
    /* anything arriving later, over 2 s */
    step = 40;
    for (k = 0; k < 100; k++) { frames(1); if ((c = input_key()) != 0 && late < 8) { ev[nev][0] = 40; ev[nev][1] = c; ev[nev][2] = fr; ev[nev][3] = fr >> 8; nev++; late++; } }

    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- INPUT_HW (steps: 0 flushed, 1 A + none, 2 SHIFT-B, 10-17 specials, 20-22 shifted, 30 after flush, 40 late)");
    for (i = 0; i < nev; i++) net_log("STEP %u FRAME %u: KEY %02X", ev[i][0], ev[i][2] | ev[i][3] << 8, ev[i][1]);
    net_log("WAITING: BEFORE X %u, AFTER X %u, AFTER FLUSH %u", w0, w1, w2);
    net_log("--END--");
    return 0;
}
