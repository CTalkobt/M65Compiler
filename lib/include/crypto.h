/* crypto.h — cryptography for the MEGA65 (#877)
 *
 * X25519 (RFC 7748): Diffie-Hellman on Curve25519.
 *   x25519_base(pub, priv)          a public key from 32 random bytes
 *   x25519(shared, priv, peer_pub)  the shared secret
 * The scalar is clamped as the RFC says; the result is the u-coordinate,
 * 32 bytes little-endian. The field arithmetic uses the MEGA65's 32-bit
 * hardware multiplier (stdlib_asm/fe25519.s45); constant time (no branch or
 * index depends on the secret).
 *
 * ChaCha20-Poly1305 (RFC 8439): the AEAD TLS 1.3 uses.
 *   chacha20_poly1305_encrypt(ct, tag, pt, len, aad, aad_len, key, nonce)
 *   chacha20_poly1305_decrypt(pt, ct, len, tag, aad, aad_len, key, nonce)
 *       0, or -1 when the tag is wrong (pt then untouched)
 * and their parts: chacha20 (the keystream xored over the data, from block
 * counter; in place too) and Poly1305 (one message at a time: init, update,
 * finish, or poly1305 in one call). In assembly: stdlib_asm/chacha_core.s45
 * (the block function, the Q register's 32-bit operations) and
 * poly_core.s45 (a block, on the 32-bit multiplier).
 *
 * SHA-256 (FIPS 180-4), HMAC-SHA256 (RFC 2104), HKDF (RFC 5869): a context
 * each (several may run at once, e.g. TLS's transcript hash beside HMACs),
 * or one call; hkdf_expand returns 0, or -1 over 255 * 32 bytes. The
 * compression function is assembly (stdlib_asm/sha_core.s45).
 *
 * crypto_random(buf, n): random bytes for keys, from the MEGA65's hardware
 * random number generator ($D7EF, a ring-oscillator source) conditioned by
 * SHA-256 with a pool kept between calls (stdlib/crypto_random.c).
 */
#ifndef _CRYPTO_H
#define _CRYPTO_H

__fastcall__ void crypto_random(unsigned char *buf, unsigned int n);

__fastcall__ void x25519(unsigned char out[32], const unsigned char scalar[32], const unsigned char u[32]);
__fastcall__ void x25519_base(unsigned char out[32], const unsigned char scalar[32]);

typedef struct {
    unsigned long h[8];
    unsigned char buf[64];
    unsigned char n;
    unsigned long len;
} sha256_ctx;
__fastcall__ void sha256_init(sha256_ctx *c);
__fastcall__ void sha256_update(sha256_ctx *c, const void *data, unsigned int len);
__fastcall__ void sha256_final(sha256_ctx *c, unsigned char out[32]);
__fastcall__ void sha256(unsigned char out[32], const void *data, unsigned int len);

typedef struct {
    sha256_ctx inner, outer;
} hmac_sha256_ctx;
__fastcall__ void hmac_sha256_init(hmac_sha256_ctx *c, const unsigned char *key, unsigned int key_len);
__fastcall__ void hmac_sha256_update(hmac_sha256_ctx *c, const void *data, unsigned int len);
__fastcall__ void hmac_sha256_final(hmac_sha256_ctx *c, unsigned char out[32]);
__fastcall__ void hmac_sha256(unsigned char out[32], const unsigned char *key, unsigned int key_len, const void *data,
                 unsigned int len);

__fastcall__ void hkdf_extract(unsigned char prk[32], const unsigned char *salt, unsigned int salt_len, const unsigned char *ikm,
                  unsigned int ikm_len);
__fastcall__ signed int hkdf_expand(unsigned char *okm, unsigned int okm_len, const unsigned char prk[32],
                       const unsigned char *info, unsigned int info_len);

__fastcall__ void chacha20(unsigned char *out, const unsigned char *in, unsigned int len, const unsigned char key[32],
              const unsigned char nonce[12], unsigned long counter);

__fastcall__ void poly1305_init(const unsigned char key[32]);
__fastcall__ void poly1305_update(const unsigned char *m, unsigned int len);
__fastcall__ void poly1305_finish(unsigned char tag[16]);
__fastcall__ void poly1305(unsigned char tag[16], const unsigned char *m, unsigned int len, const unsigned char key[32]);

__fastcall__ void chacha20_poly1305_encrypt(unsigned char *ct, unsigned char tag[16], const unsigned char *pt, unsigned int len,
                               const unsigned char *aad, unsigned int aad_len, const unsigned char key[32],
                               const unsigned char nonce[12]);
__fastcall__ signed int chacha20_poly1305_decrypt(unsigned char *pt, const unsigned char *ct, unsigned int len,
                                     const unsigned char tag[16], const unsigned char *aad, unsigned int aad_len,
                                     const unsigned char key[32], const unsigned char nonce[12]);

#endif
