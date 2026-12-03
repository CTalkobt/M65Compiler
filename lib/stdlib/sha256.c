/* sha256.c — <crypto.h>'s SHA-256 (FIPS 180-4, #877): whole blocks to
 * stdlib_asm/sha_core.s45, the rest kept in the context; at the end the
 * padding (0x80, zeros, the length in bits, big-endian) and the digest's
 * words byte-swapped (the core keeps them little-endian). */

#include <crypto.h>
#include <string.h>

__fastcall__ void __sha_block(unsigned long *h, const unsigned char *block);

static const unsigned long iv[8] = {0x6a09e667UL, 0xbb67ae85UL, 0x3c6ef372UL, 0xa54ff53aUL,
                                    0x510e527fUL, 0x9b05688cUL, 0x1f83d9abUL, 0x5be0cd19UL};

__fastcall__ void sha256_init(sha256_ctx *c) {
    memcpy(c->h, iv, 32);
    c->n = 0;
    c->len = 0;
}

__fastcall__ void sha256_update(sha256_ctx *c, const void *data, unsigned int len) {
    const unsigned char *m = (const unsigned char *)data;
    unsigned char k;
    c->len += len;
    if (c->n) {
        k = 64 - c->n;
        if (k > len) k = (unsigned char)len;
        memcpy(c->buf + c->n, m, k);
        c->n += k;
        m += k;
        len -= k;
        if (c->n < 64) return;
        __sha_block(c->h, c->buf);
        c->n = 0;
    }
    while (len >= 64) {
        __sha_block(c->h, m);
        m += 64;
        len -= 64;
    }
    if (len) {
        memcpy(c->buf, m, len);
        c->n = (unsigned char)len;
    }
}

__fastcall__ void sha256_final(sha256_ctx *c, unsigned char out[32]) {
    unsigned long bits = c->len << 3;
    unsigned char i, *p;
    c->buf[c->n++] = 0x80;
    if (c->n > 56) {
        memset(c->buf + c->n, 0, 64 - c->n);
        __sha_block(c->h, c->buf);
        c->n = 0;
    }
    memset(c->buf + c->n, 0, 59 - c->n);
    c->buf[59] = (unsigned char)(c->len >> 29);     /* the length in bits, big-endian */
    c->buf[60] = (unsigned char)(bits >> 24);
    c->buf[61] = (unsigned char)(bits >> 16);
    c->buf[62] = (unsigned char)(bits >> 8);
    c->buf[63] = (unsigned char)bits;
    __sha_block(c->h, c->buf);
    p = (unsigned char *)c->h;
    for (i = 0; i < 32; i += 4) {
        out[i] = p[i + 3];
        out[i + 1] = p[i + 2];
        out[i + 2] = p[i + 1];
        out[i + 3] = p[i];
    }
}

__fastcall__ void sha256(unsigned char out[32], const void *data, unsigned int len) {
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, data, len);
    sha256_final(&c, out);
}
