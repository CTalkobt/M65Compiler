/* test_sp_flush_xemu.c — a field kept in a temp for a loop (scalar
 * promotion) whose inner loop -- a large one, a long shifted by a variable --
 * reads through a char pointer that may be the field: the temp stored back
 * before that read, in the inner loop, not on each way into it (puff2's
 * bits(), #1345). The inner loop runs no times, once or more; the read is
 * of the field itself in [1]. Expected values computed outside cc45
 *
 * Results at $C0C0 (01 = pass):
 *   [0] 40 reads of 1..3 bits from a 16-byte buffer: sum, position, state
 *   [1] the buffer is the field's own bytes: each refill reads its value now
 *   [2] no refill at all: the field in memory after the loop
 *   [3] 01
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct st { unsigned char *in; unsigned long incnt; signed short bitbuf; signed short bitcnt; };

static signed short bits(struct st *s, signed short need) {
    signed long val = s->bitbuf;
    while (s->bitcnt < need) {
        val |= (signed long)(s->in[s->incnt++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (signed short)(val >> need);
    s->bitcnt -= need;
    return (signed short)(val & ((1L << need) - 1));
}

static const unsigned char data[16] = {0x3A, 0xC5, 0x01, 0xFE, 0x77, 0x80, 0x12, 0xED,
                                       0x5B, 0xA4, 0x69, 0x96, 0x0F, 0xF0, 0x33, 0xCC};
static struct st s;

/* n reads of w bits (w 0: 1, 2, 3, 1, ...), folded as op says: bits()
 * inlined here, the field promoted for this loop */
static unsigned short readn(struct st *p, unsigned char n, unsigned char w, unsigned char op) {
    unsigned short acc = 0, sum = 0;
    unsigned char i;
    for (i = 0; i < n; i++) {
        signed short k = w ? w : 1 + (i % 3);
        unsigned short b = (unsigned short)bits(p, k);
        if (op == 0) {
            acc = (unsigned short)((acc << k) | b);
            sum = (unsigned short)(sum + acc + i);
        } else if (op == 1) {
            sum = (unsigned short)(sum * 3 + b);
        } else {
            sum = (unsigned short)((sum << 1) | b);
        }
    }
    return sum;
}

static unsigned char caseA(void) {
    s.in = (unsigned char *)data; s.incnt = 0; s.bitbuf = 0; s.bitcnt = 0;
    return readn(&s, 40, 0, 0) == 0xAC2C && s.incnt == 10 && (unsigned short)s.bitbuf == 0x0001 && s.bitcnt == 1;
}

static unsigned char caseB(void) {
    s.bitbuf = 0x1234; s.bitcnt = 0; s.in = (unsigned char *)&s.bitbuf; s.incnt = 0;
    return readn(&s, 5, 3, 1) == 0x01EA && s.incnt == 2 && (unsigned short)s.bitbuf == 0x0000 && s.bitcnt == 1;
}

static unsigned char caseC(void) {
    s.bitbuf = 0x5A5A; s.bitcnt = 15; s.in = 0; s.incnt = 0;
    return readn(&s, 5, 1, 2) == 0x000B && (unsigned short)s.bitbuf == 0x02D2 && s.bitcnt == 10;
}

int main(void) {
    OUT[0] = caseA();
    OUT[1] = caseB();
    OUT[2] = caseC();
    OUT[3] = 1;
    OUT[4] = OUT[5] = OUT[6] = 0;
    OUT[7] = 0xAA;
    return 0;
}
