/* test_frame_share_xemu.c — a stack-frame function's locals never live at
 * the same time share their frame bytes (#65); those live together keep
 * theirs
 *
 * Every function has a stack frame (#pragma cc45 recurse), and the values
 * live across calls (to test_sac_share_b.c's id: a real call) are in the
 * frame. Each part checks values that must survive while others are
 * written:
 *   [0] branches of an if / else chain, each with its own locals across calls
 *   [1] a loop: an accumulator read at the top and written at the bottom,
 *       a counter, and each pass's own locals
 *   [2] longs, and floats, in disjoint scopes beside a value live over both
 *   [3] a pointer whose member accesses are folded into it, read after
 *       other locals are written
 *   [4] a switch with locals per case, a value live over it
 *   [5] a loop made with goto, a value carried round it
 *   [6] recursion: locals live across the recursive call, and others not
 *   [7] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned int id(unsigned int v);          /* test_sac_share_b.c */
unsigned int sum_of(unsigned int *p);

#pragma cc45 recurse
unsigned int chain(unsigned char c) {
    unsigned int r = 0;
    if (c == 1) {
        unsigned int a = id(10), b = id(20);
        unsigned int d = id(a + b);
        r = a * 3 + b + d;                       /* 30 + 20 + 30 = 80 */
    } else if (c == 2) {
        unsigned int x = id(7), y = id(x * 2), z = id(y + x);
        r = x + y + z;                           /* 7 + 14 + 21 = 42 */
    } else {
        unsigned int p = id(100), q = id(p / 4);
        r = p - q + id(q);                       /* 100 - 25 + 25 = 100 */
    }
    return r;
}

#pragma cc45 recurse
unsigned int loop(unsigned char n) {
    unsigned int acc = id(1);
    unsigned char i;
    for (i = 0; i < n; i++) {
        unsigned int t = id(acc);                /* read at the top */
        unsigned int u = id(i);
        unsigned int w = id(t + u);
        acc = id(w + 1);                         /* written at the bottom */
    }
    return acc;                                  /* 1, 2, 4, 7, 11, 16 */
}

#pragma cc45 recurse
unsigned int longs(void) {
    unsigned int keep = id(5);
    unsigned long s = 0;
    {
        unsigned long a = (unsigned long)id(1000) * 70;   /* 70000 */
        s = a + id(keep);
    }
    {
        unsigned long b = (unsigned long)id(3) << 17;     /* 393216 */
        s += b + id(keep);
    }
    return (unsigned int)(s >> 4) + keep;   /* (70005 + 393221) >> 4 = 28951, + 5 */
}

#pragma cc45 recurse
unsigned int floats(void) {
    float keep = (float)id(2);
    float s;
    {
        float a = (float)id(7) * 2.5f;                    /* 17.5 */
        s = a + keep;                                     /* 19.5 */
    }
    {
        float b = (float)id(3) / 4.0f;                    /* 0.75 */
        s = s * b + (float)id(1);                         /* 15.625 */
    }
    return (unsigned int)(s * 8.0f) + (unsigned int)keep; /* 125 + 2 */
}

struct Rec { unsigned int a, b, c; };
struct Rec rec = { 11, 22, 33 };

#pragma cc45 recurse
unsigned int fold(unsigned char k) {
    struct Rec *p = &rec;
    unsigned int t = id(k);
    unsigned int u = id(t + 1);
    unsigned int v = id(u * 2);
    return p->a + p->c + t + u + v;          /* 11 + 33 + 3 + 4 + 8 = 59 */
}

#pragma cc45 recurse
unsigned int sw(unsigned char c) {
    unsigned int base = id(1000);
    unsigned int r;
    switch (c) {
        case 0: { unsigned int a = id(1), b = id(2); r = a + b; break; }
        case 1: { unsigned int x = id(30), y = id(x + 1); r = x * y; break; }
        default: { unsigned int m = id(9); r = m + id(m); break; }
    }
    return base + r;                         /* c = 1: 1000 + 930 */
}

#pragma cc45 recurse
unsigned int gotos(void) {
    unsigned int carry = id(0), n = id(0);
again:
    {
        unsigned int step = id(n + 1);
        carry = id(carry + step);
    }
    n = id(n + 1);
    if (n < 5) goto again;
    return carry;                            /* 1 + 2 + 3 + 4 + 5 = 15 */
}

#pragma cc45 recurse
unsigned int rec_sum(unsigned char d) {
    if (d == 0) return 0;
    unsigned int mine = id(d * 10);          /* live across the call */
    unsigned int below = rec_sum(d - 1);
    unsigned int extra = id(d);              /* only after it */
    unsigned int more = id(extra + 1);
    return mine + below + extra + more;      /* sum of 10d + d + d + 1 */
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    OUT[0] = (chain(1) == 80 && chain(2) == 42 && chain(3) == 100) ? 1 : 2;
    OUT[1] = (loop(5) == 16 && loop(0) == 1) ? 1 : 2;
    OUT[2] = (longs() == 28956 && floats() == 127) ? 1 : 2;
    OUT[3] = (fold(3) == 59) ? 1 : 2;
    OUT[4] = (sw(1) == 1930 && sw(0) == 1003 && sw(7) == 1018) ? 1 : 2;
    OUT[5] = (gotos() == 15) ? 1 : 2;
    OUT[6] = (rec_sum(4) == 12 * (1 + 2 + 3 + 4) + 4) ? 1 : 2;
    OUT[7] = 0xAA;
    return 0;
}
