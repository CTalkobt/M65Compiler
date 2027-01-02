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

static void digits(unsigned long n, unsigned char base, int padLength) {
    char buffer[12];
    int i = 0;
    do {
#ifdef KICKC   /* (KickC has no 32-bit shift by 4) */
        unsigned char d;
        if (base == 16) {
            d = (unsigned char)n & 15;
            n >>= 1; n >>= 1; n >>= 1; n >>= 1;
        } else {
            d = (unsigned char)(n % 10);
            n = n / 10;
        }
#else
        unsigned char d = (unsigned char)(n % base);
        n /= base;
#endif
        buffer[i++] = d < 10 ? '0' + d : 'A' + d - 10;
    } while (n);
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

void print_hex(unsigned long n, int padLength) {
    digits(n, 16, padLength);
}
