/* chacha20_poly1305.c — <crypto.h>'s AEAD_CHACHA20_POLY1305 (RFC 8439 2.8,
 * #877): the one-time Poly1305 key from block 0, the data from block 1;
 * the tag over aad, its padding, the ciphertext, its padding and the two
 * lengths (64 bits each, little-endian). */

#include <crypto.h>
#include <string.h>

static const unsigned char zeros[16];

static void mac(unsigned char tag[16], const unsigned char *aad, unsigned int aad_len, const unsigned char *ct,
                unsigned int len, const unsigned char key[32], const unsigned char nonce[12]) {
    unsigned char otk[32], lens[16];
    memset(otk, 0, 32);
    chacha20(otk, otk, 32, key, nonce, 0);
    poly1305_init(otk);
    poly1305_update(aad, aad_len);
    if (aad_len & 15) poly1305_update(zeros, 16 - (aad_len & 15));
    poly1305_update(ct, len);
    if (len & 15) poly1305_update(zeros, 16 - (len & 15));
    memset(lens, 0, 16);
    lens[0] = (unsigned char)aad_len;
    lens[1] = (unsigned char)(aad_len >> 8);
    lens[8] = (unsigned char)len;
    lens[9] = (unsigned char)(len >> 8);
    poly1305_update(lens, 16);
    poly1305_finish(tag);
    memset(otk, 0, 32);
}

__fastcall__ void chacha20_poly1305_encrypt(unsigned char *ct, unsigned char tag[16], const unsigned char *pt, unsigned int len,
                               const unsigned char *aad, unsigned int aad_len, const unsigned char key[32],
                               const unsigned char nonce[12]) {
    chacha20(ct, pt, len, key, nonce, 1);
    mac(tag, aad, aad_len, ct, len, key, nonce);
}

__fastcall__ signed int chacha20_poly1305_decrypt(unsigned char *pt, const unsigned char *ct, unsigned int len,
                                     const unsigned char tag[16], const unsigned char *aad, unsigned int aad_len,
                                     const unsigned char key[32], const unsigned char nonce[12]) {
    unsigned char t[16], i, d = 0;
    mac(t, aad, aad_len, ct, len, key, nonce);
    for (i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    if (d) return -1;                   /* (pt untouched) */
    chacha20(pt, ct, len, key, nonce, 1);
    return 0;
}
