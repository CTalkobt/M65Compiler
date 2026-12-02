/* crypto.h — cryptography for the MEGA65 (#877)
 *
 * X25519 (RFC 7748): Diffie-Hellman on Curve25519.
 *   x25519_base(pub, priv)          a public key from 32 random bytes
 *   x25519(shared, priv, peer_pub)  the shared secret
 * The scalar is clamped as the RFC says; the result is the u-coordinate,
 * 32 bytes little-endian. The field arithmetic uses the MEGA65's 32-bit
 * hardware multiplier (stdlib_asm/fe25519.s45). Not constant time yet.
 */
#ifndef _CRYPTO_H
#define _CRYPTO_H

void x25519(unsigned char out[32], const unsigned char scalar[32], const unsigned char u[32]);
void x25519_base(unsigned char out[32], const unsigned char scalar[32]);

#endif
