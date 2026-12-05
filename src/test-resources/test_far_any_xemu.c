/* test_far_any_xemu.c — any type through a far pointer (#988): floats,
 * structs and unions (copied in and out: loads and stores up to 8 bytes, a
 * DMA job above), bit-fields, pointers changed in place, long long. Each
 * result is checked against the same done on near objects. Data in bank 4
 * ($40400-$407FF).
 *
 * Results at $C0C0 (01 = pass):
 *   +0 floats: =, op=, chained, through parameters, -*p
 *   +1 float members, a 2-D float array through a far row pointer
 *   +2 small structs (2, 4, 5 bytes) far <-> near, far -> far
 *   +3 a 20-byte struct: in, out, far -> far, by value, returned
 *   +4 bit-fields: read, =, op=, ++, a signed one
 *   +5 a pointer member: +=, ++, --
 *   +6 long long: =, +=, read
 *   +7 unions; ++ of a float
 *   +8 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct S2 { int a; };
struct S4 { char a; char b; int c; };
struct S5 { int a; char b; int c; };
struct Big { long v[5]; };
struct Fp { float x, y; char tag; };
struct Bf { unsigned lo : 3; signed int mid : 5; unsigned hi : 8; };
struct Pm { char *p; int n; };
union U { long l; char c[4]; float f; };

char text[8] = "abcdefg";

static void outs(float __far *p, float __far *q, float v) {
    *p = v;
    *q = -*p * 2.0f;
}
static long bigsum(struct Big b) { return b.v[0] + b.v[4]; }
static struct Big bigget(struct Big __far *p) { return *p; }
static float fget(float __far *p, int i) { return p[i]; }

int main(void) {
    float __far *fa = (float __far *)0x40400;
    float __far *fb = (float __far *)0x40440;
    float na[10], nb[10];
    struct Fp __far *fp = (struct Fp __far *)0x40480;
    float (__far *m)[3] = (float (__far *)[3])0x404C0;
    struct S2 __far *p2 = (struct S2 __far *)0x40500;
    struct S4 __far *p4 = (struct S4 __far *)0x40510;
    struct S5 __far *p5 = (struct S5 __far *)0x40520;
    struct Big __far *pb = (struct Big __far *)0x40540;
    struct Bf __far *bf = (struct Bf __far *)0x40580;
    struct Pm __far *pm = (struct Pm __far *)0x40590;
    long long __far *ll = (long long __far *)0x405A0;
    union U __far *pu = (union U __far *)0x405B0;
    struct S2 s2;
    struct S4 s4;
    struct S5 s5;
    struct Big big;
    struct Bf nbf;
    long long x;
    float f, g;
    unsigned char i, ok;

    /* +0 floats */
    for (i = 0; i < 10; ++i) { fa[i] = fb[i] = i + 0.25f; na[i] = nb[i] = i + 0.25f; }
    for (i = 0; i < 10; ++i) { fa[i] += fb[i] * 0.5f; na[i] += nb[i] * 0.5f; }
    outs(&fa[1], &fb[1], 1.5f);
    ok = 1;
    for (i = 2; i < 10; ++i) if (fa[i] != na[i] || fb[i] != nb[i]) ok = 0;
    f = fa[1];
    g = fb[1];
    OUT[0] = ok && (long)(f * 1000) == 1500 && (long)(g * 1000) == -3000 && (long)(-*fa * 100) == -37 &&
             fget(fa, 3) == na[3] && fa[5] * 2.0f == na[5] * 2.0f;

    /* +1 float members, rows */
    fp->x = 2.5f; fp->y = fp->x * 4.0f; fp->tag = 'z'; fp->y -= 1.0f;
    for (i = 0; i < 2; ++i) { m[i][0] = i; m[i][1] = i + 0.5f; m[i][2] = m[i][0] + m[i][1]; }
    OUT[1] = fp->y == 9.0f && fp->x == 2.5f && fp->tag == 'z' && m[1][2] == 2.5f && m[0][2] == 0.5f;

    /* +2 small structs */
    s2.a = 0x1234; *p2 = s2; s2.a = 0; s2 = *p2;
    s4.a = 1; s4.b = 2; s4.c = 0x5678; *p4 = s4; s4.c = 0; s4 = *p4;
    s5.a = 0x1111; s5.b = 0x22; s5.c = 0x3333; p5[0] = s5; p5[1] = p5[0]; p5[1].b = 0x44; s5 = p5[1];
    OUT[2] = s2.a == 0x1234 && s4.a == 1 && s4.b == 2 && s4.c == 0x5678 && s5.a == 0x1111 && s5.b == 0x44 &&
             s5.c == 0x3333 && p5[0].b == 0x22 && p2->a == 0x1234;

    /* +3 a large struct */
    for (i = 0; i < 5; ++i) big.v[i] = 100000L * (i + 1);
    pb[0] = big;
    pb[1] = pb[0];
    pb[1].v[4] = 7;
    big = pb[1];
    OUT[3] = big.v[0] == 100000L && big.v[3] == 400000L && big.v[4] == 7 && pb[0].v[4] == 500000L &&
             bigsum(pb[0]) == 600000L && bigget(pb + 1).v[2] == 300000L;

    /* +4 bit-fields */
    nbf.lo = 5; nbf.mid = -3; nbf.hi = 200;
    *(long __far *)bf = 0;
    bf->lo = 5; bf->mid = -3; bf->hi = 200;
    bf->hi += 30; nbf.hi += 30;
    bf->lo++; nbf.lo++;
    bf->mid -= 4; nbf.mid -= 4;
    OUT[4] = bf->lo == nbf.lo && bf->mid == nbf.mid && bf->hi == nbf.hi && bf->mid == -7 && bf->hi == 230 &&
             bf->lo == 6;

    /* +5 a pointer member */
    pm->p = text; pm->n = 3;
    pm->p += 2; pm->p++;
    i = *pm->p;
    pm->p--;
    OUT[5] = i == 'd' && *pm->p == 'c' && pm->n == 3;

    /* +6 long long */
    *ll = 5; *ll += 3; ll[1] = *ll * 2;
    x = ll[1];
    OUT[6] = x == 16 && *ll == 8;

    /* +7 unions; a float ++ */
    pu->l = 0x11223344L;
    pu->c[0] = 0x55;
    pu[1] = pu[0];
    fa[0] = 1.5f;
    fa[0]++;
    f = fa[0]--;
    OUT[7] = pu[1].l == 0x11223355L && f == 2.5f && fa[0] == 1.5f;

    OUT[8] = 0xAA;
    return 0;
}
