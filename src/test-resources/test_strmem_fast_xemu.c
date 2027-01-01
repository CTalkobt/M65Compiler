/* test_strmem_fast_xemu.c — the library's strcmp, strcpy, memcpy and memmove
 * and the 16- and 32-bit division routines, after their faster forms (#1370:
 * strcmp reads each byte once, strcpy and strcmp two bytes a pass, the
 * MEGA65's memcpy fills its DMA job directly, the C64's memcpy copies two
 * bytes a pass, the C64's divisions skip a dividend's zero high bytes)
 *
 * Lengths around 0, odd and even, around 128 and 256 and past them, from and
 * to offsets that cross a page; the bytes around a copy kept; return values.
 *
 * Results at $C0C0 (01 = pass; else 02 + the first failing case's number,
 * at most $FE):
 *   [0] strcmp of equal strings (0 and the lengths above)
 *   [1] strcmp of strings that differ at a byte, or where one ends: -1 / 1
 *       (unsigned bytes)
 *   [2] strcpy: the bytes, the NUL, nothing past it, the destination back
 *       (it was 256 higher for each page); of literals too
 *   [3] memcpy: the bytes, nothing around them, the destination back
 *   [4] memmove both ways over overlapping areas
 *   [5] 16-bit / and %, unsigned and signed (dividends below 256, divisors
 *       above the dividend, remainders)
 *   [6] 32-bit / and % (dividends with zero high bytes; on the MEGA65 not by 1
 *       from $88000000: its divider)
 *   [7] $AA sentinel
 */
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

typedef unsigned int u16;
typedef signed int s16;
typedef unsigned long u32;
typedef signed long s32;

static unsigned char bufa[800], bufb[800];

static const u16 lens[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 127,
                           128, 129, 254, 255, 256, 257, 258, 300, 511, 512, 513};
static const u16 offs[] = {0, 1, 255};
static const u16 offd[] = {0, 3, 254};
#define NLENS (sizeof lens / sizeof lens[0])

static unsigned char fail;
static u16 ncase;
static void check(int ok) {
    if (!ok && !fail) fail = ncase < 0xFC ? (unsigned char)ncase + 2 : 0xFE;
    ncase++;
}
static void result(unsigned char k) { OUT[k] = fail ? fail : 1; fail = 0; ncase = 0; }

N static int call_strcmp(const char *a, const char *b) { return strcmp(a, b); }
N static char *call_strcpy(char *d, const char *s) { return strcpy(d, s); }
N static void *call_memcpy(void *d, const void *s, u16 n) { return memcpy(d, s, n); }
N static void *call_memmove(void *d, const void *s, u16 n) { return memmove(d, s, n); }

/* a string of n bytes (none 0) at p, its NUL after them */
static void make_str(unsigned char *p, u16 n, unsigned char seed) {
    u16 i;
    for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 7 + seed) | 1;
    p[n] = 0;
}

N static u16 du16(u16 a, u16 b) { return a / b; }
N static u16 mu16(u16 a, u16 b) { return a % b; }
N static s16 ds16(s16 a, s16 b) { return a / b; }
N static s16 ms16(s16 a, s16 b) { return a % b; }
N static u32 du32(u32 a, u32 b) { return a / b; }
N static u32 mu32(u32 a, u32 b) { return a % b; }

/* the quotient and remainder of a by b (b != 0), bit by bit */
static u32 rq, rr;
static void ref32(u32 a, u32 b) {
    unsigned char i;
    rq = 0; rr = 0;
    for (i = 0; i < 32; i++) {
        rr = (rr << 1) | (a >> 31);
        a <<= 1;
        rq <<= 1;
        if (rr >= b) { rr -= b; rq |= 1; }
    }
}
static u16 sq, sr;
static void ref16(u16 a, u16 b) {
    unsigned char i;
    sq = 0; sr = 0;
    for (i = 0; i < 16; i++) {
        sr = (sr << 1) | (a >> 15);
        a <<= 1;
        sq <<= 1;
        if (sr >= b) { sr -= b; sq |= 1; }
    }
}

static const u16 div16[] = {1, 2, 3, 7, 10, 100, 199, 255, 256, 257, 1000, 0x7FFF, 0x8000, 0xFFFF};
static const u32 val32[] = {0, 1, 2, 3, 99, 255, 256, 300, 4097, 65535, 65536, 70000, 0x00FFFFFFUL,
                            0x01000000UL, 123456789UL, 0x7FFFFFFFUL, 0x80000000UL, 0xFFFFFFFFUL};

static const u16 big16[] = {0x1FF, 0x1234, 0x7FFE, 0x7FFF, 0x8000, 0x8001, 0xABCD, 0xFF00, 0xFFFF};

static void div16_case(u16 a) {
    unsigned char k;
    for (k = 0; k < sizeof div16 / sizeof div16[0]; k++) {
        u16 b = div16[k];
        ref16(a, b);
        check(du16(a, b) == sq && mu16(a, b) == sr);
        if (a < 0x8000 && b < 0x8000) {
            check(ds16((s16)a, (s16)b) == (s16)sq && ms16((s16)a, (s16)b) == (s16)sr);
            check(ds16(-(s16)a, (s16)b) == -(s16)sq && ms16(-(s16)a, (s16)b) == -(s16)sr);
            check(ds16((s16)a, -(s16)b) == -(s16)sq && ms16((s16)a, -(s16)b) == (s16)sr);
        }
    }
}

int main(void) {
    u16 li, si, di, k, n, i, ok;
    unsigned char *s, *d;
    signed int r;

    /* [0] equal strings */
    for (li = 0; li < NLENS; li++)
        for (si = 0; si < 3; si++) {
            n = lens[li];
            s = bufa + offs[si];
            d = bufb + offd[si];
            make_str(s, n, (unsigned char)li);
            make_str(d, n, (unsigned char)li);
            check(call_strcmp((char *)s, (char *)d) == 0);
        }
    check(call_strcmp("", "") == 0);
    result(0);

    /* [1] a difference at byte k, or one string ending there */
    for (li = 1; li < NLENS; li++)
        for (si = 0; si < 3; si++) {
            n = lens[li];
            s = bufa + offs[si];
            d = bufb + offd[si];
            for (k = 0; k < n; k = k < 4 ? k + 1 : k * 2 + 1) {
                make_str(s, n, 5);
                make_str(d, n, 5);
                /* (both odd: never 0) */
                r = s[k] < 0x80 ? -1 : 1;
                d[k] = r < 0 ? s[k] + 2 : s[k] - 2;
                check(call_strcmp((char *)s, (char *)d) == r);
                check(call_strcmp((char *)d, (char *)s) == -r);
                d[k] = 0;                   /* d ends at k: d < s */
                check(call_strcmp((char *)s, (char *)d) == 1);
                check(call_strcmp((char *)d, (char *)s) == -1);
            }
            /* the last byte different, then s a prefix of d */
            make_str(s, n, 9);
            make_str(d, n + 1, 9);
            check(call_strcmp((char *)s, (char *)d) == -1);
            check(call_strcmp((char *)d, (char *)s) == 1);
        }
    /* bytes from $80 compare as unsigned */
    check(call_strcmp("\x80", "\x7F") == 1);
    check(call_strcmp("A\xFF", "A\x01") == 1);
    check(call_strcmp("A\x01", "A\xFF") == -1);
    check(call_strcmp("", "\x80") == -1);
    check(call_strcmp("\xFF", "") == 1);
    result(1);

    /* [2] strcpy */
    for (li = 0; li < NLENS; li++)
        for (si = 0; si < 3; si++)
            for (di = 0; di < 3; di++) {
                n = lens[li];
                s = bufa + offs[si];
                d = bufb + offd[di] + 1;
                memset(bufb, 0xEE, sizeof bufb);
                make_str(s, n, (unsigned char)(li + di));
                ok = call_strcpy((char *)d, (char *)s) == (char *)d;
                for (i = 0; i <= n; i++)
                    if (d[i] != s[i]) ok = 0;
                if (d[-1] != 0xEE || d[n + 1] != 0xEE) ok = 0;
                check(ok);
            }
    /* strcpy of a literal (a memcpy of its length + 1 from -O2 on the MEGA65) */
    memset(bufb, 0xEE, sizeof bufb);
    check(strcpy((char *)bufb + 1, "DHRYSTONE PROGRAM, 1'ST STRING") == (char *)bufb + 1 &&
          memcmp(bufb + 1, "DHRYSTONE PROGRAM, 1'ST STRING", 31) == 0 && bufb[0] == 0xEE && bufb[32] == 0xEE);
    check(strcpy((char *)bufb + 40, "") == (char *)bufb + 40 && bufb[40] == 0 && bufb[41] == 0xEE);
    check(strcpy((char *)bufb + 50, "X") == (char *)bufb + 50 && bufb[50] == 'X' && bufb[51] == 0 && bufb[52] == 0xEE);
    result(2);

    /* [3] memcpy (zeros among the bytes) */
    for (li = 0; li < NLENS; li++)
        for (si = 0; si < 3; si++)
            for (di = 0; di < 3; di++) {
                n = lens[li];
                s = bufa + offs[si];
                d = bufb + offd[di] + 1;
                memset(bufb, 0xEE, sizeof bufb);
                for (i = 0; i < n + 1; i++) s[i] = (unsigned char)(i * 3 + li);
                ok = call_memcpy(d, s, n) == d;
                for (i = 0; i < n; i++)
                    if (d[i] != s[i]) ok = 0;
                if (d[-1] != 0xEE || d[n] != 0xEE) ok = 0;
                check(ok);
            }
    result(3);

    /* [4] memmove over itself, down (the upward copy) and up */
    for (li = 0; li < NLENS; li++)
        for (k = 1; k < 300; k = k * 3 + 1) {
            n = lens[li];
            for (i = 0; i < 800; i++) bufa[i] = (unsigned char)(i * 5 + 1);
            ok = call_memmove(bufa + 10, bufa + 10 + k, n) == bufa + 10;
            for (i = 0; i < n; i++)
                if (bufa[10 + i] != (unsigned char)((10 + k + i) * 5 + 1)) ok = 0;
            if (bufa[9] != (unsigned char)(9 * 5 + 1)) ok = 0;
            check(ok);
            for (i = 0; i < 800; i++) bufa[i] = (unsigned char)(i * 5 + 1);
            ok = call_memmove(bufa + 10 + k, bufa + 10, n) == bufa + 10 + k;
            for (i = 0; i < n; i++)
                if (bufa[10 + k + i] != (unsigned char)((10 + i) * 5 + 1)) ok = 0;
            if (bufa[10 + k + n] != (unsigned char)((10 + k + n) * 5 + 1)) ok = 0;
            check(ok);
        }
    result(4);

    /* [5] 16 bits: every dividend to 300, then a spread to $FFFF */
    for (i = 0; i <= 300; i++) div16_case(i);
    for (i = 0; i < sizeof big16 / sizeof big16[0]; i++) div16_case(big16[i]);
#ifdef __C64__
    /* (the C64's routine: a divisor of 0 gives all ones and the dividend) */
    check(du16(5, 0) == 0xFFFF && mu16(5, 0) == 5);
    check(du16(0x1234, 0) == 0xFFFF && mu16(0x1234, 0) == 0x1234);
#endif
    result(5);

    /* [6] 32 bits */
    for (i = 0; i < sizeof val32 / sizeof val32[0]; i++)
        for (k = 1; k < sizeof val32 / sizeof val32[0]; k++) {
#ifndef __C64__
            /* (the MEGA65's divider: one low for a divisor of 1 from
             * $88000000, test_divmod_sweep_xemu.c's -fdiv1-fix) */
            if (val32[k] == 1 && val32[i] >= 0x88000000UL) continue;
#endif
            ref32(val32[i], val32[k]);
            check(du32(val32[i], val32[k]) == rq && mu32(val32[i], val32[k]) == rr);
        }
    result(6);

    OUT[7] = 0xAA;
    return 0;
}
