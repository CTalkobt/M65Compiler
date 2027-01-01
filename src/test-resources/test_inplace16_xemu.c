/* test_inplace16_xemu.c — ints worked on their own bytes (#1345): a local
 * int computed once into the local (count = *next, code |= bit), shifted
 * left by 1..4 there (asl / rol), decremented / incremented there (dew /
 * inw) -- but not when the add's result is stored into another variable
 * (p + 2 into *q, h->count + 1 into next: p, h->count unchanged); signed x < 1 / x >= 1 as the sign and a
 * test for 0, unsigned as a test for 0. puff's decode and its bit reader.
 * Expected values computed outside cc45
 *
 * Results at $C0C0 (01 = pass):
 *   [0] decode's six symbols, the bit reader's state
 *   [1] the in-place decrements / increments, the add stored elsewhere
 *   [2] the shifts
 *   [3] the compares with 1 and 0
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char U8;
typedef unsigned short U16;
typedef signed short S16;
static S16 cnts[16] = {0, 1, 2, 4, 8, 3, 7, 1, 0, 2, 9, 5, 1, 1, 0, 3};
static U16 bitsrc[8] = {0xB5C3, 0x1E2F, 0x8001, 0x7FFE, 0x5A5A, 0xC3A5, 0x0F0F, 0xFFFF};
static U8 gpos;
static S16 bitbuf, bitcnt;
static U8 getbit(void) {
    U8 b;
    if (bitcnt < 1) {
        bitbuf = (S16)bitsrc[gpos & 7];
        gpos++;
        bitcnt = 16;
    }
    b = (U8)(bitbuf & 1);
    bitbuf = (S16)((U16)bitbuf >> 1);
    bitcnt -= 1;
    return b;
}
/* puff's decode: code, first, index, count kept in the function's bytes */
static S16 decode(const S16 *next) {
    S16 len, code, first, count, index;
    code = first = index = 0;
    for (len = 1; len < 16; len++) {
        code |= getbit();
        count = *next++;
        if (code - count < first) return index + (code - first);
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -10;
}
/* x - 1 / x + 1 / x + 2 in place, and x + 2 into another variable
   (x itself unchanged: the add's own store) */
static U16 walk(U16 n, U16 *q) {
    U16 a = n, b = 0, p = 100, s = 0;
    while (a) {
        a -= 1;
        b += 2;
        s += a ^ b;
        *q = p + 2;
        p += 1;
    }
    return s + b + p;
}
/* a pointer field + 1 into a local (puff's next = h->count + 1): the add
   stores into the local, the field's loaded copy unchanged */
struct huff { S16 *count; S16 *symbol; };
static S16 hcnt[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static S16 hcnt2[8] = {10, 20, 30, 40, 50, 60, 70, 80};
static struct huff hh = {hcnt, hcnt}, hh2 = {hcnt2, hcnt2};
U16 sumnext(struct huff *p) {
    S16 *next = p->count + 1;
    U16 s = 0;
    U8 i;
    for (i = 0; i < 5; i++) s += (U16)*next++;
    return s + (U16)p->count[0];
}
/* shifts left by 1..4 on a local, signed and unsigned */
static U16 shl(U16 v, S16 w) {
    U16 r = 0;
    U8 i;
    for (i = 0; i < 6; i++) {
        v <<= 1; r += v;
        v <<= 3; r ^= v;
        w <<= 2; r += (U16)w;
        w <<= 4; r ^= (U16)w;
        v += i; w += (S16)(i * 3 + 1);
    }
    return r;
}
static const S16 tv[9] = {-32768, -256, -1, 0, 1, 2, 255, 256, 32767};
static const U16 uv[6] = {0, 1, 2, 255, 256, 65535u};
/* signed < 1 / >= 1 / <= 0 / > 0, unsigned < 1 / >= 1, a byte's too */
static U16 cmps(void) {
    U16 m = 0;
    U8 i;
    for (i = 0; i < 9; i++) {
        S16 x = tv[i];
        signed char c = (signed char)x;
        m = (U16)(m * 3);
        if (x < 1) m += 1;
        if (x >= 1) m += 2;
        if (x <= 0) m ^= 4;
        if (x > 0) m ^= 8;
        if (c < 1) m += 16;
        if (c >= 1) m ^= 32;
    }
    for (i = 0; i < 6; i++) {
        U16 u = uv[i];
        m = (U16)(m * 5);
        if (u < 1) m += 1;
        if (u >= 1) m ^= 2;
        if (u <= 0) m += 64;
    }
    return m;
}
int main(void) {
    U16 q = 0, h = 0, w, w0;
    S16 d[6];
    U8 i, ok;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    gpos = 0;
    bitcnt = 0;
    for (i = 0; i < 6; i++) {
        d[i] = decode(cnts);
        h = (U16)(h * 31 + (U16)d[i]);
    }
    ok = d[0] == 7 && d[1] == 2 && d[2] == 5 && d[3] == 10 && d[4] == 12 && d[5] == 0 &&
         h == 0x8834 && bitcnt == 8 && gpos == 2;
    OUT[0] = ok;
    w = walk(300, &q);
    ok = w == 0x92CA && q == 401;
    q = 7;
    w0 = walk(0, &q);
    OUT[1] = ok && w0 == 0x0064 && q == 7 && sumnext(&hh) == 21 && sumnext(&hh2) == 210 && hh.count == hcnt;
    OUT[2] = shl(0x1234, -77) == 0xF694 && shl(0xFFFF, 32767) == 0x68AA;
    OUT[3] = cmps() == 0x7125;
    OUT[7] = 0xAA;
    return 0;
}
