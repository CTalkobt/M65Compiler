/* test_exit_peel_xemu.c — loop exit peeling (#1345): a while loop entered
 * after a store to a local its exit reads -- the way past the loop (not
 * entered) with its own test and copy of the exit, the local the stored
 * value there, the store moved into the loop's way; a value widened and
 * narrowed back folded (trunc (sext x) is x, trunc (asr (sext x), k) is
 * asr x, k; unsigned alike). puff's bits() signed, an unsigned one whose
 * exit writes the long and reads it again, a loop that runs on the way in.
 * Expected values computed outside cc45
 *
 * Results at $C0C0 (01 = pass):
 *   [0] bits(): the values read and the reader's state, alone and inlined
 *       in a loop (the fields in registers: the case peeled)
 *   [1] the unsigned readers
 *   [2] the loop that runs on the way in
 *   [3] the widened and narrowed values
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char U8;
typedef unsigned short U16;
typedef signed short S16;
typedef signed long S32;
typedef unsigned long U32;
static const U8 src[12] = {0xC3, 0x5A, 0x01, 0xFE, 0x80, 0x7F, 0x33, 0xCC, 0x0F, 0xF0, 0xA5, 0x96};
struct st { S16 bitbuf, bitcnt; U16 pos; };
static struct st gs, gs2 = {0, 0, 3};
/* puff's bits(): the refill loop runs when the buffer is short */
static S16 bits(struct st *s, S16 need) {
    S32 val = s->bitbuf;
    while (s->bitcnt < need) {
        val |= (S32)src[s->pos % 12] << s->bitcnt;
        s->pos++;
        s->bitcnt += 8;
    }
    s->bitbuf = (S16)(val >> need);
    s->bitcnt -= need;
    return (S16)(val & ((1L << need) - 1));
}
/* the same, unsigned, the long read again after a write in the exit */
static U16 ubuf, ucnt, upos;
static U16 ubits(U16 need) {
    U32 val = ubuf;
    while (ucnt < need) {
        val |= (U32)src[upos % 12] << ucnt;
        upos++;
        ucnt += 8;
    }
    ubuf = (U16)(val >> need);
    ucnt -= need;
    val = val + 1;
    return (U16)((val - 1) & ((1UL << need) - 1));
}
/* bits(s, 1) inlined in a loop, the reader's fields kept in registers
   (puff's decode) */
static S16 readn(struct st *s, U8 n) {
    S16 code = 0;
    U8 i;
    for (i = 0; i < n; i++) code = (S16)((code << 1) | bits(s, 1));
    return code;
}
struct ust { U16 buf, cnt, pos; };
static struct ust gu;
static U16 ubit(struct ust *s) {
    U32 val = s->buf;
    while (s->cnt < 1) {
        val |= (U32)src[s->pos % 12] << s->cnt;
        s->pos++;
        s->cnt += 8;
    }
    s->buf = (U16)(val >> 1);
    s->cnt -= 1;
    return (U16)(val & 1);
}
static U16 ureadn(struct ust *s, U8 n) {
    U16 code = 0;
    U8 i;
    for (i = 0; i < n; i++) code = (U16)((code << 1) | ubit(s));
    return code;
}
/* a loop that runs on the way in */
static U16 countdown(U16 n) {
    S32 acc = (S32)(S16)n;
    while (n > 3) { acc += n; n -= 2; }
    return (U16)(acc >> 2) ^ (U16)acc;
}
/* widened and narrowed back */
static U16 widen(S16 a, U16 b, signed char c, U8 d) {
    S32 la = a;
    U32 lb = b;
    S16 wc = c;
    U16 wd = d;
    U16 r = (U16)la;
    r ^= (U16)(la >> 3);
    r += (U16)(lb >> 5);
    r ^= (U16)lb;
    r += (U8)wc;
    r ^= (U8)(wc >> 2);
    r += (U8)(wd >> 1);
    r ^= (U8)wd;
    return r;
}
static const S16 needs[10] = {1, 1, 3, 1, 8, 1, 5, 1, 1, 12};
int main(void) {
    U16 h = 0, hu = 0;
    U8 i, j;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    for (j = 0; j < 3; j++)
        for (i = 0; i < 10; i++) h = (U16)(h * 31 + (U16)bits(&gs, needs[i]));
    OUT[0] = h == 0xF8F7 && (U16)gs.bitbuf == 0x0003 && gs.bitcnt == 2 && gs.pos == 13;
    for (j = 0; j < 3; j++)
        for (i = 0; i < 10; i++) hu = (U16)(hu * 31 + ubits((U16)needs[i]));
    OUT[1] = hu == 0xF8F7 && ubuf == 0x0003 && ucnt == 2 && upos == 13;
    OUT[0] = OUT[0] && (U16)readn(&gs, 5) == 0x001A && (U16)readn(&gs, 9) == 0x01A8 &&
             (U16)readn(&gs, 16) == 0x07F0 && (U16)gs.bitbuf == 0x0008 && gs.bitcnt == 4 && gs.pos == 17;
    OUT[0] = OUT[0] && (U16)readn(&gs2, 7) == 0x003F && (U16)readn(&gs2, 11) == 0x0407 && (U16)gs2.bitbuf == 0x001F &&
             gs2.bitcnt == 6 && gs2.pos == 6;
    OUT[1] = OUT[1] && ureadn(&gu, 5) == 0x0018 && ureadn(&gu, 9) == 0x00D6 && ureadn(&gu, 16) == 0xA01F &&
             gu.buf == 0x0003 && gu.cnt == 2 && gu.pos == 4;
    OUT[2] = countdown(0) == 0x0000 && countdown(3) == 0x0003 && countdown(100) == 0x08CE;
    OUT[3] = widen(-12345, 54321, -100, 200) == 0xE926 && widen(32767, 65535, 127, 255) == 0x8820 &&
             widen(-1, 0, -128, 0) == 0x0060;
    OUT[7] = 0xAA;
    return 0;
}
