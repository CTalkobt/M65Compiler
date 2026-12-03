/* hmac_sha256.c — <crypto.h>'s HMAC-SHA256 (RFC 2104, #877): a key over 64
 * bytes is hashed first; the inner hash of (key ^ ipad) and the message,
 * the outer of (key ^ opad) and the inner's digest. */

#include <crypto.h>
#include <string.h>

__fastcall__ void hmac_sha256_init(hmac_sha256_ctx *c, const unsigned char *key, unsigned int key_len) {
    unsigned char k[64], i;
    memset(k, 0, 64);
    if (key_len > 64) sha256(k, key, key_len);
    else memcpy(k, key, key_len);
    for (i = 0; i < 64; i++) k[i] ^= 0x36;
    sha256_init(&c->inner);
    sha256_update(&c->inner, k, 64);
    for (i = 0; i < 64; i++) k[i] ^= 0x36 ^ 0x5C;
    sha256_init(&c->outer);
    sha256_update(&c->outer, k, 64);
    memset(k, 0, 64);
}

__fastcall__ void hmac_sha256_update(hmac_sha256_ctx *c, const void *data, unsigned int len) {
    sha256_update(&c->inner, data, len);
}

__fastcall__ void hmac_sha256_final(hmac_sha256_ctx *c, unsigned char out[32]) {
    unsigned char d[32];
    sha256_final(&c->inner, d);
    sha256_update(&c->outer, d, 32);
    sha256_final(&c->outer, out);
}

__fastcall__ void hmac_sha256(unsigned char out[32], const unsigned char *key, unsigned int key_len, const void *data,
                 unsigned int len) {
    hmac_sha256_ctx c;
    hmac_sha256_init(&c, key, key_len);
    hmac_sha256_update(&c, data, len);
    hmac_sha256_final(&c, out);
}
