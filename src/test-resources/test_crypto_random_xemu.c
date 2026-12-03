/* test_crypto_random_xemu.c — <crypto.h>'s crypto_random (#877)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] two calls give different bytes; neither all zeros
 *   [1] 2048 bytes: their 16384 bits about half ones (8192 +- 400), every
 *       byte value but a few seen
 *   [2] lengths 1, 31, 33 and 100 filled exactly (the byte after untouched)
 *   [3] an X25519 key pair each from it: the shared secret the same both ways
 *   [4] $AA sentinel
 * $C0D0: the microseconds 32 bytes took. Printed too.
 */
#include <crypto.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char a[32], b[32], big[2048], seen[256], buf[101];
static unsigned char pa[32], pb[32], sa[32], sb[32], res[4];

int main(void) {
    unsigned int i, ones = 0, kinds = 0;
    unsigned char k, z;
    unsigned long t0, t;
    t0 = clock_us();
    crypto_random(a, 32);
    t = clock_us() - t0;
    crypto_random(b, 32);
    z = 0;
    for (k = 0; k < 32; k++) z |= a[k];
    res[0] = memcmp(a, b, 32) != 0 && z != 0;
    crypto_random(big, sizeof big);
    for (i = 0; i < sizeof big; i++) {
        for (k = big[i]; k; k >>= 1) ones += k & 1;
        seen[big[i]] = 1;
    }
    for (i = 0; i < 256; i++) kinds += seen[i];
    res[1] = ones > 7792 && ones < 8592 && kinds > 240;
    res[2] = 1;
    for (i = 0; i < 4; i++) {
        static const unsigned char lens[4] = {1, 31, 33, 100};
        memset(buf, 0x5A, sizeof buf);
        crypto_random(buf, lens[i]);
        if (buf[lens[i]] != 0x5A) res[2] = 0;
    }
    crypto_random(sa, 32);
    crypto_random(sb, 32);
    x25519_base(pa, sa);
    x25519_base(pb, sb);
    x25519(a, sa, pb);
    x25519(b, sb, pa);
    res[3] = !memcmp(a, b, 32);
    memcpy((void *)OUT, res, 4);
    *(volatile unsigned long *)0xC0D0 = t;
    OUT[4] = 0xAA;
    printf("RESULTS %u %u %u %u; ONES %u OF 16384, %u BYTE VALUES; 32 BYTES IN %lu US\n", res[0], res[1], res[2],
           res[3], ones, kinds, t);
    printf("A: %02X%02X%02X%02X... B: %02X%02X%02X%02X...\n", a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
    return 0;
}
