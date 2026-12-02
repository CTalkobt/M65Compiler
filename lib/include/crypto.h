/* crypto.h — cryptography for the MEGA65 (#877)
 *
 * X25519 (RFC 7748): Diffie-Hellman on Curve25519.
 *   x25519_base(pub, priv)          a public key from 32 random bytes
 *   x25519(shared, priv, peer_pub)  the shared secret
 * The scalar is clamped as the RFC says; the result is the u-coordinate,
 * 32 bytes little-endian. The field arithmetic uses the MEGA65's 32-bit
 * hardware multiplier (stdlib_asm/fe25519.s45). Not constant time yet.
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
 */
#ifndef _CRYPTO_H
#define _CRYPTO_H

void x25519(unsigned char out[32], const unsigned char scalar[32], const unsigned char u[32]);
void x25519_base(unsigned char out[32], const unsigned char scalar[32]);

void chacha20(unsigned char *out, const unsigned char *in, unsigned int len, const unsigned char key[32],
              const unsigned char nonce[12], unsigned long counter);

void poly1305_init(const unsigned char key[32]);
void poly1305_update(const unsigned char *m, unsigned int len);
void poly1305_finish(unsigned char tag[16]);
void poly1305(unsigned char tag[16], const unsigned char *m, unsigned int len, const unsigned char key[32]);

void chacha20_poly1305_encrypt(unsigned char *ct, unsigned char tag[16], const unsigned char *pt, unsigned int len,
                               const unsigned char *aad, unsigned int aad_len, const unsigned char key[32],
                               const unsigned char nonce[12]);
signed int chacha20_poly1305_decrypt(unsigned char *pt, const unsigned char *ct, unsigned int len,
                                     const unsigned char tag[16], const unsigned char *aad, unsigned int aad_len,
                                     const unsigned char key[32], const unsigned char nonce[12]);

#endif
