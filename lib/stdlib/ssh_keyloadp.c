/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyloadp.c — <ssh.h>'s ssh_key_load_pass (#941): ssh_key_load, and
 * for a key with a passphrase the file read again with the key set
 * (ssh_keypass.c's __ssh_key_setkey) */
#include <errno.h>
#include "ssh_keyint.h"

signed int ssh_key_load_pass(ssh_key_t *k, char *comment, unsigned int csize, const char *file,
                             unsigned char device, const char *pass) {
    signed int r = ssh_key_load(k, comment, csize, file, device);
    if (r && errno == EACCES && !__ssh_key_setkey(pass)) {
        r = ssh_key_load(k, comment, csize, file, device);
        __ssh_kd_unkey();
    }
    return r;
}
