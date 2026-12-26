/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keywpass.c — <ssh.h>'s ssh_key_format_pass and ssh_key_save_pass
 * (#941): the private key file protected as ssh-keygen does: a random salt,
 * bcrypt_pbkdf's key (ssh_keykdf.c) and AES-256-CTR over the private part
 * (ssh_key.c's bytes). Without a passphrase (NULL or ""), ssh_key_format's
 * text. */
#include <crypto.h>
#include <errno.h>
#include <string.h>
#include "ssh_keyint.h"

signed int ssh_key_format_pass(char *out, unsigned int size, const ssh_key_t *k, const char *comment,
                               const char *pass, unsigned int rounds) {
    static unsigned char kdf[20], key[48];
    static aes256_ctr_ctx c;
    unsigned int n;
    signed int r = -1;
    if (!pass || !*pass) return ssh_key_format(out, size, k, comment);
    if (!rounds) rounds = SSH_KEY_ROUNDS;
    crypto_random(kdf, 16);
    kdf[16] = kdf[17] = 0;
    kdf[18] = (unsigned char)(rounds >> 8);
    kdf[19] = (unsigned char)rounds;
    n = __ssh_key_build(k, comment, kdf);
    if (!n) return -1;
    if (size < __ssh_key_text_size(n)) {      /* before the slow part */
        errno = EMSGSIZE;
    } else if (!__ssh_key_kdf(pass, kdf, rounds, key)) {
        aes256_ctr_init(&c, key, key + 32);
        aes256_ctr_crypt(&c, __ssh_key_bin + __ssh_key_priv, n - __ssh_key_priv);
        r = __ssh_key_text(out, size, n);
    }
    memset(__ssh_key_bin, 0, n);
    memset(key, 0, sizeof key);
    memset(&c, 0, sizeof c);
    return r;
}

signed int ssh_key_save_pass(const ssh_key_t *k, const char *comment, const char *file, unsigned char device,
                             const char *pass, unsigned int rounds) {
    static char text[640];
    return __ssh_key_write(file, device, text, ssh_key_format_pass(text, sizeof text, k, comment, pass, rounds));
}
