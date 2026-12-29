/* test_auto_striped_xemu.c — -fauto-striped (#1272): static arrays used only
 * as a[i], a[i].m and sizeof, with run-time indexes, kept as if declared
 * __striped at -O2 / -O3 / -Os; the others as written. The same results
 * either way. Results at $C0C0 (01 each, $AA after):
 *   1  unsigned int: written, summed, reversed (striped)
 *   2  a const table read by a computed index, i[a] (striped)
 *   3  long elements, a struct's members (striped)
 *   4  a static local array kept between calls (striped)
 *   5  sizeof the array and of an element (striped)
 *   6  not striped: &a[i], the array passed to a function, more constant
 *      indexes than run-time ones, a name a local shadows
 *   7  a struct element copied whole (not striped) next to its members read
 */
typedef unsigned char u8;
typedef unsigned int u16;

volatile u8 *res = (volatile u8 *)0xC0C0;

static u16 w[40];
static const u16 tab[8] = {1, 10, 100, 1000, 10000, 2, 20, 200};
static long lg[12];
struct Mob { u8 x; u16 hp; signed char dy; };
static struct Mob mob[6];

static u16 n_calls(void) {
    static u16 seen[3];
    u8 i;
    u16 s = 0;
    for (i = 0; i < 3; i++) seen[i] += i + 1;
    for (i = 0; i < 3; i++) s += seen[i];
    return s;
}

static u16 sz[17];

/* not striped */
static u16 addr_taken[10];
static u16 passed[10];
static u16 mostly_const[4];
static u16 shadowed[5];
static struct Mob copied[4];

static u16 sum_of(const u16 *p, u8 n) { u16 s = 0; while (n--) s += *p++; return s; }

static u8 t1(void) {
    u8 i, j, ok = 1;
    u16 s = 0, t;
    for (i = 0; i < 40; i++) w[i] = i * 1000u + 7;
    for (i = 0; i < 40; i++) s += w[i];
    if (s != (u16)(40u * 7 + 1000u * 780)) ok = 0;
    for (i = 0, j = 39; i < j; i++, j--) { t = w[i]; w[i] = w[j]; w[j] = t; }
    for (i = 0; i < 40; i++)
        if (w[i] != (39 - i) * 1000u + 7) ok = 0;
    w[5] += 3;
    if (w[5] != 34010u || w[6]-- != 33007u || w[6] != 33006u) ok = 0;
    return ok;
}

static u8 t2(void) {
    u8 i, ok = 1;
    u16 s = 0;
    for (i = 0; i < 16; i++) s += tab[(i * 3) & 7];
    if (s != 2 * (1 + 10 + 100 + 1000 + 10000 + 2 + 20 + 200)) ok = 0;
    i = 4;
    if (i[tab] != 10000 || 3[tab] != 1000) ok = 0;
    return ok;
}

static u8 t3(void) {
    u8 i, ok = 1;
    for (i = 0; i < 12; i++) lg[i] = 100000L * i - 5;
    for (i = 0; i < 12; i++)
        if (lg[i] != 100000L * i - 5) ok = 0;
    for (i = 0; i < 6; i++) { mob[i].x = i + 1; mob[i].hp = 1000u * i; mob[i].dy = -(signed char)i; }
    for (i = 0; i < 6; i++) { mob[i].hp -= 7; mob[i].x++; }
    for (i = 0; i < 6; i++)
        if (mob[i].x != i + 2 || mob[i].hp != (u16)(1000u * i - 7) || mob[i].dy != -(signed char)i) ok = 0;
    return ok;
}

static u8 t5(void) {
    u8 i, ok = 1;
    for (i = 0; i < 17; i++) sz[i] = i;
    if (sizeof sz != 34 || sizeof sz[0] != 2 || sizeof(sz) / sizeof(sz[0]) != 17) ok = 0;
    if (sz[16] != 16) ok = 0;
    return ok;
}

static u8 t6(void) {
    u8 i, ok = 1;
    u16 *p;
    for (i = 0; i < 10; i++) { addr_taken[i] = i; passed[i] = i * 2; }
    p = &addr_taken[3];
    if (*p != 3 || p[2] != 5) ok = 0;
    if (sum_of(passed, 10) != 90) ok = 0;
    mostly_const[0] = 1; mostly_const[1] = 2; mostly_const[2] = 3; mostly_const[3] = 4;
    for (i = 0; i < 4; i++) if (mostly_const[i] != i + 1) ok = 0;
    for (i = 0; i < 5; i++) shadowed[i] = 50 + i;
    {
        u8 shadowed = 2;
        if (shadowed != 2) ok = 0;
    }
    if (shadowed[4] != 54) ok = 0;
    return ok;
}

static u8 t7(void) {
    u8 i, ok = 1;
    struct Mob m;
    for (i = 0; i < 4; i++) { copied[i].x = i; copied[i].hp = 300u * i; copied[i].dy = 1; }
    m = copied[2];
    copied[3] = m;
    for (i = 0; i < 4; i++) if (copied[i].hp != 300u * (i == 3 ? 2 : i)) ok = 0;
    return ok;
}

int main(void) {
    res[0] = t1();
    res[1] = t2();
    res[2] = t3();
    n_calls();
    res[3] = n_calls() == 12;
    res[4] = t5();
    res[5] = t6();
    res[6] = t7();
    res[7] = 0xAA;
    return 0;
}
