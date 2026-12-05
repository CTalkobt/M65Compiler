/* bench_stdlib_critical.c — the time of the library's critical-path functions
 * (malloc / free, memcpy, memset, strlen, strcmp, qsort, bsearch, rand),
 * measured with <time.h>'s clock_us() (#982): run by `make bench-stdlib`
 * (src/test/bench_stdlib.sh) in xemu, which reads the results below from the
 * memory dump and prints the time per call.
 *
 * Results:
 *   $C0C0 + i   benchmark i's own check (01 = its results were right)
 *   $C0CC       $AA sentinel
 *   $C0D0 + 4i  benchmark i's time in microseconds (32 bits, low byte first),
 *               for all of its iterations (bench_stdlib.sh knows the counts)
 * xemu runs at the MEGA65's 40.5 MHz, but its timing is xemu's: a MEGA65's
 * own numbers come from running the program there.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define OK   ((volatile unsigned char *)0xC0C0)
#define TIME ((volatile unsigned long *)0xC0D0)
#define N    12

static volatile unsigned int sink;   /* (the results used: not optimized away) */
static unsigned long t0;
static unsigned char cur;

static void start(unsigned char i) { cur = i; t0 = clock_us(); }
static void stop(unsigned char ok) { TIME[cur] = clock_us() - t0; OK[cur] = ok; }

static signed int cmp_int(const void *a, const void *b) {
    signed int av = *(const signed int *)a, bv = *(const signed int *)b;
    return av < bv ? -1 : av > bv;
}

static unsigned char sorted(const signed int *a, unsigned char n) {
    unsigned int i;
    for (i = 1; i < n; i++)
        if (a[i - 1] > a[i]) return 0;
    return 1;
}

static char src[256], dst[256], buf[512];
static signed int arr[64], copy[32];
static const char lorem[] = "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor "
                            "incididunt ut labore et dolore magna aliqua.";

int main(void) {
    unsigned int i, j, ok;
    void *p[10];

    /* [0] malloc / free: 100 rounds of 10 blocks of 32 bytes */
    start(0);
    ok = 1;
    for (i = 0; i < 100; i++) {
        for (j = 0; j < 10; j++) ok &= (p[j] = malloc(32)) != 0;
        for (j = 0; j < 10; j++) free(p[j]);
    }
    stop(ok);

    /* [1] memcpy: 100 x 256 bytes */
    for (i = 0; i < 256; i++) src[i] = (char)i;
    start(1);
    for (i = 0; i < 100; i++) memcpy(dst, src, 256);
    stop(memcmp(dst, src, 256) == 0);

    /* [2] memset: 50 x 512 bytes */
    start(2);
    for (i = 0; i < 50; i++) memset(buf, 0xAA, 512);
    stop(buf[0] == (char)0xAA && buf[511] == (char)0xAA);

    /* [3] strlen of 5 characters, 1000 times */
    start(3);
    for (i = 0, j = 0; i < 1000; i++) j += strlen("hello" + (sink & 0));
    stop(j == 5000);

    /* [4] strlen of 123 characters, 100 times */
    start(4);
    for (i = 0, j = 0; i < 100; i++) j += strlen(lorem + (sink & 0));
    stop(j == 100 * (sizeof lorem - 1));

    /* [5] strcmp of equal strings (9 characters), 1000 times */
    strcpy(buf, "benchmark");
    start(5);
    for (i = 0, ok = 1; i < 1000; i++) ok &= strcmp(buf, "benchmark") == 0;
    stop(ok);

    /* [6] strcmp of strings different at the first character, 1000 times */
    start(6);
    for (i = 0, ok = 1; i < 1000; i++) ok &= strcmp(buf, "different") < 0;
    stop(ok);

    /* [7] qsort of 8 ints, 100 times */
    start(7);
    for (i = 0, ok = 1; i < 100; i++) {
        static const signed int init[8] = {7, 3, 8, 1, 5, 2, 6, 4};
        memcpy(copy, init, sizeof init);
        qsort(copy, 8, sizeof(signed int), cmp_int);
        ok &= sorted(copy, 8);
    }
    stop(ok);

    /* [8] qsort of 32 ints in reverse order, 10 times */
    start(8);
    for (j = 0, ok = 1; j < 10; j++) {
        for (i = 0; i < 32; i++) copy[i] = 32 - i;
        qsort(copy, 32, sizeof(signed int), cmp_int);
        ok &= sorted(copy, 32);
    }
    stop(ok);

    /* [9] bsearch in 64 ints, found, 1000 times; [10] not found */
    for (i = 0; i < 64; i++) arr[i] = (signed int)(i * 2);
    {
        signed int hit = 64, miss = 999;
        start(9);
        for (i = 0, ok = 1; i < 1000; i++) ok &= bsearch(&hit, arr, 64, sizeof(signed int), cmp_int) == &arr[32];
        stop(ok);
        start(10);
        for (i = 0, ok = 1; i < 1000; i++) ok &= bsearch(&miss, arr, 64, sizeof(signed int), cmp_int) == 0;
        stop(ok);
    }

    /* [11] rand, 10000 times */
    start(11);
    for (i = 0, j = 0; i < 10000; i++) j ^= (unsigned int)rand();
    sink = j;
    stop(1);

    OK[N] = 0xAA;
    return 0;
}
