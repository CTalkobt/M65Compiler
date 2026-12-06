/* ssh_key.c — <ssh.h>'s Ed25519 key pairs in OpenSSH's forms (#938)
 *
 * ssh_key_generate: 32 bytes from crypto_random (the seed), the public key
 * from it (ed25519_public). ssh_key_public_line: "ssh-ed25519 <base64 of
 * the key's blob> comment", the line authorized_keys and known_hosts take.
 * ssh_key_format / ssh_key_parse: the private key file, OpenSSH's
 * "openssh-key-v1" (PROTOCOL.key) unencrypted, in base64 between its
 * BEGIN / END lines (70 characters a line, as ssh-keygen writes it).
 * Text is ASCII; the comment is cc45's string (PETSCII), its letters
 * converted (ssh.h). */
#include <crypto.h>
#include <errno.h>
#include <ssh.h>
#include <string.h>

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

static unsigned char *putstr(unsigned char *p, const void *s, unsigned int n) {
    p = put32(p, n);
    memcpy(p, s, n);
    return p + n;
}

/* the public key's blob (51 bytes): string "ssh-ed25519", string pub */
static unsigned char *putblob(unsigned char *p, const unsigned char *pub) {
    p = putstr(p, ktype, 11);
    return putstr(p, pub, 32);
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

signed int ssh_key_format(char *out, unsigned int size, const ssh_key_t *k, const char *comment) {
    static unsigned char bin[98 + 131 + CMAX + 8];
    unsigned char *p, *priv;
    unsigned int cl = comment ? strlen(comment) : 0, n, i;
    unsigned char pad = 1;
    if (cl > CMAX) {
        errno = EINVAL;
        return -1;
    }
    memcpy(bin, magic, 15);
    p = putstr(bin + 15, none, 4);     /* cipher */
    p = putstr(p, none, 4);            /* KDF */
    p = put32(p, 0);                   /* its options */
    p = put32(p, 1);                   /* one key */
    p = putblob(put32(p, 51), k->pub);
    priv = p;                          /* its length when known */
    p += 4;
    crypto_random(p, 4);               /* the check words, the same twice */
    memcpy(p + 4, p, 4);
    p = putblob(p + 8, k->pub);
    p = put32(p, 64);
    memcpy(p, k->seed, 32);
    memcpy(p + 32, k->pub, 32);
    p = put32(p + 64, cl);
    p += ascii_copy((char *)p, comment);
    while ((p - priv - 4) & 7) *p++ = pad++;
    put32(priv, p - priv - 4);
    n = p - bin;
    i = (n + 2) / 3 * 4;
    if (size < 36 + i + (i + 69) / 70 + 34 + 1) {
        errno = EMSGSIZE;
        return -1;
    }
    memcpy(out, begin, 36);
    i = 36 + __ssh_b64(out + 36, bin, n, 1);
    memcpy(out + i, end, 34);
    out[i + 34] = 0;
    memset(bin, 0, sizeof bin);        /* the seed */
    return i + 34;
}

static int b64val(unsigned char c) {
    if (c >= 0x41 && c <= 0x5A) return c - 0x41;
    if (c >= 0x61 && c <= 0x7A) return c - 0x61 + 26;
    if (c >= 0x30 && c <= 0x39) return c - 0x30 + 52;
    if (c == 0x2B) return 62;
    if (c == 0x2F) return 63;
    return -1;
}

/* the string at *pp (its 4-byte length, below 64 KB) within end: its
 * address, its length in *len; NULL past the end */
static unsigned char *getstr(unsigned char **pp, unsigned char *lim, unsigned int *len) {
    unsigned char *p = *pp;
    unsigned int n;
    if (lim - p < 4 || p[0] || p[1]) return 0;
    n = (p[2] << 8) | p[3];
    p += 4;
    if (lim - p < n) return 0;
    *pp = p + n;
    *len = n;
    return p;
}

signed int ssh_key_parse(ssh_key_t *k, char *text, unsigned int len, char *comment, unsigned int csize) {
    unsigned char *t = (unsigned char *)text, *lim = t + len, *o, *p, *s, *priv;
    unsigned long v = 0;
    unsigned char nb = 0;
    unsigned int n, i;
    int c;
    /* the BEGIN line */
    for (;;) {
        if (lim - t < 35) goto bad;
        if (!memcmp(t, begin, 35)) break;
        t++;
    }
    t += 35;
    o = (unsigned char *)text;          /* decoded in place, behind t */
    for (; t < lim && *t != 0x2D; t++) {    /* to the END line's '-' */
        if (*t == 0x3D) continue;         /* '=' */
        c = b64val(*t);
        if (c < 0) {
            if (*t <= 0x20) continue;     /* line ends, spaces */
            goto bad;
        }
        v = (v << 6) | c;
        if (++nb == 4) {
            *o++ = (unsigned char)(v >> 16);
            *o++ = (unsigned char)(v >> 8);
            *o++ = (unsigned char)v;
            nb = 0;
        }
    }
    if (nb == 3) {
        *o++ = (unsigned char)(v >> 10);
        *o++ = (unsigned char)(v >> 2);
    } else if (nb == 2)
        *o++ = (unsigned char)(v >> 4);
    lim = o;
    p = (unsigned char *)text;
    if (lim - p < 15 || memcmp(p, magic, 15)) goto bad;
    p += 15;
    if (!(s = getstr(&p, lim, &n))) goto bad;      /* cipher */
    if (n != 4 || memcmp(s, none, 4)) goto unsup;   /* a passphrase: #941 */
    if (!getstr(&p, lim, &n) || !getstr(&p, lim, &n)) goto bad;  /* KDF, options */
    if (lim - p < 4 || p[0] | p[1] | p[2] || p[3] != 1) goto bad;  /* one key */
    p += 4;
    if (!getstr(&p, lim, &n)) goto bad;            /* the public key's blob */
    if (!(priv = getstr(&p, lim, &n))) goto bad;
    lim = priv + n;
    p = priv + 8;
    if (n < 8 || memcmp(priv, priv + 4, 4)) goto bad;  /* check words */
    if (!(s = getstr(&p, lim, &n))) goto bad;
    if (n != 11 || memcmp(s, ktype, 11)) goto unsup;
    if (!(s = getstr(&p, lim, &n)) || n != 32) goto bad;
    memcpy(k->pub, s, 32);
    if (!(s = getstr(&p, lim, &n)) || n != 64 || memcmp(s + 32, k->pub, 32)) goto bad;
    memcpy(k->seed, s, 32);
    if (!(s = getstr(&p, lim, &n))) goto bad;
    if (comment && csize) {
        for (i = 0; i < n && i + 1 < csize; i++) comment[i] = __ssh_petscii(s[i]);
        comment[i] = 0;
    }
    memset(text, 0, len);                   /* the seed */
    return 0;
unsup:
    memset(text, 0, len);
    errno = EOPNOTSUPP;
    return -1;
bad:
    memset(text, 0, len);
    errno = EINVAL;
    return -1;
}
