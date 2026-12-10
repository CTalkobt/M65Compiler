/* test_csmith_found_xemu.c — what src/test/fuzz/run_csmith.sh found (#1097)
 *
 * A parameter T * const p is a constant pointer to writable data: *p = v
 * and *p |= v are fine (cc45 took the const for what p points to,
 * "Assignment to read-only location"; Csmith's int32_t * const p_43).
 * const T * const p still points to read-only data.
 *
 * A comparison or && || is an int: q || y, q a struct pointer and y a
 * long, took q's type name and was "a struct S with no operator&" in
 * (q || y) & y (Csmith seed 1087).
 *
 * A static-allocation call stored no argument the caller computed by && or
 * ||: its result is set to 1 on one path and 0 on the other, and the
 * constant-parameter analysis took the last definition (0) for its value at
 * every call (stack convention; Csmith seeds 1013 and 1085).
 *
 * Results at $C0C0 (01 = pass):
 *   [0] *p = v through T * const p     [1] *p |= v, *p += v
 *   [2] p[i] and p->m through T * const p
 *   [3] const T * const p read
 *   [4] (q || y) & y, (q != 0 && y) + y, (q == r) | y with struct pointers
 *   [5] f(v && 3, v), f(v || w, v): the && / || result reaches a char parameter
 *   [6] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct pt { int x, y; };

static void set(long * const p, long v) { *p = v; }
static void mix(long * const p) { *p |= 0x0F00L; *p += 1; }
static void fill(unsigned char * const b, unsigned char n) {
    unsigned char i;
    for (i = 0; i < n; i++) b[i] = (unsigned char)(i * 3);
}
static void move(struct pt * const q) { q->x += 10; (*q).y = -q->y; }
static long get(const long * const p) { return *p + 1; }

static long logic(const struct pt *q, const struct pt *r, long y) {
    return ((q || y) & y) + ((q != 0 && y) + y) + ((q == r) | y);
}

static signed char got;
static void take(signed char a, unsigned char b) { got = (signed char)(a + b); }

int main(void) {
    volatile unsigned char v = 6, w = 0;
    long a = 0, b = 0x10000L;
    unsigned char buf[5];
    struct pt s = { 1, 2 };
    set(&a, 123456L);
    OUT[0] = a == 123456L;
    mix(&b);
    OUT[1] = b == 0x10F01L;
    fill(buf, 5);
    move(&s);
    OUT[2] = buf[0] == 0 && buf[4] == 12 && s.x == 11 && s.y == -2;
    OUT[3] = get(&a) == 123457L;
    /* (1 & 0x10001) + (1 + 0x10001) + (0 | 0x10001) = 1 + 0x10002 + 0x10001 */
    OUT[4] = logic(&s, 0, 0x10001L) == 0x20004L && logic(0, 0, 4) == 0 + 4 + 5;
    take(v && 3, v);
    OUT[5] = got == 7;
    take(w || w, v);
    OUT[5] &= got == 6;
    take(v || w, w);
    OUT[5] &= got == 1;
    OUT[6] = 0xAA;
    return 0;
}
