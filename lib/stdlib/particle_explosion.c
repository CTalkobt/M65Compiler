/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_explosion.c — <particle.h>'s preset particle_explosion (#757):
 * a burst (particle_burst; no rate) all round, fast and slowing hard,
 * white to yellow, orange, red and smoke grey over the life */
#include <particle.h>

static const unsigned char ramp[6] = {1, 7, 8, 2, 11, 12};

const particle_style_t particle_explosion = {
    0,                                     /* bursts only */
    16, 24,                                /* 16-40 frames */
    0, 128,                                /* all round */
    PARTICLE_PX(0.25), PARTICLE_PX(3.75),  /* 0.25-4 pixels a frame: filled, not a ring */
    PARTICLE_PX(0), PARTICLE_PX(0.0625),   /* falling a little */
    24,                                    /* drag: slowing hard */
    6, 0, ramp,                            /* the ramp over the life */
    PARTICLE_KILL_OFFSCREEN};
