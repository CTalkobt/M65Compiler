/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_smoke.c — <particle.h>'s preset particle_smoke (#757): slow
 * puffs drifting up and spreading (the spread), grey, lighter then fading (the default
 * palette's first 16 entries); above particle_fire, or alone */
#include <particle.h>

static const unsigned char ramp[4] = {12, 15, 12, 11};

const particle_style_t particle_smoke = {
    0x0C,                                  /* 0.75 a frame */
    60, 40,                                /* 60-100 frames */
    64, 16,                                /* up, +- 22 degrees */
    PARTICLE_PX(0.25), PARTICLE_PX(0.375), /* 0.25-0.625 pixels a frame */
    PARTICLE_PX(0), PARTICLE_PX(0),        /* steady (an acceleration adds up: 1/16 is 3.75 pixels a frame after 60 frames) */
    0,                                     /* no drag (slow: v * drag / 256 would be 0) */
    4, 0, ramp,                            /* the ramp over the life */
    PARTICLE_KILL_OFFSCREEN};
