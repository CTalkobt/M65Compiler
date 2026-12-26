/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keypass.c — <ssh.h>'s ssh_key_parse_pass (#941; ssh_keyloadp.c:
 * ssh_key_load_pass): a private key with a passphrase. The text is decoded twice: the
 * first pass (stdlib_asm/ssh_keyrd.s45) reads the header (the salt, the
 * rounds) and ends in EACCES for such a key; then bcrypt_pbkdf
 * (ssh_keykdf.c) and the second pass, decrypting (ssh_keydec.s45). A key
 * without a passphrase is read in one pass, the passphrase not used. */
#include <errno.h>
#include <string.h>
#include "ssh_keyint.h"

/* after a first pass's EACCES: the key derived and set; 0, or -1 */
signed int __ssh_key_setkey(const char *pass) {
    static unsigned char key[48];
    signed int r;
    if (!pass || !*pass) {
        errno = EACCES;
        return -1;
    }
    if (__ssh_kd_rounds[0] | __ssh_kd_rounds[1]) {  /* over 65535 rounds: days */
        errno = EOPNOTSUPP;
        return -1;
    }
    r = __ssh_key_kdf(pass, __ssh_kd_salt, (unsigned int)__ssh_kd_rounds[2] << 8 | __ssh_kd_rounds[3], key);
    if (!r) __ssh_kd_key(key);
    memset(key, 0, sizeof key);
    return r;
}

signed int ssh_key_parse_pass(ssh_key_t *k, char *text, unsigned int len, char *comment, unsigned int csize,
                              const char *pass) {
    signed int r;
    __ssh_kd_begin(k, comment, csize);
    __ssh_kd_feed(text, len);
    r = __ssh_kd_end();
    if (r && errno == EACCES && !__ssh_key_setkey(pass)) {
        __ssh_kd_begin(k, comment, csize);
        __ssh_kd_feed(text, len);
        r = __ssh_kd_end();
        __ssh_kd_unkey();
    }
    memset(text, 0, len);
    return r;
}
