/* x25519.c — <crypto.h>'s X25519 (RFC 7748, #877): the scalar clamped, the
 * ladder (stdlib_asm/x25519.s45), the result reduced below p */

#include <crypto.h>
#include <string.h>

extern unsigned char __x_k[32], __x_u[32], __x_out[32];
__fastcall__ void __x25519_ladder(void);

/* v (below 2^256 = 2p + 38) reduced below p = 2^255 - 19: p taken off
 * twice when it fits, chosen by a mask (the same work either way) */
static void freeze(unsigned char *out, const unsigned char *v) {
    unsigned char t[32], i, n, b, m;
    unsigned int d;
    memcpy(out, v, 32);
    for (n = 0; n < 2; n++) {
        b = 0;
        for (i = 0; i < 32; i++) {
            d = (unsigned int)out[i] - (i == 0 ? 0xED : i == 31 ? 0x7F : 0xFF) - b;
            t[i] = (unsigned char)d;
            b = (d >> 8) & 1;
        }
        m = (unsigned char)(b - 1);     /* $FF: it fitted (no borrow), take t */
        for (i = 0; i < 32; i++) out[i] = (unsigned char)((t[i] & m) | (out[i] & ~m));
    }
}

__fastcall__ void x25519(unsigned char out[32], const unsigned char scalar[32], const unsigned char u[32]) {
    memcpy(__x_k, scalar, 32);
    __x_k[0] &= 248;
    __x_k[31] &= 127;
    __x_k[31] |= 64;
    memcpy(__x_u, u, 32);
    __x_u[31] &= 127;
    __x25519_ladder();
    freeze(out, __x_out);
}

__fastcall__ void x25519_base(unsigned char out[32], const unsigned char scalar[32]) {
    static const unsigned char nine[32] = {9};
    x25519(out, scalar, nine);
}
