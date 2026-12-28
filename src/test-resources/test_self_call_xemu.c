/* test_self_call_xemu.c — a function in static allocation that calls itself
 * (#1256): its argument copied into its slots and the call past the entry
 * thunk; only the values live after a call saved (a result set on another
 * path not); the call read as reading its own base-page block. A loop's
 * store of a[k] stepping by a variable (the pointer's low byte set once,
 * before the loop; the index reloaded as tya)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 fib(20) = 6765
 *   +1 two parameters, both read after the calls: ack(2, 3) = 9
 *   +2 a local live across the call, another set after it: sum of a tree
 *   +3 a char parameter and a long result: pow3(9) = 19683
 *   +4 a sieve of 1001 flags: 303 counted
 *   +5 flags stepped by a variable, other bytes untouched
 *   +6 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

volatile unsigned char sinkv;

unsigned int fib(unsigned int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

unsigned int ack(unsigned int m, unsigned int n) {
    if (m == 0) return n + 1;
    if (n == 0) return ack(m - 1, 1);
    return ack(m - 1, ack(m, n - 1));
}

/* a complete binary tree of depth d, node values by position */
unsigned int tsum(unsigned char d, unsigned int v) {
    unsigned int left, r;
    if (d == 0) return v;
    left = tsum(d - 1, v * 2);
    r = left + tsum(d - 1, v * 2 + 1);
    return r;
}

unsigned long pow3(unsigned char e) { return e == 0 ? 1UL : 3UL * pow3(e - 1); }

unsigned char flags[1001];
unsigned char guard[4];

static unsigned int sieve(void) {
    unsigned int i, k, prime, count = 0;
    for (i = 0; i <= 1000; i++) flags[i] = 1;
    for (i = 0; i <= 1000; i++) {
        if (flags[i]) {
            prime = i + i + 3;
            for (k = i + prime; k <= 1000; k += prime) flags[k] = 0;
            count++;
        }
    }
    return count;
}

int main(void) {
    unsigned int s, k;
    unsigned char ok;
    OUT[0] = fib(20) == 6765;
    OUT[1] = ack(2, 3) == 9;
    /* depth 4: leaves 16..31, sum 376 */
    OUT[2] = tsum(4, 1) == 376;
    OUT[3] = pow3(9) == 19683UL;
    guard[0] = guard[1] = guard[2] = guard[3] = 0x5A;
    s = sieve();
    /* the sieve's count (i to 1000, k from i + 2i + 3): 303 */
    OUT[4] = s == 303;
    ok = guard[0] == 0x5A && guard[1] == 0x5A && guard[2] == 0x5A && guard[3] == 0x5A;
    for (k = 0, s = 0; k <= 1000; k++) s += flags[k];
    OUT[5] = ok && s == 303;
    OUT[6] = 0xAA;
    sinkv = 0;
    return 0;
}
