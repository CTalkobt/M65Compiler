/* chacha20.c — <crypto.h>'s ChaCha20 (RFC 8439, #877): the state set, the
 * keystream (stdlib_asm/chacha_core.s45) xored over the data a block at a
 * time; in and out may be the same */

#include <crypto.h>
#include <string.h>

extern unsigned char __cc_state[64];
__fastcall__ void __cc_block(void);
__fastcall__ void __cc_xor(unsigned char *out, const unsigned char *in, unsigned char len);

/* "expand 32-byte k" in ASCII (bytes: a PETSCII string would differ) */
static const unsigned char sigma[16] = {0x65, 0x78, 0x70, 0x61, 0x6E, 0x64, 0x20, 0x33,
                                        0x32, 0x2D, 0x62, 0x79, 0x74, 0x65, 0x20, 0x6B};

__fastcall__ void chacha20(unsigned char *out, const unsigned char *in, unsigned int len, const unsigned char key[32],
              const unsigned char nonce[12], unsigned long counter) {
    unsigned char n;
    memcpy(__cc_state, sigma, 16);
    memcpy(__cc_state + 16, key, 32);
    memcpy(__cc_state + 48, &counter, 4);
    memcpy(__cc_state + 52, nonce, 12);
    while (len) {
        n = len > 64 ? 64 : (unsigned char)len;
        __cc_block();
        __cc_xor(out, in, n);
        out += n;
        in += n;
        len -= n;
    }
}
