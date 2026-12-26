/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_key.c — <ssh.h>'s Ed25519 key pairs in OpenSSH's forms (#938)
 *
 * ssh_key_generate: 32 bytes from crypto_random (the seed), the public key
 * from it (ed25519_public). ssh_key_public_line: "ssh-ed25519 <base64 of
 * the key's blob> comment", the line authorized_keys and known_hosts take.
 * ssh_key_format: the private key file (read by ssh_key_parse, ssh_keyparse.c), OpenSSH's
 * "openssh-key-v1" (PROTOCOL.key) unencrypted, in base64 between its
 * BEGIN / END lines (70 characters a line, as ssh-keygen writes it).
 * Text is ASCII; the comment is cc45's string (PETSCII), its letters
 * converted (ssh.h). */
#include <crypto.h>
#include <errno.h>
#include <ssh.h>
#include <string.h>
#include "ssh_keyint.h"

static const char b64[] = a"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char begin[] = a"-----BEGIN OPENSSH PRIVATE KEY-----\n";
static const char end[] = a"-----END OPENSSH PRIVATE KEY-----\n";
static const char magic[] = a"openssh-key-v1";      /* with its 0: 15 bytes */
static const char ktype[] = a"ssh-ed25519";
static const char none[] = a"none";

/* PETSCII -> ASCII: unshifted letters small, shifted ones capitals */
unsigned char __ssh_ascii(unsigned char c) {
    if (c >= 0x41 && c <= 0x5A) return c + 0x20;
    if (c >= 0xC1 && c <= 0xDA) return c - 0x80;
    return c;
}

/* ASCII -> PETSCII (its inverse for letters) */
unsigned char __ssh_petscii(unsigned char c) {
    if (c >= 0x61 && c <= 0x7A) return c - 0x20;
    if (c >= 0x41 && c <= 0x5A) return c + 0x80;
    return c;
}

static unsigned char *put32(unsigned char *p, unsigned int n) {
    p[0] = 0;
    p[1] = 0;
    p[2] = (unsigned char)(n >> 8);
    p[3] = (unsigned char)n;
    return p + 4;
}

static unsigned char *put_str(unsigned char *p, const void *s, unsigned int n) {
    p = put32(p, n);
    memcpy(p, s, n);
    return p + n;
}

/* the public key's blob (51 bytes): string "ssh-ed25519", string pub */
static unsigned char *putblob(unsigned char *p, const unsigned char *pub) {
    p = put_str(p, ktype, 11);
    return put_str(p, pub, 32);
}

/* n bytes as base64 into out (with '=' padding); wrap: a '\n' after each
 * 70 characters and at the end (0: none). The characters written. */
unsigned int __ssh_b64(char *out, const unsigned char *in, unsigned int n, unsigned char wrap) {
    char *o = out;
    unsigned char col = 0, k;
    unsigned long v;
    while (n) {
        v = (unsigned long)in[0] << 16;
        if (n > 1) v |= (unsigned int)in[1] << 8;
        if (n > 2) v |= in[2];
        for (k = 0; k < 4; k++) {
            *o++ = (k <= (n > 2 ? 3 : n)) ? b64[(unsigned char)(v >> 18) & 63] : '=';
            v <<= 6;
            if (wrap && ++col == 70) {
                *o++ = 0x0A;               /* LF (cc45's '\n' is CR) */
                col = 0;
            }
        }
        if (n < 3) break;
        in += 3;
        n -= 3;
    }
    if (wrap && col) *o++ = 0x0A;               /* LF (cc45's '\n' is CR) */
    return o - out;
}

void ssh_key_generate(ssh_key_t *k) {
    crypto_random(k->seed, 32);
    ed25519_public(k->pub, k->seed);
}

static unsigned int ascii_copy(char *o, const char *s) {
    unsigned int n = 0;
    while (s && s[n]) {
        o[n] = __ssh_ascii(s[n]);
        n++;
    }
    return n;
}

signed int ssh_key_public_line(char *out, unsigned int size, const unsigned char pub[32], const char *comment) {
    unsigned char blob[51];
    unsigned int n = comment ? strlen(comment) : 0;
    if (size < 12 + 68 + 1 + n + 1) {
        errno = EMSGSIZE;
        return -1;
    }
    putblob(blob, pub);
    memcpy(out, ktype, 11);
    out[11] = ' ';
    n = 12 + __ssh_b64(out + 12, blob, 51, 0);
    if (comment && *comment) {
        out[n++] = ' ';
        n += ascii_copy(out + n, comment);
    }
    out[n] = 0;
    return n;
}

#define CMAX 128                      /* the longest comment kept */

static const char aes[] = a"aes256-ctr";
static const char bcrypt[] = a"bcrypt";

/* the file's bytes: the header, a passphrase's 32 more, the private part
 * with a 128-character comment, padding to 16 */
unsigned char __ssh_key_bin[98 + 32 + 131 + CMAX + 16];
unsigned int __ssh_key_priv;

unsigned int __ssh_key_build(const ssh_key_t *k, const char *comment, const unsigned char *kdf) {
    unsigned char *p, *priv;
    unsigned int cl = comment ? strlen(comment) : 0;
    unsigned char pad = 1, block = kdf ? 15 : 7;
    if (cl > CMAX) {
        errno = EINVAL;
        return 0;
    }
    memcpy(__ssh_key_bin, magic, 15);
    if (kdf) {
        p = put_str(__ssh_key_bin + 15, aes, 10);  /* cipher */
        p = put_str(p, bcrypt, 6);                  /* KDF */
        p = put32(p, 24);                          /* its options: string salt, uint32 rounds */
        p = put_str(p, kdf, 16);
        memcpy(p, kdf + 16, 4);
        p += 4;
    } else {
        p = put_str(__ssh_key_bin + 15, none, 4);
        p = put_str(p, none, 4);
        p = put32(p, 0);
    }
    p = put32(p, 1);                   /* one key */
    p = putblob(put32(p, 51), k->pub);
    priv = p;                          /* its length when known */
    p += 4;
    __ssh_key_priv = p - __ssh_key_bin;
    crypto_random(p, 4);               /* the check words, the same twice */
    memcpy(p + 4, p, 4);
    p = putblob(p + 8, k->pub);
    p = put32(p, 64);
    memcpy(p, k->seed, 32);
    memcpy(p + 32, k->pub, 32);
    p = put32(p + 64, cl);
    p += ascii_copy((char *)p, comment);
    while ((p - priv - 4) & block) *p++ = pad++;
    put32(priv, p - priv - 4);
    return p - __ssh_key_bin;
}

unsigned int __ssh_key_text_size(unsigned int n) {
    unsigned int i = (n + 2) / 3 * 4;
    return 36 + i + (i + 69) / 70 + 34 + 1;
}

signed int __ssh_key_text(char *out, unsigned int size, unsigned int n) {
    unsigned int i;
    if (size < __ssh_key_text_size(n)) {
        memset(__ssh_key_bin, 0, sizeof __ssh_key_bin);
        errno = EMSGSIZE;
        return -1;
    }
    memcpy(out, begin, 36);
    i = 36 + __ssh_b64(out + 36, __ssh_key_bin, n, 1);
    memcpy(out + i, end, 34);
    out[i + 34] = 0;
    memset(__ssh_key_bin, 0, sizeof __ssh_key_bin);  /* the seed */
    return i + 34;
}

signed int ssh_key_format(char *out, unsigned int size, const ssh_key_t *k, const char *comment) {
    unsigned int n = __ssh_key_build(k, comment, 0);
    return n ? __ssh_key_text(out, size, n) : -1;
}
