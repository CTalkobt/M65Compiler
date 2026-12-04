/* test_time_asm_xemu.c — <time.h>'s calendar and strftime in assembly
 * (stdlib_asm/time_cal.s45, strftime.s45) against the C they replaced
 * (time_ref.h), field for field and character for character
 *   [0] gmtime: the ends of the time_t range, the epoch, leap days, year
 *       ends, and 400 times across the range
 *   [1] mktime: each of them back to its time
 *   [2] mktime normalizing: 300 struct tms with fields out of range
 *       (months -30..30, days -40..70, hours, minutes, seconds), the time and
 *       the normalized fields
 *   [3] strftime: every conversion (and E / O modifiers, an unknown one,
 *       a % at the end) for 150 of the times
 *   [4] strftime's sizes: max 0, 1, exactly enough, one short
 * The first difference: $C100 the check, $C101.. the time, $C110.. both
 * strings. Results at $C0C0 (01 pass), $AA after the last.
 */
#include "time_ref.h"
#include <stdlib.h>

#define R ((volatile unsigned char *)0xC0C0)
#define DIFF ((volatile unsigned char *)0xC100)

static const char all[] = "%a|%A|%b|%B|%c|%C|%d|%D|%e|%F|%g|%G|%h|%H|%I|%j|%m|%M|%n|%p|%r|%R|%S|%t|%T|%u|"
                          "%U|%V|%w|%W|%x|%X|%y|%Y|%z|%Z|%%|%Q|%Ey|%Od|%";
static char a[256], b[256];
static struct tm x, y;
static unsigned char noted;

static void note(unsigned char check, time_t t) {
    unsigned char i;
    if (noted) return;
    noted = 1;
    DIFF[0] = check;
    memcpy((void *)0xC101, &t, 4);
    for (i = 0; i < 40; i++) {
        DIFF[0x10 + i] = (unsigned char)a[i];
        DIFF[0x40 + i] = (unsigned char)b[i];
    }
}

static unsigned char same(const struct tm *p, const struct tm *q) {
    return !memcmp(p, q, sizeof *p);
}

/* the times: the edges first, then spread over the range */
static time_t when(unsigned int k) {
    static const time_t edge[] = {0, -1, 1, 86399, 86400, -86400, -86401, 2147483647L, -2147483647L - 1,
                                  5097600L,           /* 2000-02-29 */
                                  5184000L,           /* 2000-03-01 */
                                  31535999L,          /* 2000-12-31 23:59:59 */
                                  31622400L,          /* 2001-01-01 */
                                  -1609459200L,       /* 1949-01-01 */
                                  1000000000L, -1000000000L, 2100000000L};
    if (k < sizeof edge / sizeof edge[0]) return edge[k];
    return (time_t)((unsigned long)k * 10737418UL + 12345UL) - 2147483647L;   /* (wraps across) */
}

int main(void) {
    unsigned int k;
    unsigned char ok, i;
    time_t t, u;
    for (i = 0; i < 6; i++) R[i] = 0;
    DIFF[0] = 0;
    srand(9);

    for (ok = 1, k = 0; k < 417; k++) {             /* [0] */
        t = when(k);
        x = *gmtime(&t);
        y = *ref_gmtime(&t);
        if (!same(&x, &y)) { ok = 0; note(1, t); }
    }
    R[0] = ok;

    for (ok = 1, k = 0; k < 417; k++) {             /* [1] */
        t = when(k);
        x = *gmtime(&t);
        if (mktime(&x) != t) { ok = 0; note(2, t); }
    }
    R[1] = ok;

    for (ok = 1, k = 0; k < 300; k++) {             /* [2] */
        x.tm_year = 40 + rand() % 120;
        x.tm_mon = rand() % 61 - 30;
        x.tm_mday = rand() % 111 - 40;
        x.tm_hour = rand() % 80 - 30;
        x.tm_min = rand() % 200 - 70;
        x.tm_sec = rand() % 200 - 70;
        x.tm_wday = x.tm_yday = 77;
        y = x;
        t = mktime(&x);
        u = ref_mktime(&y);
        if (t != u || !same(&x, &y)) { ok = 0; note(3, t); }
    }
    R[2] = ok;

    for (ok = 1, k = 0; k < 417; k += 3) {          /* [3] */
        unsigned int n, m;
        t = when(k);
        x = *ref_gmtime(&t);
        n = strftime(a, sizeof a, all, &x);
        m = ref_strftime(b, sizeof b, all, &x);
        if (n != m || strcmp(a, b)) { ok = 0; note(4, t); }
    }
    R[3] = ok;

    {                                               /* [4] */
        unsigned int n;
        t = 1000000000L;
        x = *gmtime(&t);
        a[0] = 'q';
        ok = strftime(a, 0, "%Y", &x) == 0 && a[0] == 'q';
        ok = ok && strftime(a, 1, "%Y", &x) == 0 && a[0] == 0;
        n = ref_strftime(b, sizeof b, "%F %T", &x);
        ok = ok && strftime(a, n + 1, "%F %T", &x) == n && !strcmp(a, b);
        ok = ok && strftime(a, n, "%F %T", &x) == 0 && a[0] == 0;
        R[4] = ok;
    }

    R[5] = 0xAA;
    return 0;
}
