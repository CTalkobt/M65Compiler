/* lto_cycle/a.c — call cycles that cross files, under static allocation
 * (LTO stage B5, #1054). No function says #pragma cc45 recurse. Without LTO,
 * ln45 rejects the program (static-allocation functions on a cross-module
 * call cycle); with LTO, ln45 sees the cycles in the program's IR and
 * generates their functions as cc45 would within one file.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] a two-file cycle: even / odd
 *   [1] locals live across the cycle's calls (each level's own values)
 *   [2] a three-function cycle over both files, a parameter used after the calls
 *   [3] a function on no cycle, called from one, keeps static allocation and works
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

/* in b.c */
unsigned char is_odd(unsigned int n);
unsigned int down_b(unsigned int n);
unsigned int tri_b(unsigned int n);
unsigned int leaf_sum(unsigned int a, unsigned int b);

unsigned char is_even(unsigned int n) { return n == 0 ? 1 : is_odd(n - 1); }

/* each level keeps n and its square across the call into b.c */
unsigned int down_a(unsigned int n) {
    if (n == 0) return 0;
    unsigned int sq = n * n;
    unsigned int below = down_b(n - 1);
    return leaf_sum(sq, below) + n;          /* sum of n * n + n */
}

/* tri_a -> tri_b -> tri_c -> tri_a */
unsigned int tri_c(unsigned int n);
unsigned int tri_a(unsigned int n) { return n == 0 ? 0 : tri_b(n - 1) + n; }
unsigned int tri_c(unsigned int n) {
    if (n == 0) return 100;
    unsigned int r = tri_a(n - 1);
    return r + n * 3;                        /* n read after the call */
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 5; i++) OUT[i] = 0;
    OUT[0] = (is_even(10) && !is_even(7) && is_odd(9)) ? 1 : 2;
    OUT[1] = (down_a(6) == 112) ? 1 : 2;     /* k * k + k for k = 1..6: 91 + 21 */
    OUT[2] = (tri_a(8) == 166) ? 1 : 2;      /* 8 + 14 + 18 + 5 + 8 + 9 + 2 + 2 + 100 */
    OUT[3] = (leaf_sum(40, 2) == 42) ? 1 : 2;
    OUT[4] = 0xAA;
    return 0;
}
