/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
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
 * SHA-512 (FIPS 180-4; #912): sha512_ctx and sha512_init / update / final,
 * or sha512 in one call (stdlib_asm/sha512_core.s45; small, not fast:
 * 0.39 s a KB).
 *
 * Ed25519 (RFC 8032; #912): ed25519_verify(sig, msg, len, pub) is 0 when
 * sig (64 bytes: R, S) is the signature of msg by the public key pub (32
 * bytes), else -1 (also for S not below L or a key that is not a point).
 * On X25519's field (stdlib_asm/ed25519.s45); not constant time (nothing in
 * a verification is secret); about 2.4 s.
 *
 * Ed25519 keys and signatures (RFC 8032; #938, #939): a private key is 32
 * random bytes, its seed (crypto_random); ed25519_public(pub, seed) is its
 * public key (5.1.5), ed25519_sign(sig, msg, len, seed, pub) msg's 64-byte
 * signature (5.1.6) by the key whose public key is pub. Constant time (the
 * scalar multiplication by masks, the reductions mod L too), the work areas
 * cleared at the end; about 3 s each (stdlib_asm/ed25519_sign.s45, 650 bytes,
 * linked only when used).
 *
 * AES-256 in CTR mode (FIPS 197, SP 800-38A; #941): aes256_ctr_init(&c,
 * key, iv) then aes256_ctr_crypt(&c, data, len) any number of times: the
 * keystream xored over data in place (encrypting and decrypting are one);
 * the counter block a 128-bit big-endian number. Small amounts: about 4 ms
 * a 16-byte block (stdlib_asm/aes256.s45, 780 bytes).
 *
 * bcrypt_pbkdf(pass, passlen, salt, saltlen, key, keylen, rounds) (#941):
 * OpenBSD's key derivation, which OpenSSH's private key files take: keylen
 * bytes (1-1024) into key from passlen bytes of passphrase (as they are:
 * ssh.h's functions convert theirs to ASCII) and the salt. 0, or -1: EINVAL
 * (a length or rounds 0, keylen over 1024), ENOMEM (no far memory for
 * Blowfish's 4 KB copy). Slow by design: ceil(keylen / 32) x rounds bcrypt
 * hashes, about 6.1 s each (Blowfish's state as byte planes,
 * stdlib_asm/bcrypt_core.s45: 4.2 KB of state, 1.1 KB of code); an SSH key
 * (48 bytes) takes 2 x rounds hashes: 12 s a round.
 * bcrypt_pbkdf_set_progress(fn): fn (0: none) called after each hash with
 * the hashes done and their total, e.g. to show progress.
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
    unsigned long h[16];
    unsigned char buf[128];
    unsigned char n;
    unsigned long len;
} sha512_ctx;
__fastcall__ void sha512_init(sha512_ctx *c);
__fastcall__ void sha512_update(sha512_ctx *c, const void *data, unsigned int len);
__fastcall__ void sha512_final(sha512_ctx *c, unsigned char out[64]);
__fastcall__ void sha512(unsigned char out[64], const void *data, unsigned int len);

__fastcall__ signed int ed25519_verify(const unsigned char sig[64], const void *msg, unsigned int len,
                                       const unsigned char pub[32]);
__fastcall__ void ed25519_public(unsigned char pub[32], const unsigned char seed[32]);
__fastcall__ void ed25519_sign(unsigned char sig[64], const void *msg, unsigned int len, const unsigned char seed[32],
                               const unsigned char pub[32]);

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

typedef struct {
    unsigned char rk[240];              /* the round keys */
    unsigned char ctr[16];              /* the counter block */
    unsigned char ks[16];               /* its keystream */
    unsigned char n;                    /* the keystream's bytes used */
} aes256_ctr_ctx;
__fastcall__ void aes256_ctr_init(aes256_ctr_ctx *c, const unsigned char key[32], const unsigned char iv[16]);
__fastcall__ void aes256_ctr_crypt(aes256_ctr_ctx *c, unsigned char *data, unsigned int len);

__fastcall__ signed int bcrypt_pbkdf(const void *pass, unsigned int passlen, const unsigned char *salt,
                                     unsigned int saltlen, unsigned char *key, unsigned int keylen,
                                     unsigned int rounds);
void bcrypt_pbkdf_set_progress(void (*fn)(unsigned int done, unsigned int total));

#endif
