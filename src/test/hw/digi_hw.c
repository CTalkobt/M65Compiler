/* digi_hw.c — test_audio_xemu.c's check [6] (<audio_digi.h>, the audio DMA)
 * on a MEGA65: each register it reads back logged against what the test
 * wants (net_log, UDP 6666). The control registers are shown raw: their
 * bit 2 is the read-only sample_valid flag, set once a sample has played
 * since power-on (#971; the test masks it out)
 *
 *     src/test/hw/run_hw.sh src/test/hw/digi_hw.c
 */
#include <audio_digi.h>
#include <net.h>
#include <stdio.h>

#define REG(a) (*(volatile unsigned char *)(a))

static unsigned char samples[256];
static unsigned char got[40], want[40], n;
static unsigned int at[40];
static void rd(unsigned int a, unsigned char w) { at[n] = a; got[n] = REG(a); want[n] = w; n++; }
static unsigned char pl[4];

int main(void) {
    unsigned int i, s = (unsigned int)samples;
    unsigned char before[16];
    for (i = 0; i < 16; i++) before[i] = REG(0xD710 + i);
    for (i = 0; i < 256; i++) samples[i] = (unsigned char)i;
    digi_init();
    rd(0xD711, 0x80);
    pl[0] = digi_playing(0);
    digi_play(1, samples, 200, 8000, 200, DIGI_LOOP);
    rd(0xD730, 0x80 | 0x40 | 0x20 | 2); pl[1] = digi_playing(1);
    rd(0xD731, (unsigned char)s); rd(0xD733, 0); rd(0xD734, 3314 & 0xFF); rd(0xD735, 3314 >> 8); rd(0xD736, 0);
    rd(0xD737, (unsigned char)(s + 200)); rd(0xD738, (unsigned char)((s + 200) >> 8)); rd(0xD739, 200);
    digi_set_volume(1, 50, 30);
    digi_set_rate(1, 16000);
    rd(0xD739, 50); rd(0xD71D, 30); rd(0xD734, 6628 & 0xFF); rd(0xD735, 6628 >> 8);
    digi_play_far(2, 0x40000UL, 100, 11025, 255, DIGI_SIGNED | DIGI_16BIT);
    rd(0xD740, 0x80 | 3); rd(0xD743, 4); rd(0xD747, 100); rd(0xD748, 0);
    digi_stop(1);
    pl[2] = digi_playing(1); pl[3] = digi_playing(2);
    rd(0xD730, 0); rd(0xD740, 0x80 | 3);
    digi_done();
    rd(0xD711, 0);

    if (net_init() || net_dhcp()) return 1;
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- DIGI_HW (samples at $%04X)", s);
    net_log("$D710-$D71F BEFORE: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            before[0], before[1], before[2], before[3], before[4], before[5], before[6], before[7], before[8], before[9],
            before[10], before[11], before[12], before[13], before[14], before[15]);
    for (i = 0; i < n; i++)
        net_log("$%04X: %02X (WANT %02X)%s", at[i], got[i], want[i], got[i] == want[i] ? "" : "  <-- DIFFERS");
    net_log("PLAYING: CH0 %u (WANT 0), CH1 %u (1), AFTER STOP CH1 %u (0), CH2 %u (1)", pl[0], pl[1], pl[2], pl[3]);
    net_log("--END--");
    return 0;
}
