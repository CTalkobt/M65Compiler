/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* particle_rain.c — <particle.h>'s preset particle_rain (#757): drops
 * falling a little slanted, light blue, splashing off the emitter's floor;
 * the program moves the emitter along the top (particle_moveto with a random
 * x each frame) */
#include <particle.h>

static const unsigned char ramp[1] = {14};

const particle_style_t particle_rain = {
    0x20,                                  /* 2 a frame */
    80, 20,                                /* 80-100 frames */
    184, 4,                                /* down and a little left, +- 6 degrees */
    PARTICLE_PX(2.5), PARTICLE_PX(1),      /* 2.5-3.5 pixels a frame */
    PARTICLE_PX(0), PARTICLE_PX(0.0625),   /* falling a little faster */
    0,                                     /* no drag */
    1, 0, ramp,                            /* one colour */
    PARTICLE_KILL_OFFSCREEN | PARTICLE_BOUNCE};
