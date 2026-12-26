/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyfile.c — <ssh.h>'s key files written to a drive (#938): the
 * private key (ssh_key_format's text) and the public key's line, sequential
 * files of ASCII; read back by ssh_key_load (ssh_keyload.c; a key
 * ssh-keygen made on a PC too). */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "ssh_keyint.h"

/* the text of a key file: ssh_key_format's longest (a 128-character comment) */
static char text[640];

signed int __ssh_key_write(const char *file, unsigned char device, char *text, signed int n) {
    fd_t fd;
    signed int r = -1;
    if (n >= 0 && (fd = __ssh_key_open(file, device, 1)) >= 0) {
        r = cbm_write(fd, text, n) == n ? (signed int)0 : -1;
        cbm_close(fd);
        if (r || cbm_drive_status(device) >= 20) {
            errno = EIO;
            r = -1;
        }
    }
    if (n > 0) memset(text, 0, n);
    return r;
}

signed int ssh_key_save(const ssh_key_t *k, const char *comment, const char *file, unsigned char device) {
    return __ssh_key_write(file, device, text, ssh_key_format(text, sizeof text, k, comment));
}

signed int ssh_key_save_public(const unsigned char pub[32], const char *comment, const char *file,
                               unsigned char device) {
    signed int n = ssh_key_public_line(text, sizeof text - 1, pub, comment);
    if (n >= 0) text[n++] = 0x0A;
    return __ssh_key_write(file, device, text, n);
}
