/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* reu.h — the RAM Expansion Unit on the C64 (lib/c64/reu.s45; #1305)
 *
 * The CBM 17xx REU at $DF00 (1700, 1764, 1750, an Ultimate cartridge's, a
 * C64 Ultimate's built in, VICE's): RAM beside the C64's 64 KB, moved a
 * byte a cycle while the CPU waits (interrupts too: about 1 ms a KB).
 *
 *   if (reu_init() >= 8) {                  // 64 KB banks: 512 KB or more
 *       far_ptr_t p = far_malloc(1000, BANK4);
 *       far_memcpy_from_local(p, buf, 1000);
 *   }
 *
 * reu_init finds the REU and counts its 64 KB banks (0: none, 256: 16 MB);
 * it writes the first byte of each bank and puts it back (#1421). reu_banks
 * gives the count again.
 * reu_stash / reu_fetch move len bytes from the C64 to the REU's address
 * and back (len 0 moves nothing); the C64's side is the bus as the CPU sees
 * it under $01 (the ROMs and I/O where they are mapped).
 *
 * Once reu_init has found one, memcpy, memmove and memset of 32 bytes or
 * more go through it: the source stashed in the REU's bank 0 and fetched
 * back (memmove's overlap kept), the byte fetched again and again for
 * memset; about 2 cycles a byte for a copy, 1 for a fill (the CPU's loops:
 * 11-16). They go in chunks (reu_chunk: 1 KB at first), so the CPU, and
 * interrupts with it, stops at most about 1 ms at a time. reu_mem(0) turns
 * it off (the CPU's loops again), reu_mem(1) on. Bank 0 is that scratch:
 * reu_stash / reu_fetch there may be overwritten by the next memcpy.
 *
 * <far_ptr.h> and <far_ops.h> work on the REU after reu_init: a far
 * pointer's bank 0 is the C64's RAM, banks 1-255 the REU's at the same
 * address (far_make(BANK4, 0) is the REU's $40000). far_malloc's heap is
 * banks 4 and 5 (needs 512 KB; far_malloc gives NULL past the REU's end);
 * far_read_*, far_write_*, far_memcpy*, far_memset, the far string calls
 * and memcpy / strcpy / ... on far pointers (<far_string.h>) are
 * transfers. __far variables (the CPU's far accesses) are not on the C64.
 */
#ifndef REU_H
#define REU_H

#ifndef __C64__
#error "reu.h is the C64's (cc45 --target=c64): the MEGA65 has far memory of its own"
#endif

__fastcall__ unsigned int reu_init(void);
__fastcall__ unsigned int reu_banks(void);
__fastcall__ void reu_stash(unsigned long reu, const void *c64, unsigned int len);
__fastcall__ void reu_fetch(void *c64, unsigned long reu, unsigned int len);
__fastcall__ void reu_mem(unsigned char on);
__fastcall__ void reu_chunk(unsigned int bytes);     /* 0: 64 KB */

#endif
