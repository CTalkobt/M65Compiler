/* lto_isr/b.c — the other half of lto_isr's cycles; see a.c */

unsigned char is_even(unsigned int n);
unsigned int down_a(unsigned int n);

unsigned char is_odd(unsigned int n) { return n == 0 ? 0 : is_even(n - 1); }

unsigned int leaf_sum(unsigned int a, unsigned int b);
unsigned int down_b(unsigned int n) {
    if (n == 0) return 0;
    unsigned int sq = n * n;
    unsigned int below = down_a(n - 1);
    return leaf_sum(sq, below) + n;
}

/* on no cycle: static allocation */
unsigned int leaf_sum(unsigned int a, unsigned int b) { return a + b; }

/* static allocation, an array of its own (overlaid with what is never
   active with it: not with a.c's outer, which calls it through the cycle) */
unsigned int mix(unsigned char k) {
    unsigned char t[8];
    unsigned char j;
    unsigned int s = 0;
    for (j = 0; j < 8; j++) t[j] = (unsigned char)(k + j);
    for (j = 0; j < 8; j++) s += (unsigned int)t[j] * (j + 1);
    return s;
}

/* small: inlined into a.c's handler across files (B7) */
unsigned char twice(unsigned char v) { return v + v; }
