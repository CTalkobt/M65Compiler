/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* stdio_upd_weak.c — a '+' stream's positioned I/O when fseek did not link
 * stdlib/stdio_update.c: never positioned, so these are reached only by "r+"
 * writing before its reads reached the end (an overwrite: ESPIPE) */
#include <stdio.h>
#include <errno.h>

/* (what stdio_io.c reads, so that this member is linked: its weak
 * definitions are then the ones used unless fseek's __stdio_upd_enter
 * links stdio_update.c; ln45 pulls the first member that defines a name,
 * #358) */
const unsigned char __stdio_upd_weak = 0;

#pragma weak
__fastcall__ int __stdio_upd_overwrite(FILE *fp) {
    (void)fp;
    errno = ESPIPE;
    return -1;
}

#pragma weak
__fastcall__ int __stdio_upd_getc(FILE *fp) {
    (void)fp;
    return EOF;
}

#pragma weak
__fastcall__ int __stdio_upd_put(FILE *fp, const unsigned char *src, unsigned int n) {
    (void)fp;
    (void)src;
    (void)n;
    return -1;
}

#pragma weak
int __stdio_upd_flush(FILE *fp) {
    (void)fp;
    return 0;
}

#pragma weak
__fastcall__ int __stdio_upd_close(FILE *fp) {
    (void)fp;
    return 0;
}

/* tmpfile.c's: fclose scratching a tmpfile (none without tmpfile) */
#pragma weak
__fastcall__ void __stdio_tmp_scratch(FILE *fp) {
    (void)fp;
}
