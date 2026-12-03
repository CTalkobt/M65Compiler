/* crypto_random.c — <crypto.h>'s random bytes for keys (#877)
 *
 * The MEGA65's hardware random number generator (mega65-core's neoTRNG, a
 * ring-oscillator source: $D7EF the next byte, $D7FE bit 7 set while it is
 * not ready) conditioned by SHA-256: each 32 bytes of output are
 *     d = SHA-256(pool | 32 bytes of the generator | clock_us() | count)
 *     out = SHA-256(d | 2), pool = SHA-256(d | 1)
 * so a weak or stuck source alone does not make the output predictable,
 * and the pool carries what earlier calls gathered (an earlier output does
 * not give a later one, nor the pool). The wait for a byte is bounded (an
 * emulator that never sets the generator ready still gets bytes).
 */

#include <crypto.h>
#include <string.h>
#include <time.h>

#define HWRNG (*(volatile unsigned char *)0xD7EF)
#define HWRNG_NOTRDY (*(volatile unsigned char *)0xD7FE)

static unsigned char pool[32];
static unsigned long count;

static unsigned char hw_byte(void) {
    unsigned int guard = 2000;
    while ((HWRNG_NOTRDY & 0x80) && --guard) { }
    return HWRNG;
}

__fastcall__ void crypto_random(unsigned char *buf, unsigned int n) {
    sha256_ctx c;
    unsigned char hw[32], d[32], k, tag;
    unsigned long t;
    while (n) {
        for (k = 0; k < 32; k++) hw[k] = hw_byte();
        t = clock_us();
        sha256_init(&c);
        sha256_update(&c, pool, 32);
        sha256_update(&c, hw, 32);
        sha256_update(&c, &t, 4);
        sha256_update(&c, &count, 4);
        sha256_final(&c, d);
        count++;
        tag = 1;
        sha256_init(&c);
        sha256_update(&c, d, 32);
        sha256_update(&c, &tag, 1);
        sha256_final(&c, pool);
        tag = 2;
        sha256_init(&c);
        sha256_update(&c, d, 32);
        sha256_update(&c, &tag, 1);
        sha256_final(&c, d);
        k = n > 32 ? 32 : (unsigned char)n;
        memcpy(buf, d, k);
        buf += k;
        n -= k;
    }
    memset(hw, 0, 32);
    memset(d, 0, 32);
}
