/* test_scalar_promo_xemu.c — a field read and written in a loop kept in a
 * temp for it (#1351, ScalarPromotion): stored back where something in the
 * loop may read it, loaded again where something may write it, stored on
 * every way out
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a bit reader (puff's bits()): the fields right after the loop
 *   +1 a char read of the field's bytes in the loop sees its current value
 *   +2 a store into the field through an int * in the loop is seen
 *   +3 a call that changes the field in the loop is seen
 *   +4 a break and a return out of the loop store the field
 *   +5 two fields at other offsets, one read only
 *   +6 *p read through a pointer variable, p the field (a load through a
 *      variable's slot is a load through the pointer in it)
 *   +7 a callee's short parameter inlined: the caller's pointer of its
 *      name still an int's
 *   +8 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;

struct st { const u8 *in; unsigned long incnt; int bitbuf; int bitcnt; };
struct cnt { int n; int seen; u8 tag; };

static const u8 data[] = { 0xA5, 0x3C, 0xF0, 0x0F, 0x81, 0x7E };
struct cnt *gp;
u8 noise;

/* (not inlined: other files may call them) */
int bits(struct st *s, int need) {
    long val = s->bitbuf;
    while (s->bitcnt < need) {
        val |= (long)(s->in[s->incnt++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (int)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}
unsigned decode(struct st *s, u8 n) {   /* n bits, one at a time */
    unsigned code = 0;
    u8 i;
    for (i = 0; i < n; i++) code = (code << 1) | (unsigned)bits(s, 1);
    return code;
}
/* the low byte of c->n read through a char * each pass */
unsigned peek_sum(struct cnt *c, const u8 *b, u8 k) {
    unsigned sum = 0;
    u8 i;
    for (i = 0; i < k; i++) { c->n += 3; sum += b[0]; }
    return sum;
}
/* c->n stored through q each pass */
int poke(struct cnt *c, int *q, u8 k) {
    u8 i;
    for (i = 0; i < k; i++) { c->n += 1; *q = *q + 100; }
    return c->n;
}
void bump(void) { gp->n += 1000; noise++; }
int calls(struct cnt *c, u8 k) {
    u8 i;
    for (i = 0; i < k; i++) { c->n += 1; bump(); }
    return c->n;
}
int brk(struct cnt *c, u8 k) {
    u8 i;
    for (i = 0; i < 50; i++) {
        c->n += 2;
        if (i == k) break;
        if (c->n > 60) return -1;
    }
    return c->n;
}
int two(struct cnt *c, u8 k) {
    u8 i;
    for (i = 0; i < k; i++) { c->n += c->tag; c->seen = c->n; }
    return c->n;
}

struct s2 { int a; int n; };
int deref(int *p, struct cnt *q, u8 n) {
    int t = 0;
    u8 i;
    for (i = 0; i < n; i++) { q->n += 1; t += *p; }
    return t;
}
static int get(short *p) { return *p; }
int shadow(int *p, struct s2 *q, u8 n) {
    short s = 7;
    int t = get(&s);
    u8 i;
    for (i = 0; i < n; i++) { q->n += 1; t += p[1]; }
    return t;
}

int main(void) {
    struct st s = { data, 0, 0, 0 };
    struct cnt c;
    unsigned v1, v2;
    int r;

    /* +0: 12 bits, then 4: the first byte LSB first, ... */
    v1 = decode(&s, 12);
    v2 = decode(&s, 4);
    OUT[0] = v1 == 0xA5Cu && v2 == 0x3u && s.incnt == 2 && s.bitcnt == 0 && s.bitbuf == 0;
    /* (0xA5 = 10100101, read LSB first: 1,0,1,0,0,1,0,1 = 0xA5 reversed ...) */
    {
        /* the same by hand */
        const u8 *p = data;
        unsigned want = 0, w2 = 0;
        u8 k;
        for (k = 0; k < 12; k++) want = (want << 1) | ((p[k >> 3] >> (k & 7)) & 1);
        for (k = 12; k < 16; k++) w2 = (w2 << 1) | ((p[k >> 3] >> (k & 7)) & 1);
        OUT[0] = v1 == want && v2 == w2 && s.incnt == 2 && s.bitcnt == 0 && s.bitbuf == 0;
    }

    /* +1: n from 1, 3 added before each read: the reads see 4, 7, 10, 13 */
    c.n = 1; c.seen = 0; c.tag = 5;
    r = (int)peek_sum(&c, (const u8 *)&c.n, 4);
    OUT[1] = r == 4 + 7 + 10 + 13 && c.n == 13;

    /* +2: q is &c.n: each pass adds 1, then 100 */
    c.n = 5;
    r = poke(&c, &c.n, 3);
    OUT[2] = r == 5 + 3 * 101 && c.n == r;

    /* +3: each call adds 1000 */
    c.n = 7; gp = &c;
    r = calls(&c, 3);
    OUT[3] = r == 7 + 3 * 1001 && c.n == r;

    /* +4: break at i = 4 (n 10 + 10); the return when n > 60 */
    c.n = 10;
    r = brk(&c, 4);
    OUT[4] = r == 20 && c.n == 20;
    c.n = 10;
    r = brk(&c, 49);
    OUT[4] = OUT[4] && r == -1 && c.n == 62;

    /* +5 */
    c.n = 3; c.tag = 4; c.seen = 0;
    r = two(&c, 5);
    OUT[5] = r == 23 && c.seen == 23 && c.tag == 4;

    /* +6: p is &c.n, from 1: reads 2, 3, 4 */
    c.n = 1;
    r = deref(&c.n, &c, 3);
    OUT[6] = r == 9 && c.n == 4;

    /* +7: p + 1 is &q->n, from 1: 7 + reads 2, 3, 4 */
    {
        struct s2 q2 = { 0, 1 };
        r = shadow(&q2.a, &q2, 3);
        OUT[7] = r == 7 + 9 && q2.n == 4;
    }

    OUT[8] = 0xAA;
    return 0;
}
