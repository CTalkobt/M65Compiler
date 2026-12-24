/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_sparks.c — <particle.h>'s preset particle_sparks (#757): a burst
 * all round (particle_burst; no rate), falling, bouncing off the emitter's
 * floor, white to yellow to orange to red */
#include <particle.h>

static const unsigned char ramp[4] = {1, 7, 8, 2};

const particle_style_t particle_sparks = {
    0,                                     /* bursts only */
    30, 30,                                /* 30-60 frames */
    64, 128,                               /* all round */
    PARTICLE_PX(0.25), PARTICLE_PX(2.75),  /* 0.25-3 pixels a frame: from near the centre to the
                                              edge (a narrow band of speeds would be a ring) */
    PARTICLE_PX(0), PARTICLE_PX(0.125),    /* gravity */
    3,                                     /* drag */
    4, 0, ramp,
    PARTICLE_KILL_OFFSCREEN | PARTICLE_BOUNCE};
