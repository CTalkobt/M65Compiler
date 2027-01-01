/* test_puff_len_xemu.c — puff's decode (#1345): the code-length loop (len
 * 1..15) with bits(s, 1) inlined, its start stored blocks before the loop's
 * test and the increment block stepping a pointer too -- counted down to 0;
 * bitbuf's old value kept for its low bit and the new one written after it
 * (no copy), shifted right in place; code |= bit on the low byte alone; a
 * constant operand the immediate. Also x |= / ^= a byte whose high byte is 0
 * into a variable whose high byte is not, and right shifts of a variable
 * kept in the base page, signed and unsigned. Expected values computed
 * outside cc45 (cc -DHOST)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] decode(): the symbols read and the reader's state
 *   [1] the code-length loop alone (count-down with a pointer step)
 *   [2] | / ^ of a byte-sized value
 *   [3] right shifts in place
 *   [4] int loops of 255 trips (the count-down counter a byte) and 256
 *   [5] sieve_bit's flags[k / 8] &= ~bitv[k & 7]: the mask made at the
 *       load, the byte read in place (LoadOpSink); |= and ^= alike; a mask
 *       read from the array the loop writes, not moved past the store
 *   [6] decode's per-bit code: a sum or difference read only by the
 *       compare after it, in A:X (signed and unsigned, < and >=); x = (x +
 *       y) << 1 / << 2 with the high byte shifted in A; t = x & 1 before x
 *       >>= 1 in place as the shift's carry (asr and lsr)
 *   [7] $AA sentinel
 */
#ifdef HOST
#include <stdio.h>
#include <stdint.h>
typedef uint8_t U8;
typedef uint16_t U16;
typedef int16_t S16;
typedef int16_t SI;
typedef uint16_t UI;
typedef int32_t S32;
static U8 OUT[8];
#else
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char U8;
typedef unsigned short U16;
typedef signed short S16;
typedef signed int SI;   /* (an int: not a short's alias, as in puff) */
typedef unsigned int UI;
typedef signed long S32;
#endif
#define MAXBITS 15
static const U8 src[16] = {0xC3, 0x5A, 0x01, 0xFE, 0x80, 0x7F, 0x33, 0xCC,
                           0x0F, 0xF0, 0xA5, 0x96, 0x3C, 0x69, 0xE1, 0x1E};
struct st { UI pos; SI bitbuf, bitcnt; };
struct huff { const S16 *count, *symbol; };
/* lengths 2..5: 1, 3, 4, 7 codes (incomplete: some codes run out) */
static const S16 cnt[MAXBITS + 1] = {0, 0, 1, 3, 4, 7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static const S16 sym[15] = {100, -3, 7, 250, 11, 12, 13, 14, 300, -400, 21, 22, 23, 24, 25};
static const struct huff hf = {cnt, sym};
static const S16 cnt2[MAXBITS + 1] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};
static const struct huff hf2 = {cnt2, sym};
static SI bits(struct st *s, SI need) {
    S32 val = s->bitbuf;
    while (s->bitcnt < need) {
        val |= (S32)src[s->pos & 15] << s->bitcnt;
        s->pos++;
        s->bitcnt += 8;
    }
    s->bitbuf = (SI)(val >> need);
    s->bitcnt -= need;
    return (SI)(val & ((1L << need) - 1));
}
/* puff's decode (SLOW, the one the benchmark builds) */
static SI decode(struct st *s, const struct huff *h) {
    SI len, code, first, count, index;
    code = first = index = 0;
    for (len = 1; len <= MAXBITS; len++) {
        code |= bits(s, 1);
        count = h->count[len];
        if ((SI)(code - count) < first) return h->symbol[(SI)(index + (SI)(code - first))];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -10;
}
/* the length loop alone: a pointer stepped in the increment block, an early
   return, a start stored before a block the loop's test does not follow */
static S16 lenloop(const S16 *p, S16 lim, U8 flag) {
    S16 len, acc = 0;
    len = 1;
    acc = (S16)(flag & 5);
    for (; len <= 12; len++) {
        S16 c = *p;
        while (c > 7) c -= 7;
        acc = (S16)((acc * 3 + c) & 0x3FFF);
        if (acc > lim) return (S16)(acc | 0x4000);
        p++;
    }
    return acc;
}
/* x |= / ^= a byte: the low byte alone changes */
static U16 orbits(U16 x, U16 y, U8 n) {
    U8 i;
    for (i = 0; i < n; i++) {
        x |= y & 1;
        y >>= 1;
        x = (U16)(x << 1);
        x ^= (U8)(y + i);
        x |= (U16)(U8)i;
    }
    return x;
}
/* right shifts of base-page variables, the old value kept for one use */
static U16 shr(S16 a, U16 b, U8 n) {
    U8 i;
    U16 r = 0;
    for (i = 0; i < n; i++) {
        S16 oa = a;
        U16 ob = b;
        a >>= 1;
        b >>= 1;
        r = (U16)(r * 7 + (U16)(oa & 3) + (ob & 1));
        r ^= (U16)a;
        r += b;
    }
    return r;
}
/* int counters counted down: 255 trips (a byte), 256 (an int), 200 */
static U8 tb[300];
static U16 trips(void) {
    int i, j, k;
    U16 s = 0;
    const U8 *p = tb;
    U8 *q = tb + 1;
    for (i = 0; i < 255; i++) s = (U16)(s + *p++ + 1);
    p = tb;
    for (j = 10; j < 266; j++) s = (U16)(s * 3 + *p++);
    for (k = 1; k <= 200; k++) { *q = (U8)(*q + 3); q++; }
    return s;
}
static U8 fl[251];
static const U8 bv[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};
static UI sieveb(UI size) {
    UI i, k, prime, count = 1, h = 0;
    for (i = 0; i < size / 8 + 1; i++) fl[i] = 0xFF;
    for (i = 0; i < size; i++)
        if (fl[i / 8] & bv[i & 7]) {
            prime = i + i + 3;
            for (k = i + prime; k < size; k += prime) fl[k / 8] &= (U8)~bv[k & 7];
            count++;
        }
    for (i = 0; i < size / 8 + 1; i++) h = (UI)(h * 7 + fl[i]);
    return (UI)(count + h);
}
static UI orxor(UI n) {
    UI k, h = 0;
    for (k = 0; k < n; k += 3) fl[k / 8] |= bv[k & 7];
    for (k = 1; k < n; k += 5) fl[k / 8] ^= bv[(k + 2) & 7];
    /* the mask read from fl, which the store before the load writes: it
     * stays before that store */
    for (k = 0; k + 9 < n; k++) { U8 m = fl[k / 8 + 1]; fl[k / 8 + 1] = (U8)(m + 1); fl[k / 8] &= (U8)~m; }
    for (k = 0; k < n / 8 + 1; k++) h = (UI)(h * 5 + fl[k]);
    return h;
}
static UI cmps(const SI *v, U8 n, SI lim, UI ulim) {
    UI h = 0;
    U8 i;
    for (i = 0; i < n; i++) {
        SI a = v[i], b = v[(U8)(i + 1) % n];
        if (a - b < lim) h = (UI)(h * 3 + 1);
        if (a + b >= lim) h = (UI)(h * 5 + 2);
        if ((UI)((UI)a - (UI)b) < ulim) h = (UI)(h * 7 + 3);
        if ((UI)((UI)a + (UI)b) >= ulim) h = (UI)(h ^ 0x5A5A);
    }
    return h;
}
static UI fshl(const SI *v, U8 n) {
    SI f = 1, g = -3;
    UI u = 7;
    U8 i;
    for (i = 0; i < n; i++) {
        SI c = v[i];
        f += c;
        f <<= 1;
        g -= c;
        g <<= 2;
        u += (UI)c;
        u <<= 1;
    }
    return (UI)(f ^ g ^ u);
}
static UI bitsout(UI x0, SI y0, U8 n) {
    UI c = 0, d = 0, x = x0;
    SI y = y0;
    U8 i;
    for (i = 0; i < n; i++) {
        UI t = x & 1;
        SI e;
        x >>= 1;
        c |= t;
        c <<= 1;
        e = (SI)(y & 1);
        y >>= 1;
        d |= (UI)e;
        d = (UI)(d * 3);
    }
    return (UI)(c ^ d ^ x ^ (UI)y);
}
static const SI cv[9] = {300, -200, 5, 12000, -12000, 0, 77, -1, 1024};
static const S16 seq[12] = {3, 9, 15, 1, 22, 8, 4, 30, 2, 6, 11, 5};
int main(void) {
    struct st s = {0, 0, 0}, s2 = {7, 0x5A5A, 3};
    U16 h = 0;
    U8 i;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    for (i = 0; i < 40; i++) h = (U16)(h * 31 + (U16)decode(&s, &hf));
    for (i = 0; i < 5; i++) h ^= (U16)decode(&s2, &hf2);
#ifdef HOST
    printf("decode h=%04X buf=%04X cnt=%d pos=%u / %04X %d %u\n", h, (U16)s.bitbuf, s.bitcnt, s.pos, (U16)s2.bitbuf, s2.bitcnt, s2.pos);
    printf("lenloop %d %d %d %d\n", lenloop(seq, 30000, 0), lenloop(seq, 200, 1), lenloop(seq, 2, 0), lenloop(seq + 3, 5000, 1));
    printf("or %04X %04X %04X\n", orbits(0x1234, 0xBEEF, 5), orbits(0xFF00, 0x00FF, 8), orbits(0, 0xFFFF, 16));
    printf("shr %04X %04X %04X\n", shr(-12345, 54321, 6), shr(32767, 65535, 16), shr(-1, 1, 3));
#endif
    OUT[0] = h == 0xC1E2 && (U16)s.bitbuf == 0x0000 && s.bitcnt == 1 && s.pos == 16 &&
             (U16)s2.bitbuf == 0x0000 && s2.bitcnt == 0 && s2.pos == 16;
    OUT[1] = lenloop(seq, 30000, 0) == 8214 && lenloop(seq, 200, 1) == 16937 && lenloop(seq, 2, 0) == 16387 &&
             lenloop(seq + 3, 5000, 1) == 26522;
    OUT[2] = orbits(0x1234, 0xBEEF, 5) == 0x4655 && orbits(0xFF00, 0x00FF, 8) == 0x2B9F &&
             orbits(0, 0xFFFF, 16) == 0xAA3F;
    OUT[3] = shr(-12345, 54321, 6) == 0xDD8B && shr(32767, 65535, 16) == 0xD5E0 && shr(-1, 1, 3) == 0xFF23;
    for (i = 0; i < 40; i++) tb[i] = (U8)(i * 5);
    OUT[4] = trips() == 0x357F && trips() == 0xBE27 && tb[1] == 11 && tb[200] == 6;
#ifdef HOST
    { UI a1 = sieveb(2000), a2 = sieveb(999), a3 = orxor(1000); printf("sieve %04X %04X %04X\n", a1, a2, a3); }
#else
    OUT[5] = sieveb(2000) == 0xC118 && sieveb(999) == 0xFFCF && orxor(1000) == 0x439B;
#endif
#ifdef HOST
    for (i = 0; i < 40; i++) tb[i] = (U8)(i * 5);
    for (i = 40; i < 255; i++) tb[i] = 0;
    { U16 a = trips(), b2 = trips(); printf("trips %04X %04X %u %u\n", a, b2, tb[1], tb[200]); }
#endif
#ifdef HOST
    printf("cmps %04X %04X fshl %04X %04X bits %04X %04X\n", cmps(cv, 9, 100, 500), cmps(cv, 9, -5, 40000u),
           fshl(cv, 9), fshl(cv + 2, 5), bitsout(0xB5C3, -12345, 12), bitsout(0x8001, 0x4000, 16));
#else
    OUT[6] = cmps(cv, 9, 100, 500) == 0xB085 && cmps(cv, 9, -5, 40000u) == 0x23BB && fshl(cv, 9) == 0xE0D0 &&
             fshl(cv + 2, 5) == 0xB78C && bitsout(0xB5C3, -12345, 12) == 0xFC72 && bitsout(0x8001, 0x4000, 16) == 0x000B;
#endif
    OUT[7] = 0xAA;
    return 0;
}
