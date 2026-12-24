/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_fire.c — <particle.h>'s preset particle_fire (#757): flames
 * rising from the emitter, white-yellow to red to dark grey over their lives
 * (the default palette's first 16 entries) */
#include <particle.h>

static const unsigned char ramp[6] = {1, 7, 8, 10, 2, 11};

const particle_style_t particle_fire = {
    0x30,                                  /* 3 a frame */
    24, 16,                                /* 24-40 frames */
    64, 10,                                /* up, +- 14 degrees */
    PARTICLE_PX(0.75), PARTICLE_PX(0.5),   /* 0.75-1.25 pixels a frame */
    PARTICLE_PX(0), PARTICLE_PX(-0.0625),  /* rising faster */
    12,                                    /* drag */
    6, 0, ramp,                            /* the ramp over the life */
    PARTICLE_KILL_OFFSCREEN};
