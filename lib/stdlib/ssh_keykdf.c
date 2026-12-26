/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keykdf.c — a private key file's key from its passphrase (#941):
 * bcrypt_pbkdf's 48 bytes (AES-256's key, its counter block) from the
 * passphrase, its letters converted to ASCII as ssh.h's comments are, and
 * the file's salt and rounds. For ssh_keypass.c (reading) and
 * ssh_keywpass.c (writing). */
#include <crypto.h>
#include <errno.h>
#include <string.h>
#include "ssh_keyint.h"

signed int __ssh_key_kdf(const char *pass, const unsigned char salt[16], unsigned int rounds, unsigned char key[48]) {
    static unsigned char a[SSH_KEY_PASS_MAX];
    unsigned int n = 0;
    signed int r;
    unsigned char c;
    while ((c = (unsigned char)pass[n])) {
        if (n == SSH_KEY_PASS_MAX) {
            memset(a, 0, sizeof a);
            errno = EINVAL;
            return -1;
        }
        if (c >= 0x41 && c <= 0x5A) c += 0x20;          /* PETSCII -> ASCII: the letters */
        else if (c >= 0xC1 && c <= 0xDA) c -= 0x80;
        a[n++] = c;
    }
    r = bcrypt_pbkdf(a, n, salt, 16, key, 48, rounds);
    memset(a, 0, sizeof a);
    return r;
}
