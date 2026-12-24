/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tmpfile.c — a temporary binary read/write stream ("w+b") on drive 8, under
 * a name of tmpnam's; scratched by fclose (a program that never closes it
 * leaves it on the disk). NULL when no name is free or it cannot be opened. */

/* Written for standard C signedness (int results compared with < 0) */
#pragma cc45 signed_default

#include <stdio.h>

/* fclose's (lib/stdlib_asm/stdio_open.s45): the file scratched; a weak
 * no-op in stdio_upd_weak.c without tmpfile */
__fastcall__ void __stdio_tmp_scratch(FILE *fp) {
    remove(fp->name);
}

FILE *tmpfile(void) {
    char name[L_tmpnam];
    FILE *fp;
    if (!tmpnam(name)) return NULL;
    fp = fopen(name, "w+b");
    if (fp) {
        fp->upd_tmp = 1;
    }
    return fp;
}
