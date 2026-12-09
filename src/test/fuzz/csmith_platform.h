/* csmith_platform.h — Csmith's platform layer for cc45 (#1097):
 * run_csmith.sh copies Csmith's runtime headers and puts this file in
 * place of its platform_generic.h. The program's checksum goes to $C0C0
 * ($C0C0-$C0C3, low byte first; $AA at $C0C4) instead of through printf,
 * which keeps the programs small. Built for the host (gcc, -DCSMITH_HOST)
 * it prints the checksum as Csmith's own platform layer does. */
#ifndef PLATFORM_GENERIC_H
#define PLATFORM_GENERIC_H

static void platform_main_begin(void) {}

#ifdef CSMITH_HOST
#include <stdio.h>
static void platform_main_end(uint32_t crc, int flag) {
    (void)flag;
    printf("checksum = %X\n", (unsigned)crc);
}
#else
static void platform_main_end(uint32_t crc, int flag) {
    volatile unsigned char *out = (volatile unsigned char *)0xC0C0;
    (void)flag;
    out[0] = (unsigned char)crc;
    out[1] = (unsigned char)(crc >> 8);
    out[2] = (unsigned char)(crc >> 16);
    out[3] = (unsigned char)(crc >> 24);
    out[4] = 0xAA;
}
#endif

#endif
