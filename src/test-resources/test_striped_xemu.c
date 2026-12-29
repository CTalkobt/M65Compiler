/* test_striped_xemu.c — __striped arrays (#767): an array of N <= 256
 * elements kept as one N-byte plane per byte of the element (byte k of
 * a[i] at a + k * N + i). Results at $C0C0 (01 each, $AA after):
 *   1  the initializer read back: every member of every element
 *   2  the planes in memory (read with inline asm): hp's low bytes, dy's
 *   3  writes and compound assignments through a run-time index
 *   4  ++ / -- before and after, on members and on a scalar array
 *   5  long, float and pointer members
 *   6  a nested struct member, a member array at constant indexes
 *   7  whole elements: copied out, copied in, passed by value
 *   8  a static local striped array (kept between calls)
 *   9  loops (no memset / memmove of the planes), 200 ints, i+1, an int index
 *  10  a signed char member sign-extended, <<=, |=, *=
 *  11  16-bit elements through Y (#1272): a computed index, a computed
 *      value stored, two arrays read in one expression, a sum loop, a
 *      reversal (the index live across the store), a function's result
 *  12  a[i + c] / a[c + i] / a[i - c] (c in the address, #1272); an element
 *      read again reused only with nothing between: not across a store to
 *      the array, a call, or the index changed; bytes through Y too; a
 *      signed char -3 + 4 and an int 0xFFFD + 5 as the index (not -3 in Y
 *      with +4 in the address, #1173)
 *  13  updates in place (#1272): += -= &= |= ^= ++ -- (values before and
 *      after) on 16-bit and byte members, by a signed char member (-3), a
 *      local, a cast, -2, the element itself; constant and run-time
 *      indexes; a sign-extended byte member's value
 */
#include <string.h>

struct M { unsigned char x; unsigned int hp; signed char dy; };
__striped struct M mob[4] = { {1, 1000, -1}, {2, 2000, -2}, {3, 3000, -3}, {4, 4000, -4} };
__striped unsigned int w[3] = {0x1234, 0x5678, 0x9ABC};

struct B { long l; float f; const char *p; };
__striped struct B big[5];

struct P { int x, y; };
struct N { struct P pos; unsigned char tag[3]; };
__striped struct N nodes[6];

__striped unsigned int many[200];
__striped unsigned int ya[50], yb[50];
__striped unsigned char bytes[10] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0};

unsigned char raw[4];
volatile unsigned char *res = (volatile unsigned char *)0xC0C0;

static unsigned int hpOf(struct M m) { return m.hp; }

static unsigned char counter(void) {
    static __striped unsigned int seen[2];
    seen[1] += 3;
    return seen[1] == 9;
}

static unsigned char ix(unsigned char n) { return (unsigned char)((n * 7u + 3) % 50); }   /* a permutation of 0..49 */

static unsigned char t11(void) {
    unsigned char i, j, ok = 1;
    unsigned int s = 0, t;
    for (i = 0; i < 50; i++) ya[i] = i * 300u + 11;            /* the value computed into A/X */
    for (i = 0; i < 50; i++) yb[ix(i)] = ya[i] ^ 0x5A5Au;      /* a computed index */
    for (i = 0; i < 50; i++) s += ya[i];                       /* sum: index in Y */
    if (s != 50u * 11 + 300u * 1225) ok = 0;
    for (i = 0; i < 50; i++)
        if (yb[ix(i)] != (ya[i] ^ 0x5A5Au)) ok = 0;
    for (i = 0, j = 49; i < j; i++, j--) { t = ya[i]; ya[i] = ya[j]; ya[j] = t; }
    for (i = 0; i < 50; i++)
        if (ya[i] != (49 - i) * 300u + 11 || ya[i] + yb[i] != yb[i] + ya[i]) ok = 0;
    i = 7;
    yb[ix(i)] = ya[i] + ya[i + 1];
    if (yb[ix(7)] != ya[7] + ya[8]) ok = 0;
    return ok;
}

static unsigned char touched;
static void touch(void) { ya[3] = 999; touched++; }

static volatile signed char g_neg = -3;
static volatile unsigned int g_wrap = 0xFFFDu;

static unsigned char t12(void) {
    unsigned char i, ok = 1;
    signed char d;
    unsigned int wi;
    unsigned int x, y;
    unsigned char b;
    for (i = 0; i < 50; i++) { ya[i] = i * 11u; yb[i] = 0; }
    for (i = 1; i < 49; i++) yb[i] = ya[i + 1] - ya[i - 1] + ya[1 + i];   /* 22 + (i + 1) * 11 */
    for (i = 1; i < 49; i++)
        if (yb[i] != 22 + (i + 1) * 11u) ok = 0;
    i = 3;
    x = ya[i]; ya[i] = 5; y = ya[i];          /* a store between: 5 */
    if (x != 33 || y != 5) ok = 0;
    x = ya[i]; touch(); y = ya[i];            /* a call between: 999 */
    if (x != 5 || y != 999 || touched != 1) ok = 0;
    x = ya[i]; i++; y = ya[i];                /* the index changed */
    if (x != 999 || y != 44) ok = 0;
    x = ya[i]; y = ya[i];                     /* the same: one read */
    if (x != y || x != 44) ok = 0;
    for (i = 0; i < 9; i++) bytes[i] = (unsigned char)(i * 3);
    for (i = 8; i > 0; i--) bytes[i] = bytes[i - 1] + 1;
    b = bytes[0];
    for (i = 1; i < 9; i++) if (bytes[i] != (unsigned char)((i - 1) * 3 + 1)) ok = 0;
    if (b != 0) ok = 0;
    d = g_neg;
    wi = g_wrap;
    if (ya[d + 4] != 11 || ya[d + 3] != 0 || ya[wi + 5] != 22 || ya[4 + d] != 11) ok = 0;
    ya[d + 5] = 777;
    if (ya[2] != 777) ok = 0;
    return ok;
}

struct PQ { unsigned int x; signed char d; unsigned char h; signed int s; };
static __striped struct PQ pq[10];
static volatile unsigned char g_k = 7;

static unsigned char t13(void) {
    unsigned char i, ok = 1, r, k = g_k;
    unsigned int u = 1000;
    signed char sd = -5;
    signed int v;
    for (i = 0; i < 10; i++) {
        pq[i].x = 100 + i; pq[i].d = (signed char)(i - 3); pq[i].h = (unsigned char)(250 + i); pq[i].s = -100;
    }
    for (i = 0; i < 10; i++) pq[i].x += pq[i].d;          /* 100 + i + i - 3 */
    for (i = 0; i < 10; i++) if (pq[i].x != 97 + 2 * i) ok = 0;
    i = 2;
    pq[i].x -= 5;                                        /* 96 */
    pq[i].x &= 0xFFF0;                                   /* 96 */
    pq[i].x |= 0x0101;                                   /* 0x161 */
    pq[i].x ^= u;                                        /* 0x161 ^ 1000 */
    if (pq[2].x != (0x161u ^ 1000u)) ok = 0;
    pq[i].x += sd;                                       /* - 5 */
    if (pq[2].x != (0x161u ^ 1000u) - 5) ok = 0;
    pq[i].x += (signed char)k;                           /* + 7 */
    pq[i].x += pq[i].x;                                  /* doubled */
    if (pq[2].x != 2 * ((0x161u ^ 1000u) + 2)) ok = 0;
    pq[3].x += 1000;                                     /* constant index: 103 + 1000 */
    if (pq[3].x != 1103) ok = 0;
    pq[i].h += 10;                                       /* 252 + 10 = 6 (wraps) */
    if (pq[2].h != 6) ok = 0;
    r = pq[i].h--;                                       /* 6, then 5 */
    if (r != 6 || pq[2].h != 5) ok = 0;
    r = ++pq[i].h;                                       /* 6 */
    if (r != 6 || pq[2].h != 6) ok = 0;
    v = pq[4].s++;
    if (v != -100 || pq[4].s != -99) ok = 0;
    pq[4].s += -2;
    if (pq[4].s != -101) ok = 0;
    pq[4].s ^= 0x0F0F;
    if (pq[4].s != (-101 ^ 0x0F0F)) ok = 0;
    v = pq[0].d;                                         /* -3 sign-extended */
    if (v != -3) ok = 0;
    v = 0;
    for (i = 0; i < 10; i++) v += pq[i].d;               /* -3 .. 6: 15 */
    if (v != 15) ok = 0;
    return ok;
}

int main(void) {
    unsigned char i, ok;
    unsigned int k;
    struct M t;

    /* 1 */
    ok = 1;
    for (i = 0; i < 4; i++)
        if (mob[i].x != i + 1 || mob[i].hp != 1000u * (i + 1) || mob[i].dy != -(signed char)(i + 1)) ok = 0;
    if (w[0] != 0x1234 || w[1] != 0x5678 || w[2] != 0x9ABC || bytes[3] != 6) ok = 0;
    res[0] = ok;

    /* 2: mob is 4 x 4 bytes: x at +0, hp low at +4, hp high at +8, dy at +12 */
    __asm__("lda _mob+5\n sta _raw\n lda _mob+9\n sta _raw+1\n lda _mob+13\n sta _raw+2\n lda _w+5\n sta _raw+3");
    res[1] = raw[0] == (2000 & 0xFF) && raw[1] == (2000 >> 8) && raw[2] == 0xFE && raw[3] == 0x9A;

    /* 3 */
    ok = 1;
    i = 2;
    mob[i].hp -= 500;
    mob[i].x = 77;
    mob[i + 1].hp += 1;
    if (mob[2].hp != 2500 || mob[2].x != 77 || mob[3].hp != 4001 || mob[1].hp != 2000) ok = 0;
    w[i] = 7;
    if (w[2] != 7 || w[1] != 0x5678) ok = 0;
    res[2] = ok;

    /* 4 */
    ok = 1;
    i = 1;
    if (mob[i].x++ != 2 || mob[i].x != 3) ok = 0;
    if (++mob[i].hp != 2001) ok = 0;
    if (mob[i].hp-- != 2001 || mob[i].hp != 2000) ok = 0;
    if (--w[i] != 0x5677 || w[i]++ != 0x5677 || w[1] != 0x5678) ok = 0;
    if (--mob[i].dy != -3) ok = 0;
    res[3] = ok;

    /* 5 */
    ok = 1;
    for (i = 0; i < 5; i++) {
        big[i].l = 100000L * i + 7;
        big[i].f = i * 1.5f;
        big[i].p = "abc" + (i & 1);
    }
    for (i = 0; i < 5; i++)
        if (big[i].l != 100000L * i + 7 || big[i].f != i * 1.5f || *big[i].p != (i & 1 ? 'b' : 'a')) ok = 0;
    big[3].l += 5;
    if (big[3].l != 300012L || big[2].l != 200007L) ok = 0;
    res[4] = ok;

    /* 6 */
    ok = 1;
    for (i = 0; i < 6; i++) {
        nodes[i].pos.x = i * 10;
        nodes[i].pos.y = i * 20;
        nodes[i].tag[0] = 'a' + i;
        nodes[i].tag[2] = 'z' - i;
    }
    i = 4;
    nodes[i].pos.y += 1;
    for (i = 0; i < 6; i++)
        if (nodes[i].pos.x != i * 10 || nodes[i].pos.y != i * 20 + (i == 4) || nodes[i].tag[0] != 'a' + i ||
            nodes[i].tag[2] != 'z' - i)
            ok = 0;
    res[5] = ok;

    /* 7 */
    ok = 1;
    i = 0;
    t = mob[i];
    if (t.x != 1 || t.hp != 1000 || t.dy != -1) ok = 0;
    t.hp = 1234;
    mob[3] = t;
    if (mob[3].hp != 1234 || mob[3].x != 1 || mob[3].dy != -1 || mob[2].hp != 2500) ok = 0;
    if (hpOf(mob[1]) != 2000) ok = 0;
    nodes[5].pos = nodes[1].pos;
    if (nodes[5].pos.x != 10 || nodes[5].pos.y != 20) ok = 0;
    res[6] = ok;

    /* 8 */
    counter();
    counter();
    res[7] = counter();

    /* 9 */
    ok = 1;
    for (i = 0; i < 3; i++) w[i] = 0;
    if (w[0] || w[1] || w[2]) ok = 0;
    for (k = 0; k < 200; k++) many[k] = k * 257;
    for (k = 0; k < 200; k++)
        if (many[k] != k * 257) ok = 0;
    for (i = 0; i < 9; i++) bytes[i] = bytes[i + 1];
    if (bytes[0] != 8 || bytes[8] != 0) ok = 0;
    res[8] = ok;

    /* 10 */
    ok = 1;
    {
        signed int v;
        i = 0;
        v = mob[i].dy;
        if (v != -1) ok = 0;
    }
    i = 1;
    w[i] = 3;
    w[i] <<= 4;
    w[i] |= 1;
    w[i] *= 3;
    if (w[1] != 147) ok = 0;
    res[9] = ok;

    /* 11 */
    res[10] = t11();

    /* 12 */
    res[11] = t12();

    /* 13 */
    res[12] = t13();

    res[13] = 0xAA;
    return 0;
}
