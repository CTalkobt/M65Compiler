/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_irq_exit.c — net_irq's atexit(__net_irq_off) (<net.h>, #882): in C,
 * so the call takes atexit's argument as the library's convention has it
 * (ZP or stack); net_irq.s45 calls this (no parameters: the same in both) */

#include <stdlib.h>

__fastcall__ void __net_irq_off(void);

void __net_irq_atexit(void) {
    atexit(__net_irq_off);
}
