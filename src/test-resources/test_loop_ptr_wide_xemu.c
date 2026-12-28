/* test_loop_ptr_wide_xemu.c — wider elements through a stepped pointer
 * (#1272): a counted loop over a 16-bit array as a pointer tested != its
 * end (-floop-pointer-bound), a 16-bit element's address as a variable
 * stepped by 2 (loop strength reduction), and the doubling of the index
 * (tay / tya, not pha / pla)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a[i] = f(i), i < 300 from 0 (sort's fill loop)
 *   +1 a step of 3, i <= 297 (the end past the last element)
 *   +2 i read after the loop: its value 300
 *   +3 the variable the next loop's too (i = 1 again; insertion sort)
 *   +4 sum of a[i] ^ i (the address stepped, i read beside it)
 *   +5 longs and 3-byte structs
 *   +6 a start the loop does not know (the loop kept for a wrap)
 *   +7 a[j - 1] beside a[j], j counting down
 *   +8 the index doubled in an expression, Y live around it
 *   +9 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N 300

unsigned int a[N];
unsigned long L[100];
struct rgb { unsigned char r, g, b; } px[120];
volatile unsigned char vz;
volatile unsigned int vstart;

static unsigned char t_fill(void) {
    unsigned int i, x = 7 + vz;
    for (i = 0; i < N; i++) { x = x * 25173u + 13849u; a[i] = x; }
    x = 7 + vz;
    for (i = 0; i < N; i++) {
        x = x * 25173u + 13849u;
        if (a[i] != x) return 0;
    }
    return 1;
}

static unsigned char t_step3(void) {
    unsigned int i;
    for (i = 0; i < N; i++) a[i] = 0xFFFF;
    for (i = 0; i <= 297; i += 3) a[i] = i + vz;
    for (i = 0; i < N; i++) {
        unsigned int want = (i % 3 == 0) ? i : 0xFFFF;
        if (a[i] != want) return 0;
    }
    return 1;
}

static unsigned char t_after(void) {
    unsigned int i;
    for (i = 0; i < N; i++) a[i] = i * 2 + vz;
    if (i != N) return 0;
    return a[N - 1] == 2 * (N - 1);
}

static unsigned char t_sort(void) {
    unsigned int i, j, v, x = 99 + vz;
    for (i = 0; i < N; i++) { x = x * 31421u + 6927u; a[i] = x; }
    for (i = 1; i < N; i++) {
        v = a[i]; j = i;
        while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
    for (i = 1; i < N; i++)
        if (a[i - 1] > a[i]) return 0;
    return 1;
}

static unsigned char t_xorsum(void) {
    unsigned int i;
    unsigned long sum = 0, want = 0;
    for (i = 0; i < N; i++) a[i] = i * 5 + vz;
    for (i = 0; i < N; i++) sum += a[i] ^ i;
    for (i = 0; i < N; i++) want += (unsigned int)(i * 5) ^ i;
    return sum == want;
}

static unsigned char t_wider(void) {
    unsigned int i;
    for (i = 0; i < 100; i++) L[i] = 0x10000ul * i + i + vz;
    for (i = 0; i < 120; i++) { px[i].r = i; px[i].g = i + 1; px[i].b = i + 2 + vz; }
    for (i = 0; i < 100; i++)
        if (L[i] != 0x10000ul * i + i) return 0;
    for (i = 0; i < 120; i++)
        if (px[i].r != (unsigned char)i || px[i].g != (unsigned char)(i + 1) || px[i].b != (unsigned char)(i + 2))
            return 0;
    return 1;
}

static unsigned char t_unknown(void) {
    unsigned int i;
    for (i = 0; i < N; i++) a[i] = 1;
    for (i = vstart; i < N; i++) a[i] = 2 + vz;
    for (i = 0; i < N; i++)
        if (a[i] != (i < 250 ? 1 : 2)) return 0;
    /* a start past the end: the loop does not run */
    vstart = 400;
    for (i = vstart; i < N; i++) a[i] = 3;
    for (i = 0; i < N; i++)
        if (a[i] == 3) return 0;
    return 1;
}

static unsigned char t_down(void) {
    unsigned int i, j;
    for (i = 0; i < N; i++) a[i] = i + vz;
    j = N - 1;
    while (j > 0) { a[j] = a[j - 1] + 1000; j--; }
    if (a[0] != 0) return 0;
    for (i = 1; i < N; i++)
        if (a[i] != i - 1 + 1000) return 0;
    return 1;
}

static unsigned int idx2(unsigned int i, unsigned char y) {
    /* the doubling with y wanted after it */
    return a[i] + y + a[i + 1] * y;
}

static unsigned char t_double(void) {
    unsigned int i;
    unsigned char y = 3 + vz;
    for (i = 0; i < N; i++) a[i] = i;
    for (i = 0; i + 1 < N; i += 37)
        if (idx2(i, y) != i + y + (i + 1) * y) return 0;
    return 1;
}

int main(void) {
    unsigned char k = 0;
    vstart = 250;
    OUT[k++] = t_fill();
    OUT[k++] = t_step3();
    OUT[k++] = t_after();
    OUT[k++] = t_sort();
    OUT[k++] = t_xorsum();
    OUT[k++] = t_wider();
    OUT[k++] = t_unknown();
    OUT[k++] = t_down();
    OUT[k++] = t_double();
    OUT[k] = 0xAA;
    return 0;
}
