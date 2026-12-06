/* test_selfrec_xemu.c — functions that call themselves in static allocation (#1013)
 *
 * A function whose only cycle is a direct call of itself, with no address
 * of its own variables taken, keeps static allocation: what it still needs
 * after a self-call (its static bytes live across it) is pushed before the
 * call and pulled after. Each result is checked against the same thing
 * computed by a loop.
 * 1: vmax_x's shape (a float kept across, a long returned) at depths 0-3;
 * 2: rrange's shape (out-pointers passed down, floats adjusted after);
 * 3: a float returned; 4: the parameters passed swapped (f(b, a): stored
 * one by one into its own slots they would read each other); 5: a call of
 * another function between; 6: depth 40 (sum 1..40); 7: an int and a char
 * kept across, a branch on the result; 8: called from a loop whose counter
 * is a local of the same function (the loop's values kept across); 9: calls
 * of functions returning a float (a slot whose address the call gets for its
 * result) before and after the self-call, fabs() among them; 10: temporaries
 * in static slots before the self-call and a value kept across it (the slots
 * would share storage: a function that calls itself keeps its block as laid
 * out, its saves address it by offset); 11: hpos's shape (#1013 step 2):
 * the addresses of its own locals given to the self-call, which writes
 * through them (each local gets a buffer for the call, copied in and back),
 * at depths 0-3: a buffer given down as a pointer parameter; 12:
 * sim_state's shape: local arrays given to the self-call and indexed after
 * it, and a struct given by address, at depths 0-3.
 * Each check writes its number at $C0C0 + i; $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B 0C AA
 */

#include <math.h>

#pragma cc45 signed_default

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

typedef float real;
typedef unsigned char u8;
typedef unsigned long u32;

real oa[16], oe[16], omu[16];
u8 oprim[16], omode[16];

/* 1 */
u32 vmax_x(u8 i) {
    real q, v;
    if (i == 0 || omode[i] == 0) return 0;
    q = oa[i] * ((real)1.0 - oe[i]);
    v = omu[i] / q;
    if (oprim[i]) v += (real)vmax_x(oprim[i]);
    return (u32)(v * (real)100.0) + 1;
}
static u32 vmax_loop(u8 i) {
    /* the chain from the innermost: each level adds the next one's result */
    u8 chain[8], n = 0;
    u32 r = 0;
    real q, v;
    while (i != 0 && omode[i] != 0) {
        chain[n++] = i;
        if (!oprim[i]) break;
        i = oprim[i];
    }
    while (n) {
        i = chain[--n];
        q = oa[i] * ((real)1.0 - oe[i]);
        v = omu[i] / q;
        if (oprim[i]) v += (real)r;
        r = (u32)(v * (real)100.0) + 1;
    }
    return r;
}

/* 2 */
void rrange(u8 i, real *lo, real *hi) {
    real a, e, s;
    if (omode[i] == 3) { *lo = (real)0.0; *hi = (real)1e9; return; }
    a = oa[i]; e = oe[i];
    if (oprim[i]) {
        rrange(oprim[i], lo, hi);
        s = a * ((real)1.0 + e);
        *lo -= s; *hi += s;
        return;
    }
    *lo = a * ((real)1.0 - e); *hi = a * ((real)1.0 + e);
}
static void rrange_loop(u8 i, real *lo, real *hi) {
    u8 chain[8], n = 0;
    real a, e, s;
    while (omode[i] != 3 && oprim[i]) { chain[n++] = i; i = oprim[i]; }
    if (omode[i] == 3) { *lo = (real)0.0; *hi = (real)1e9; }
    else { a = oa[i]; e = oe[i]; *lo = a * ((real)1.0 - e); *hi = a * ((real)1.0 + e); }
    while (n) {
        i = chain[--n];
        a = oa[i]; e = oe[i];
        s = a * ((real)1.0 + e);
        *lo -= s; *hi += s;
    }
}

/* 3: a float returned (through __sret) */
real fdepth(u8 i) {
    real x = oa[i];
    if (oprim[i]) x = x * (real)0.5 + fdepth(oprim[i]);
    return x;
}

/* 4: f(b, a) */
int swap_sub(int a, int b, u8 n) {
    if (n == 0) return a - b;
    return swap_sub(b, a, n - 1) * 3 + a;
}
static int swap_loop(int a, int b, u8 n) {
    int r, t;
    int as[8];
    u8 k;
    for (k = 0; k < n; k++) { as[k] = a; t = a; a = b; b = t; }
    r = a - b;
    while (k) { k--; r = r * 3 + as[k]; }
    return r;
}

/* 5: another function called between */
static int twice(int x) { return x * 2; }
int chain_tw(u8 i, int acc) {
    int t = twice(acc) + i;
    if (i) t += chain_tw(i - 1, t);
    return t - acc;
}
static int chain_tw_loop(u8 i, int acc) {
    int ts[8], accs[8];
    u8 n = 0;
    int r;
    for (;;) {
        int t = twice(acc) + i;
        ts[n] = t; accs[n] = acc; n++;
        if (!i) break;
        acc = t; i--;
    }
    r = ts[n - 1] - accs[n - 1];
    while (--n) r = ts[n - 1] + r - accs[n - 1];
    return r;
}

/* 6 */
u32 sumto(u8 n) {
    if (n == 0) return 0;
    return sumto(n - 1) + n;
}

/* 7 */
static u8 seen;
int mix(u8 c, int w) {
    int r;
    if (c == 0) return w;
    r = mix(c - 1, w + c);
    if (r > 20) seen++;
    return r + c * w;
}
static int mix_loop(u8 c, int w) {
    u8 cs[8], n = 0;
    int ws[8], r;
    while (c) { cs[n] = c; ws[n] = w; n++; w = w + c; c--; }
    r = w;
    while (n) { n--; if (r > 20) seen++; r = r + cs[n] * ws[n]; }
    return r;
}

/* 8 */
u32 lsum(u8 d) {
    u8 k;
    u32 s = d;
    if (d == 0) return 1;
    for (k = 0; k < 3; k++) s += lsum(d - 1);
    return s;
}
static u32 lsum_loop(u8 d) {
    u32 v = 1;
    u8 k;
    for (k = 1; k <= d; k++) v = k + 3 * v;
    return v;
}

/* 9 */
static real half(real x) { return x * (real)0.5; }
u32 hsum(u8 i) {
    real h = half(oa[i]);
    u32 r = 0;
    if (oprim[i]) r = hsum(oprim[i]);
    h = h + fabs(oe[i] - (real)1.0);
    return r + (u32)(h * (real)100.0);
}
static u32 hsum_loop(u8 i) {
    u32 r = 0;
    for (;;) {
        r += (u32)((half(oa[i]) + fabs(oe[i] - (real)1.0)) * (real)100.0);
        if (!oprim[i]) break;
        i = oprim[i];
    }
    return r;
}

/* 10 */
u8 nx[8];
static u32 ext(u32 a) { return a + 1; }
u32 sh(u8 i) {
    u32 t1 = ext(i), t2;
    u32 keep;
    t2 = ext(t1 * 3);
    keep = t2 + t1 + 1000;
    if (nx[i]) keep += sh(nx[i]);
    return keep;
}
static u32 sh_loop(u8 i) {
    u32 s = 0;
    for (;;) {
        u32 t1 = i + 1, t2 = t1 * 3 + 1;
        s += t2 + t1 + 1000;
        if (!nx[i]) break;
        i = nx[i];
    }
    return s;
}

/* 11 */
typedef signed long s32;
s32 px[16], py[16], fsat[16];
static s32 mulq(s32 a, s32 b) { return (a >> 4) * (b >> 4); }
static void orb_rel(u8 i, s32 *x, s32 *y) { *x = (s32)i * 1000 + 7; *y = (s32)i * -300 + 11; }
void hpos(u8 i, s32 *x, s32 *y) {
    s32 rx, ry;
    u8 p;
    if (omode[i] == 3) { *x = px[i]; *y = py[i]; return; }
    if (i == 0) { *x = *y = 0; return; }
    orb_rel(i, x, y);
    p = oprim[i];
    if (p) {
        rx = -1; ry = -1;
        hpos(p, &rx, &ry);
        *x = rx + *x - mulq(*x, fsat[i]);
        *y = ry + *y - mulq(*y, fsat[i]);
    }
}
static void hpos_loop(u8 i, s32 *x, s32 *y) {
    u8 chain[8], n = 0;
    s32 ax, ay, ox, oy;
    while (omode[i] != 3 && i != 0 && oprim[i]) { chain[n++] = i; i = oprim[i]; }
    if (omode[i] == 3) { ax = px[i]; ay = py[i]; }
    else if (i == 0) { ax = ay = 0; }
    else orb_rel(i, &ax, &ay);
    while (n) {
        i = chain[--n];
        orb_rel(i, &ox, &oy);
        ax = ax + ox - mulq(ox, fsat[i]);
        ay = ay + oy - mulq(oy, fsat[i]);
    }
    *x = ax; *y = ay;
}

/* 12 */
void st(u8 i, real *p, real *v) {
    real pp[3], vp[3];
    u8 k;
    for (k = 0; k < 3; k++) { p[k] = oa[i] * (real)k; v[k] = oa[i] + (real)k; }
    if (oprim[i]) {
        st(oprim[i], pp, vp);
        for (k = 0; k < 3; k++) { p[k] = pp[k] * (real)0.5 + p[k]; v[k] = vp[k] + v[k]; }
    }
}
static void st_loop(u8 i, real *p, real *v) {
    u8 chain[8], n = 0, k;
    real ap[3], av[3];
    while (oprim[i]) { chain[n++] = i; i = oprim[i]; }
    for (k = 0; k < 3; k++) { ap[k] = oa[i] * (real)k; av[k] = oa[i] + (real)k; }
    while (n) {
        i = chain[--n];
        for (k = 0; k < 3; k++) { ap[k] = ap[k] * (real)0.5 + oa[i] * (real)k; av[k] = av[k] + (oa[i] + (real)k); }
    }
    for (k = 0; k < 3; k++) { p[k] = ap[k]; v[k] = av[k]; }
}
struct acc { int n; long sum; };
void sacc(u8 i, struct acc *a) {
    struct acc t;
    a->n = 1;
    a->sum = i;
    if (oprim[i]) {
        sacc(oprim[i], &t);
        a->n += t.n;
        a->sum += t.sum * 2;
    }
}

static void setup(void) {
    u8 i;
    for (i = 0; i < 16; i++) {
        oa[i] = (real)(i + 1) * (real)1.25;
        oe[i] = (real)i * (real)0.03125;
        omu[i] = (real)(i * 7 + 3);
        oprim[i] = 0;
        omode[i] = 1;
    }
    oprim[3] = 2; oprim[2] = 1;   /* the chain 3 -> 2 -> 1 */
    oprim[7] = 6;                 /* 7 -> 6 */
    omode[9] = 3; oprim[10] = 9;  /* 10 -> 9 (the end case first) */
    omode[0] = 0;
}

int main(void) {
    u8 i, ok;
    real l1, h1, l2, h2;
    setup();

    ok = 1;
    for (i = 0; i < 12; i++) if (vmax_x(i) != vmax_loop(i)) ok = 0;
    if (ok && vmax_x(3) != vmax_x(1)) RESULT(0) = 0x01;

    ok = 1;
    for (i = 1; i < 12; i++) {
        rrange(i, &l1, &h1);
        rrange_loop(i, &l2, &h2);
        if (l1 != l2 || h1 != h2) ok = 0;
    }
    if (ok) RESULT(1) = 0x02;

    /* 3 -> 2 -> 1: a3 * .5 + (a2 * .5 + a1) */
    if (fdepth(3) == oa[3] * (real)0.5 + (oa[2] * (real)0.5 + oa[1]) && fdepth(5) == oa[5]) RESULT(2) = 0x03;

    ok = 1;
    for (i = 0; i < 5; i++) if (swap_sub(100, 7, i) != swap_loop(100, 7, i)) ok = 0;
    if (ok && swap_sub(100, 7, 1) != swap_sub(100, 7, 2)) RESULT(3) = 0x04;

    ok = 1;
    for (i = 0; i < 6; i++) if (chain_tw(i, 5) != chain_tw_loop(i, 5)) ok = 0;
    if (ok) RESULT(4) = 0x05;

    if (sumto(40) == 820 && sumto(1) == 1) RESULT(5) = 0x06;

    {
        int r1, r2;
        u8 s1;
        seen = 0;
        r1 = mix(5, 3);
        s1 = seen;
        seen = 0;
        r2 = mix_loop(5, 3);
        if (r1 == r2 && s1 == seen && s1 != 0) RESULT(6) = 0x07;
    }

    ok = 1;
    for (i = 0; i < 5; i++) if (lsum(i) != lsum_loop(i)) ok = 0;
    if (ok) RESULT(7) = 0x08;

    ok = 1;
    for (i = 0; i < 12; i++) if (hsum(i) != hsum_loop(i)) ok = 0;
    if (ok && hsum(3) > hsum(1)) RESULT(8) = 0x09;

    for (i = 0; i < 7; i++) nx[i] = i + 1;
    nx[7] = 0;
    ok = 1;
    for (i = 0; i < 8; i++) if (sh(i) != sh_loop(i)) ok = 0;
    if (ok) RESULT(9) = 0x0A;

    for (i = 0; i < 16; i++) { px[i] = (s32)i * 55555 - 99999; py[i] = (s32)i * -777; fsat[i] = (s32)i * 3 + 1; }
    ok = 1;
    for (i = 0; i < 12; i++) {
        s32 x1, y1, x2, y2;
        hpos(i, &x1, &y1);
        hpos_loop(i, &x2, &y2);
        if (x1 != x2 || y1 != y2) ok = 0;
    }
    {
        s32 a, b, c, d;
        hpos(3, &a, &b);   /* 3 -> 2 -> 1: depth 3 */
        hpos(1, &c, &d);
        if (a == c) ok = 0;
    }
    if (ok) RESULT(10) = 0x0B;

    ok = 1;
    for (i = 0; i < 12; i++) {
        real p1[3], v1[3], p2[3], v2[3];
        u8 k;
        st(i, p1, v1);
        st_loop(i, p2, v2);
        for (k = 0; k < 3; k++) if (p1[k] != p2[k] || v1[k] != v2[k]) ok = 0;
    }
    {
        struct acc a3, a7;
        sacc(3, &a3);   /* 3 -> 2 -> 1: n 3, sum 3 + 2*(2 + 2*1) = 11 */
        sacc(7, &a7);   /* 7 -> 6: n 2, sum 7 + 2*6 = 19 */
        if (a3.n != 3 || a3.sum != 11 || a7.n != 2 || a7.sum != 19) ok = 0;
    }
    if (ok) RESULT(11) = 0x0C;

    RESULT(12) = 0xAA;
    return 0;
}
