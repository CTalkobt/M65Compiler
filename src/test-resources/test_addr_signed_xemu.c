/* test_addr_signed_xemu.c — a signed value read through & keeps its sign
 * (#1233), and addresses compare unsigned
 *
 * Results at $C0C0 (01 = pass):
 *   [0] signed int through &, widened to long: *&v, *&a[i], (&a[0])[i],
 *       (a + 0)[i], *(&a[0] + i), (&a[0])[1], an implicit conversion
 *   [1] the same of a struct member: (&q[j].x)[i], *(&q[j].x + i),
 *       (&q->x)[i + 2]
 *   [2] signed char through &: *&c, (&ca[0])[i], *(ca + i)
 *   [3] the forms that were right stay right: a[i], v, a named pointer,
 *       a signed int temporary; unsigned through & stays unsigned
 *   [4] compared and divided as signed: (&a[0])[i] < 0, *&v / 4 == -15,
 *       *&v >> 2 == -15
 *   [5] addresses compare unsigned, across $8000: signed pointers,
 *       &a[i], a + i, against $C800
 *   [6] $AA sentinel
 */
typedef struct {
    signed int x, y;
} pt;

#define OUT ((volatile unsigned char *)0xC0C0)

static signed int arr[4] = { 1, -60, 3, 4 };
static signed int v = -60;
static signed char c = -60;
static signed char ca[2] = { 1, -60 };
static unsigned int ua[2] = { 1, 65476 };
static signed long r;

static unsigned char ints(unsigned char a) {
    unsigned char ok = 1;
    ok &= (signed long)*&v == -60;
    ok &= (signed long)*&arr[a] == -60;
    ok &= (signed long)(&arr[0])[a] == -60;
    ok &= (signed long)(arr + 0)[a] == -60;
    ok &= (signed long)*(&arr[0] + a) == -60;
    ok &= (signed long)(&arr[0])[1] == -60;
    r = (&arr[0])[a];
    ok &= r == -60;
    return ok;
}

static unsigned char members(const pt *q, unsigned char a, unsigned char j) {
    unsigned char ok = 1;
    ok &= (signed long)(&q[j].x)[a] == -60;
    ok &= (signed long)*(&q[j].x + a) == -60;
    ok &= (signed long)(&q->x)[a + 2] == -60;
    return ok;
}

static unsigned char chars(unsigned char a) {
    unsigned char ok = 1;
    ok &= (signed long)*&c == -60;
    ok &= (signed long)(&ca[0])[a] == -60;
    ok &= (signed long)*(ca + a) == -60;
    ok &= (signed int)(&ca[0])[a] == -60;
    return ok;
}

static unsigned char unchanged(const pt *q, unsigned char a, unsigned char j) {
    unsigned char ok = 1;
    const signed int *w = &q[j].x;
    signed int t = (&arr[0])[a];
    ok &= (signed long)arr[a] == -60;
    ok &= (signed long)v == -60;
    ok &= (signed long)w[a] == -60;
    ok &= (signed long)t == -60;
    ok &= (unsigned long)(&ua[0])[a] == 65476UL;
    ok &= (unsigned long)*&ua[a] == 65476UL;
    return ok;
}

static unsigned char ops(unsigned char a) {
    unsigned char ok = 1;
    ok &= (&arr[0])[a] < 0;
    ok &= *&v / 4 == -15;
    ok &= (*&v >> 2) == -15;
    ok &= (&ca[0])[a] < 0;
    return ok;
}

static unsigned char addrs(void) {
    signed int *hi = (signed int *)0xC800, *lo = &arr[0];
    signed char *chi = (signed char *)0xC800;
    unsigned char ok = 1;
    ok &= hi > lo;
    ok &= lo < hi;
    ok &= &arr[1] < hi;
    ok &= arr < hi;
    ok &= arr + 1 < hi;
    ok &= &ca[0] < chi;
    ok &= !(hi < &arr[2]);
    ok &= hi >= &arr[3];
    ok &= &arr[3] > &arr[0];
    return ok;
}

int main(void) {
    static const pt q[] = { { 1, -60 }, { 160, -60 } };
    OUT[6] = 0;
    OUT[0] = ints(1);
    OUT[1] = members(q, 1, 1);
    OUT[2] = chars(1);
    OUT[3] = unchanged(q, 1, 1);
    OUT[4] = ops(1);
    OUT[5] = addrs();
    OUT[6] = 0xAA;
    return 0;
}
