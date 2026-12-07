/* lto_cycle/b.c — the other half of lto_cycle's cycles; see a.c */

unsigned char is_even(unsigned int n);
unsigned int down_a(unsigned int n);
unsigned int tri_c(unsigned int n);

unsigned char is_odd(unsigned int n) { return n == 0 ? 0 : is_even(n - 1); }

/* each level keeps n and its square across the call into a.c */
unsigned int leaf_sum(unsigned int a, unsigned int b);
unsigned int down_b(unsigned int n) {
    if (n == 0) return 0;
    unsigned int sq = n * n;
    unsigned int below = down_a(n - 1);
    return leaf_sum(sq, below) + n;
}

/* tri_b: a level that doubles */
unsigned int tri_b(unsigned int n) { return n == 0 ? 0 : tri_c(n - 1) + n * 2; }

/* on no cycle */
unsigned int leaf_sum(unsigned int a, unsigned int b) { return a + b; }
