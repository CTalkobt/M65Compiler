/* out45.c — the suite's out.h for cc45's harness (#129): print, print_int
 * and print_hex keep the text at $C100 (up to 3 KB, NUL-terminated), where
 * run_bench.py reads the benchmark's results from xemu's memory dump. Not
 * on the screen: a screen that scrolls keeps xemu's -prgexit from seeing
 * READY. (main45.c prints one line.)
 */
#include "out.h"

#ifdef KICKC
#define LOG ((char *)0xC100)
#else
#define LOG ((volatile char *)0xC100)
#endif
#define LOG_MAX 0x0BFF
static unsigned int logLen;

static void log_char(char c) {
    if (logLen < LOG_MAX) {
        LOG[logLen++] = c;
        LOG[logLen] = 0;
    }
}

void print(const char *s) {
    while (*s) log_char(*s++);
}

#ifdef KICKC   /* workaround: KickC has no run-time 32-bit divide or modulo */
static const unsigned long pow10[10] = {1000000000, 100000000, 10000000, 1000000, 100000,
                                        10000, 1000, 100, 10, 1};
#endif

static void digits(unsigned long n, unsigned char base, int padLength) {
    char buffer[12];
    int i = 0;
#ifdef KICKC   /* workaround: decimal by subtracting powers of ten */
    if (base == 10) {
        char dec[10];
        unsigned char k, d, first = 9;
        unsigned long p;
        for (k = 0; k < 10; k++) {
            d = 0;
            p = pow10[k];
            while (n >= p) { n -= p; d++; }
            dec[k] = '0' + d;
            if (d && first == 9) first = k;
        }
        for (k = 9; k >= first && k < 10; k--) buffer[i++] = dec[k];
    } else do {
        /* workaround: KickC has no 32-bit shift by 4 */
        unsigned char d = (unsigned char)n & 15;
        n >>= 1; n >>= 1; n >>= 1; n >>= 1;
        buffer[i++] = d < 10 ? '0' + d : 'A' + d - 10;
    } while (n);
#else
    do {
        unsigned char d = (unsigned char)(n % base);
        n /= base;
        buffer[i++] = d < 10 ? '0' + d : 'A' + d - 10;
    } while (n);
#endif
    while (i < padLength && i < 11) buffer[i++] = '0';
    while (i > 0) log_char(buffer[--i]);
}

void print_int(long n, int padLength) {
    if (n < 0) {
        log_char('-');
        n = -n;
    }
    digits((unsigned long)n, 10, padLength);
}

#ifdef KICKC   /* workaround: KickC cannot widen an unsigned int to a long
                  argument (no code fragment for it); run_bench.py's KickC copy of
                  the suite calls this for an unsigned int */
void print_uint(unsigned int n, int padLength) {
    unsigned long v = n;
    digits(v, 10, padLength);
}
#endif

void print_hex(unsigned long n, int padLength) {
    digits(n, 16, padLength);
}
