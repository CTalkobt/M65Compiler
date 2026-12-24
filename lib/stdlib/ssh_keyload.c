/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyload.c — <ssh.h>'s ssh_key_load (#938): the private key file read
 * from a drive 64 bytes at a time into stdlib_asm/ssh_keyrd.s45's decoder
 * (#1019; no buffer for the whole file, any length) */
#include <errno.h>
#include <string.h>
#include "ssh_keyint.h"

signed int ssh_key_load(ssh_key_t *k, char *comment, unsigned int csize, const char *file, unsigned char device) {
    static char buf[64];
    fd_t fd = __ssh_key_open(file, device, 0);
    signed int n, r;
    if (fd < 0) return -1;
    __ssh_kd_begin(k, comment, csize);
    while ((n = cbm_read(fd, buf, sizeof buf)) > 0) __ssh_kd_feed(buf, (unsigned int)n);
    cbm_close(fd);
    memset(buf, 0, sizeof buf);
    r = __ssh_kd_end();
    if (n < 0) {
        if (!r) memset(k->seed, 0, 32);
        errno = EIO;
        return -1;
    }
    return r;
}
