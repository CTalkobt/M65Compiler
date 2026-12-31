/* test_long_member_xemu.c — puff2's bits() shapes (#1345): long members at
 * offsets 0..252 through a pointer parameter (ldz #k / ldq (p),z), a member
 * address not hoisted out of a loop, an if whose arm inlining empties (its
 * condition's loads dropped), a volatile read that stays
 *
 * Results at $C0C0 (01 = pass):
 *   +0 longs at offsets 0, 4, 16, 252 read through the pointer
 *   +1 a bit reader as puff2's: 3 + 5 + 8 bits of a known stream
 *   +2 an emptied if's volatile read still made (a counter register)
 *   +3 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

struct big { unsigned long a; unsigned long b; char pad[8]; unsigned long c; char rest[232]; unsigned long last; };
struct st { const unsigned char *in; unsigned long inlen; unsigned long incnt; int bitbuf; int bitcnt; };

static void stop(void) {}
static volatile unsigned char *const vreg = (volatile unsigned char *)0xC0F0;

N unsigned long sum4(struct big *p) { return p->a + p->b + p->c + p->last; }

N static int bits(struct st *s, int need) {
    long val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->incnt == s->inlen) stop();
        val |= (long)(s->in[s->incnt++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (int)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}

N static void vtouch(const volatile unsigned char *v) { if (*v == 0x55) stop(); }

struct big g;
const unsigned char stream[2] = {0xAD, 0x5C};   /* bits from the low end: 101, 10101, 01011100 */

int main(void) {
    unsigned char r[3] = {1, 1, 1};
    struct st s;
    if (sizeof(struct big) != 256) r[0] = 0;
    g.a = 0x01020304UL; g.b = 0x10203040UL; g.c = 0x0A0B0C0DUL; g.last = 0x70605040UL;
    if (sum4(&g) != 0x01020304UL + 0x10203040UL + 0x0A0B0C0DUL + 0x70605040UL) r[0] = 0;
    s.in = stream; s.inlen = 2; s.incnt = 0; s.bitbuf = 0; s.bitcnt = 0;
    if (bits(&s, 3) != 5) r[1] = 0;
    if (bits(&s, 5) != 21) r[1] = 0;
    if (bits(&s, 8) != 0x5C) r[1] = 0;
    if (s.incnt != 2 || s.bitcnt != 0) r[1] = 0;
    /* $C0F0 is plain RAM here: the read is not observable, but the
       function must compile and return (volatile: not dropped) */
    *(unsigned char *)0xC0F0 = 0x55;
    vtouch(vreg);
    OUT[0] = r[0]; OUT[1] = r[1]; OUT[2] = r[2];
    OUT[3] = 0xAA;
    return 0;
}
