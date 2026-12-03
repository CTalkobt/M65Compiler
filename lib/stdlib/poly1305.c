/* poly1305.c — <crypto.h>'s Poly1305 (RFC 8439, #877): the key set (r
 * clamped, s = r + r/4), whole blocks to stdlib_asm/poly_core.s45, the rest
 * kept; at the end h reduced below 2^130 - 5 and the pad added. One message
 * at a time (the state is the core's). */

#include <crypto.h>
#include <string.h>

extern unsigned char __py_h[20], __py_r[16], __py_s[16], __py_hib[4];
__fastcall__ void __py_block(const unsigned char *m);

static unsigned char pad[16], buf[16], have;

__fastcall__ void poly1305_init(const unsigned char key[32]) {
    unsigned long w;
    unsigned char j;
    memcpy(__py_r, key, 16);
    __py_r[3] &= 15;
    __py_r[7] &= 15;
    __py_r[11] &= 15;
    __py_r[15] &= 15;
    __py_r[4] &= 252;
    __py_r[8] &= 252;
    __py_r[12] &= 252;
    for (j = 4; j < 16; j += 4) {
        memcpy(&w, __py_r + j, 4);
        w += w >> 2;
        memcpy(__py_s + j, &w, 4);
    }
    memcpy(pad, key + 16, 16);
    memset(__py_h, 0, 20);
    have = 0;
}

__fastcall__ void poly1305_update(const unsigned char *m, unsigned int len) {
    unsigned char n;
    __py_hib[0] = 1;
    if (have) {
        n = 16 - have;
        if (n > len) n = (unsigned char)len;
        memcpy(buf + have, m, n);
        have += n;
        m += n;
        len -= n;
        if (have < 16) return;
        __py_block(buf);
        have = 0;
    }
    while (len >= 16) {
        __py_block(m);
        m += 16;
        len -= 16;
    }
    if (len) {
        memcpy(buf, m, len);
        have = (unsigned char)len;
    }
}

__fastcall__ void poly1305_finish(unsigned char tag[16]) {
    unsigned char g[17], i, c;
    unsigned int t;
    if (have) {                         /* the last block: a 1 after it, no 2^128 */
        buf[have] = 1;
        memset(buf + have + 1, 0, 15 - have);
        __py_hib[0] = 0;
        __py_block(buf);
        have = 0;
    }
    /* h mod p: h + 5 when that reaches 2^130 */
    c = 5;
    for (i = 0; i < 17; i++) {
        t = (unsigned int)__py_h[i] + c;
        g[i] = (unsigned char)t;
        c = (unsigned char)(t >> 8);
    }
    c = (unsigned char)(0 - ((g[16] >> 2) & 1));     /* $FF: h + 5 reached 2^130, take g (a mask) */
    for (i = 0; i < 16; i++) __py_h[i] = (unsigned char)((g[i] & c) | (__py_h[i] & ~c));
    c = 0;                              /* + the pad, mod 2^128 */
    for (i = 0; i < 16; i++) {
        t = (unsigned int)__py_h[i] + pad[i] + c;
        tag[i] = (unsigned char)t;
        c = (unsigned char)(t >> 8);
    }
}

__fastcall__ void poly1305(unsigned char tag[16], const unsigned char *m, unsigned int len, const unsigned char key[32]) {
    poly1305_init(key);
    poly1305_update(m, len);
    poly1305_finish(tag);
}
