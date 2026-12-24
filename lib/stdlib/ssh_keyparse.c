/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyparse.c — <ssh.h>'s ssh_key_parse (#938): the private key file's
 * text in memory, through stdlib_asm/ssh_keyrd.s45's decoder (#1019); the
 * text cleared after. */
#include <string.h>
#include "ssh_keyint.h"

signed int ssh_key_parse(ssh_key_t *k, char *text, unsigned int len, char *comment, unsigned int csize) {
    signed int r;
    __ssh_kd_begin(k, comment, csize);
    __ssh_kd_feed(text, len);
    r = __ssh_kd_end();
    memset(text, 0, len);
    return r;
}
