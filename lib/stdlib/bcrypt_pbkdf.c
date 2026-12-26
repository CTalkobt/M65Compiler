/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* bcrypt_pbkdf.c — <crypto.h>'s bcrypt_pbkdf (#941): OpenBSD's key
 * derivation from a passphrase, which OpenSSH's private key files take
 * ("bcrypt": salt and rounds in the file). Each output block is the xor of
 * rounds bcrypt hashes (stdlib_asm/bcrypt_core.s45, about 6.1 s each), the
 * first of SHA-512(salt || count), each next of SHA-512 of the one before;
 * the blocks' bytes interleaved into the key. the function bcrypt_pbkdf_set_progress
 * gives, when set, is called after each hash. */
#include <crypto.h>
#include <errno.h>
#include <string.h>

__fastcall__ unsigned char __bf_hash(const unsigned char sha2pass[64], const unsigned char sha2salt[64],
                                     unsigned char out[32]);

static void (*progress)(unsigned int done, unsigned int total);

void bcrypt_pbkdf_set_progress(void (*fn)(unsigned int done, unsigned int total)) {
    progress = fn;
}

__fastcall__ signed int bcrypt_pbkdf(const void *pass, unsigned int passlen, const unsigned char *salt,
                                     unsigned int saltlen, unsigned char *key, unsigned int keylen,
                                     unsigned int rounds) {
    static sha512_ctx c;
    static unsigned char sp[64], ss[64], tmp[32], out[32], cnt[4];
    unsigned int stride, amt, i, r, done = 0, total, dest, klen = keylen;
    unsigned char count, k;
    signed int ret = 0;
    if (!rounds || !passlen || !saltlen || !keylen || keylen > 1024) {
        errno = EINVAL;
        return -1;
    }
    stride = (keylen + 31) / 32;
    amt = (keylen + stride - 1) / stride;
    total = (keylen + amt - 1) / amt * rounds;
    sha512(sp, pass, passlen);
    for (count = 1; keylen; count++) {
        cnt[3] = count;
        sha512_init(&c);
        sha512_update(&c, salt, saltlen);
        sha512_update(&c, cnt, 4);
        sha512_final(&c, ss);
        for (r = 0; r < rounds; r++) {
            if (r) sha512(ss, tmp, 32);
            if (__bf_hash(sp, ss, tmp)) {
                errno = ENOMEM;
                ret = -1;
                goto out;
            }
            if (r)
                for (k = 0; k < 32; k++) out[k] ^= tmp[k];
            else
                memcpy(out, tmp, 32);
            if (progress) progress(++done, total);
        }
        if (amt > keylen) amt = keylen;
        for (i = 0; i < amt; i++) {
            dest = i * stride + (count - 1);
            if (dest >= klen) break;
            key[dest] = out[i];
        }
        keylen -= amt;
    }
out:
    memset(sp, 0, sizeof sp);
    memset(ss, 0, sizeof ss);
    memset(tmp, 0, sizeof tmp);
    memset(out, 0, sizeof out);
    memset(&c, 0, sizeof c);
    return ret;
}
