/* hkdf.c — <crypto.h>'s HKDF with SHA-256 (RFC 5869, #877): Extract (PRK =
 * HMAC(salt, IKM); no salt: 32 zeros) and Expand (T(i) = HMAC(PRK, T(i-1) |
 * info | i), up to 255 * 32 bytes). */

#include <crypto.h>
#include <string.h>

__fastcall__ void hkdf_extract(unsigned char prk[32], const unsigned char *salt, unsigned int salt_len, const unsigned char *ikm,
                  unsigned int ikm_len) {
    static const unsigned char zeros[32];
    if (!salt || !salt_len) {
        salt = zeros;
        salt_len = 32;
    }
    hmac_sha256(prk, salt, salt_len, ikm, ikm_len);
}

__fastcall__ signed int hkdf_expand(unsigned char *okm, unsigned int okm_len, const unsigned char prk[32],
                       const unsigned char *info, unsigned int info_len) {
    hmac_sha256_ctx c;
    unsigned char t[32], i = 0, n;
    if (okm_len > 255 * 32) return -1;
    while (okm_len) {
        hmac_sha256_init(&c, prk, 32);
        if (i) hmac_sha256_update(&c, t, 32);
        hmac_sha256_update(&c, info, info_len);
        i++;
        hmac_sha256_update(&c, &i, 1);
        hmac_sha256_final(&c, t);
        n = okm_len > 32 ? 32 : (unsigned char)okm_len;
        memcpy(okm, t, n);
        okm += n;
        okm_len -= n;
    }
    memset(t, 0, 32);
    return 0;
}
