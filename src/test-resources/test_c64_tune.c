// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64_tune.c - <audio_tune.h> and <audio_sid.h> on the C64 / C64U (#1302)
//
// The player's SID writes (the shadow, all four chips) over 48 frames, as a
// Fletcher-16, against tune45 trace --mono's (PAL, NTSC from $02A6, and the
// tune coded); sid_detect's chips (-DCHIPS=n: the machine's, run_c64_cases.py's
// machine column maps them) and a voice of each chip found sounding there
// (its oscillator, voice 3 of the chip: the tune's v3 / v6, read back);
// sid_set_bases. Made from this tune by tune45 (convert, convert --coded-all,
// trace --mono [--ntsc] --frames 48):
//
//   wavetable drum noise pulse:-12 pulse:-24 loop 2
//   instrument lead pulse 09 a6 0600 1 2 pwm=-3 vdelay=4 slide=5
//   instrument snare pulse 00 f0 0800 0 0 hr=2 filter=lp+bp res=9 cutoff=3a0 fsweep=-6 table=drum
//   instrument bass saw 05 c8 0800 0 0
//   tune m 2 loop
//   v1: @lead c4:2 eb4:1 ~:3 arp:4,7 g4:30 arp:off c#4:4 r:4
//   v2: @bass c2:4 g2:4 c3:8 bb2:8 r:20
//   v3: @bass e3:44
//   v4: @snare c4:2 r:6 c4:2 r:34
//   v5: @lead g4^3:4 c5:8 r:32
//   v6: @bass c3:44
#include <audio_sid.h>
#include <audio_tune.h>

#ifndef CHIPS
#define CHIPS 1
#endif

#define OUT ((volatile unsigned char *)0xC0C0)
#define R(a) (*(volatile unsigned char *)(a))
#define NF 48
#define WANT_PAL 0x22FD
#define WANT_NTSC 0xA1C3

extern unsigned char __sid_shadow[128];

static const unsigned char tune_plain[146] = {
    1, 6, 0, 2, 3, 17, 20, 0, 79, 0, 100, 0, 113, 0, 118, 0, 129, 0, 141, 0,
    64, 9, 166, 0, 6, 1, 2, 253, 4, 5, 0, 0, 0, 0, 0, 0, 0, 32, 5, 200,
    0, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64, 0, 240, 0, 8, 0,
    0, 0, 0, 0, 2, 57, 160, 3, 250, 71, 0, 3, 1, 128, 0, 64, 244, 64, 232, 129,
    0, 60, 2, 63, 1, 130, 3, 131, 4, 7, 67, 30, 131, 0, 0, 61, 4, 128, 4, 254,
    129, 1, 36, 4, 43, 4, 48, 8, 46, 8, 128, 20, 254, 129, 1, 52, 44, 254, 129, 2,
    60, 2, 128, 6, 60, 2, 128, 34, 254, 129, 0, 132, 3, 3, 67, 4, 72, 8, 128, 32,
    254, 129, 1, 48, 44, 254
};
static const unsigned char tune_coded[206] = {
    33, 6, 0, 2, 3, 17, 163, 0, 178, 0, 186, 0, 192, 0, 194, 0, 199, 0, 204, 0,
    32, 0, 178, 0, 3, 1, 128, 0, 64, 244, 64, 232, 5, 0, 0, 4, 4, 8, 60, 128,
    129, 254, 48, 67, 131, 132, 36, 43, 46, 52, 61, 63, 72, 130, 4, 0, 1, 2, 8, 4,
    2, 8, 1, 3, 6, 20, 30, 32, 34, 44, 2, 1, 2, 1, 0, 2, 0, 0, 1, 2,
    0, 4, 1, 2, 0, 7, 0, 3, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 64,
    9, 166, 2, 5, 0, 32, 5, 200, 0, 0, 0, 64, 0, 240, 0, 0, 2, 2, 0, 6,
    253, 0, 8, 0, 2, 1, 4, 0, 0, 2, 0, 0, 0, 0, 57, 160, 3, 250, 2, 0,
    0, 24, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 2, 1, 1, 1, 1, 80, 93,
    143, 205, 115, 148, 112, 35, 76, 25, 33, 233, 155, 96, 77, 251, 88, 70, 130, 60, 192, 85,
    201, 230, 117, 128, 72, 246
};

static unsigned int run(const unsigned char *t) {
    unsigned char f, i, s1 = 0, s2 = 0;
    unsigned int s;
    sid_init();
    tune_play(t);
    for (f = 0; f < NF; f++) {
        tune_update();
        for (i = 0; i < 128; i++) {
            s = s1 + __sid_shadow[i];
            s1 = (unsigned char)(s % 255);
            s = s2 + s1;
            s2 = (unsigned char)(s % 255);
        }
    }
    return (unsigned int)s2 << 8 | s1;
}

/* voice 3 of the chip at a climbs (its oscillator: the tune's voice there) */
static unsigned char sounding(unsigned int a) {
    unsigned char i, v = 0, w;
    v = R(a + 0x1B);
    for (i = 0; i < 200; i++) {
        w = R(a + 0x1B);
        if (w != v) return 1;
    }
    return 0;
}

static const unsigned int one[1] = {0xD400};

int main(void) {
    unsigned char pal, k, ok;
    unsigned int found[4];
    k = sid_detect();
    OUT[0] = k == CHIPS && sid_chips() == CHIPS;
    OUT[1] = run(tune_plain) == WANT_PAL;
    pal = R(0x02A6);
    R(0x02A6) = 0;
    OUT[2] = run(tune_plain) == WANT_NTSC;
    R(0x02A6) = pal;
    tune_codec();
    OUT[3] = run(tune_coded) == WANT_PAL;
    /* the tune playing on: each chip's voice 3 (v3, v6) sounds there */
    sid_init();
    tune_play(tune_plain);
    for (k = 0; k < 3; k++) tune_update();
    ok = sounding(0xD400);
#if CHIPS > 1
    ok &= sounding(CHIP1);
#endif
    OUT[4] = ok;
    tune_stop();
    /* sid_set_bases: SID 1 alone, then the chips found again */
    sid_set_bases(one, 1);
    ok = sid_chips() == 1;
    k = sid_detect();
    OUT[5] = ok && k == CHIPS;
    OUT[6] = 0xAA;
    return 0;
}
