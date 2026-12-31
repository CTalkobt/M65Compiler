/* test_coalesce_xemu.c — copies sharing a location (#1353)
 *
 * The register allocator puts d = copy s on s's bytes when wherever d is
 * live the bytes hold both: s a temporary in the base-page pool or a
 * parameter in the base-page parameter block (no call while d is live: a
 * call stages its arguments there); never a variable in the frame (cases 5
 * and 6). IncrementSink moves x = t + c (t = copy x) after t's last use.
 * Each case checks that a value which must differ from its copy keeps its
 * own location.
 * Each check writes 1 at $C0C0 + i (0 if wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 01 01 01 01 01 01 01 01 01 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

volatile int vz = 0, v1 = 1, v7 = 7;
unsigned char buf[16] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25};

__attribute__((noinline)) static int id(int x) { return x; }

/* [0] a post-increment whose old value is read after it (sunk) */
__attribute__((noinline)) static int postinc(unsigned char *p, int n)
{
    int i = v1, s = 0;
    while (n--) {
        s += p[i++];        /* t = i; i = t + 1; p[t] */
        s += i;             /* the new i */
    }
    return s * 100 + i;
}

/* [1] the same with the counter read between the copy and the old value's
 * use: not moved */
__attribute__((noinline)) static int postinc_used(unsigned char *p, int n)
{
    int i = v1, s = 0, t;
    while (n--) {
        t = i;
        i = t + 1;
        s += i * 3 + p[t];
    }
    return s;
}

/* [2] a parameter copied, then a call with other arguments while the copy
 * is live: the copy keeps its own bytes */
__attribute__((noinline)) static int param_call(int a, int b)
{
    int c = a;              /* a copy of a */
    int r = id(b + 1);      /* the call stages b + 1 where a was */
    return c * 1000 + r;
}

/* [3] a parameter copied with no call: may share; a changed after */
__attribute__((noinline)) static int param_nocall(int a, int b)
{
    int c = a;
    a = b;
    return c * 100 + a;
}

/* [4] a copy chain: x, y = x, z = y, all read at the end */
__attribute__((noinline)) static int chain(int n)
{
    int x = n * 3;
    int y = x;
    int z = y;
    return x + y * 10 + z * 100;
}

/* [5] a local copied, the local changed while the copy is live, a call
 * between (the copy in the frame) */
__attribute__((noinline)) static int frame_changed(int n)
{
    int a = n + v1;
    int c = a;
    a = id(a + 5);
    return c * 100 + a;
}

/* [6] a local whose address is taken, copied, changed through a pointer
 * across a call */
__attribute__((noinline)) static void bump(int *p) { *p += 40; }
__attribute__((noinline)) static int frame_addr(int n)
{
    int a = n;
    int c = a;
    bump(&a);
    return c * 1000 + a;
}

/* [7] a 32-bit post-increment (puff2's count) */
__attribute__((noinline)) static long postinc32(unsigned char *p)
{
    long cnt = v1;
    long s = 0;
    int k;
    for (k = 0; k < 4; k++) {
        s += p[cnt++];
    }
    return s * 100 + cnt;
}

/* [8] a post-decrement whose old value is the loop test */
__attribute__((noinline)) static int postdec(int n)
{
    int s = 0;
    while (n-- > 0) s += n;
    return s * 10 + (n + 1);
}

/* [9] puff2's shape: a struct's count, kept in a temporary for the loop
 * (ScalarPromotion), post-incremented to index the input: the update sunk
 * below the read through the old count */
struct st { unsigned char *in; unsigned int cnt; long acc; };
__attribute__((noinline)) static long field_postinc(struct st *s, int n)
{
    while (n-- > 0)
        s->acc = (s->acc << 2) + s->in[s->cnt++];
    return s->acc * 100 + s->cnt;
}

int main(void)
{
    /* i: 1..4; s = (11+2) + (12+3) + (13+4) + (14+5) = 64; i = 5 */
    RESULT(0) = postinc(buf, 4) == 64 * 100 + 5;
    /* i -> 2,3,4: (6+11) + (9+12) + (12+13) = 63 */
    RESULT(1) = postinc_used(buf, 3) == 63;
    RESULT(2) = param_call(v7, 20) == 7 * 1000 + 21;
    RESULT(3) = param_nocall(v7, 9) == 7 * 100 + 9;
    RESULT(4) = chain(v7) == 21 + 210 + 2100;
    RESULT(5) = frame_changed(v7) == 8 * 100 + 13;
    RESULT(6) = frame_addr(v7) == 7 * 1000 + 47;
    RESULT(7) = postinc32(buf) == (11L + 12 + 13 + 14) * 100 + 5;
    /* n: 4 -> 3,2,1,0: s = 6; n ends at -1 */
    RESULT(8) = postdec(4 + vz) == 6 * 10 + 0;
    {
        struct st s9 = { buf, 2, 0 };
        /* acc = ((12*4 + 13)*4 + 14) = 258; cnt = 5 */
        RESULT(9) = field_postinc(&s9, 3 + vz) == 258L * 100 + 5;
    }
    RESULT(10) = 0xAA;
    return 0;
}
