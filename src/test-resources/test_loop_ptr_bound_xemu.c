/* test_loop_ptr_bound_xemu.c — a byte array's index stepped by a
 * loop-invariant amount and tested against a constant: a pointer stepped and
 * tested against the element's address (#1244). The loop as written kept for
 * a step that would carry &a[K] past $FFFF; no trips when the index starts
 * past the bound; the index read after the loop: left as written
 *
 * Results at $C0C0 (01 = pass):
 *   +0 k <= K, a variable step: every 7th byte from 5, guards untouched
 *   +1 k < K, a constant step of 3, the last element K - 1 included
 *   +2 the index past the bound on the way in: no byte written
 *   +3 a step of $F000 (&a[K] + s carries): the loop as written, one trip
 *   +4 a step of $FFFA (the index wraps to 4, then past the bound): a[10], a[4]
 *   +5 the index read after the loop: its value past the bound
 *   +6 the loop entered again (an outer loop) with the index as it left it:
 *      no trips then
 *   +7 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned char lo_guard[4];
unsigned char arr[300];
unsigned char hi_guard[4];
volatile unsigned int vstep, vstart;
unsigned int after;

static void clear(void) {
    unsigned int i;
    for (i = 0; i < 300; i++) arr[i] = 0;
    for (i = 0; i < 4; i++) { lo_guard[i] = 0x5A; hi_guard[i] = 0xA5; }
}

static unsigned char guards_ok(void) {
    unsigned char i;
    for (i = 0; i < 4; i++)
        if (lo_guard[i] != 0x5A || hi_guard[i] != 0xA5) return 0;
    return 1;
}

static void mark_le(unsigned int k, unsigned int s) {
    for (; k <= 299; k += s) arr[k] = 1;
}

static void mark_lt3(unsigned int k) {
    for (; k < 299; k += 3) arr[k] = 2;
}

static unsigned int mark_keep(unsigned int k, unsigned int s) {
    for (; k <= 250; k += s) arr[k] = 3;
    return k;
}

static void reenter(unsigned int s) {
    unsigned int k = 0, n;
    for (n = 0; n < 3; n++) {
        for (; k <= 99; k += s) arr[k] = 4;
        s++;
    }
}

/* the bytes set to v: their count, and the sum of their positions */
static unsigned int count(unsigned char v, unsigned long* sum) {
    unsigned int i, n = 0;
    unsigned long t = 0;
    for (i = 0; i < 300; i++)
        if (arr[i] == v) { n++; t += i; }
    *sum = t;
    return n;
}

int main(void) {
    unsigned int n;
    unsigned long sum;

    /* 5, 12, ..., 299: 43 bytes, positions summing 43 * (5 + 299) / 2 */
    clear();
    vstep = 7; vstart = 5;
    mark_le(vstart, vstep);
    n = count(1, &sum);
    OUT[0] = n == 43 && sum == 6536UL && arr[299] == 1 && arr[4] == 0 && guards_ok();

    /* 2, 5, ..., 296 (299 is not below 299): 99 bytes */
    clear();
    vstart = 2;
    mark_lt3(vstart);
    n = count(2, &sum);
    OUT[1] = n == 99 && sum == 14751UL && arr[296] == 2 && arr[299] == 0 && guards_ok();

    clear();
    vstart = 300; vstep = 1;
    mark_le(vstart, vstep);
    vstart = 40000;
    mark_lt3(vstart);
    n = count(1, &sum) + count(2, &sum);
    OUT[2] = n == 0 && guards_ok();

    clear();
    vstart = 0; vstep = 0xF000;
    mark_le(vstart, vstep);
    n = count(1, &sum);
    OUT[3] = n == 1 && arr[0] == 1 && guards_ok();

    clear();
    vstart = 10; vstep = 0xFFFA;
    mark_le(vstart, vstep);
    n = count(1, &sum);
    OUT[4] = n == 2 && arr[10] == 1 && arr[4] == 1 && guards_ok();

    clear();
    vstart = 1; vstep = 10;
    after = mark_keep(vstart, vstep);
    n = count(3, &sum);
    OUT[5] = n == 25 && after == 251 && arr[241] == 3 && guards_ok();

    /* 0, 10, ..., 90 the first time; k is 100 after it: no more */
    clear();
    vstep = 10;
    reenter(vstep);
    n = count(4, &sum);
    OUT[6] = n == 10 && sum == 450UL && arr[91] == 0 && guards_ok();

    OUT[7] = 0xAA;
    return 0;
}
