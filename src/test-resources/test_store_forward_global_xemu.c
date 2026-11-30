/* test_store_forward_global_xemu.c — stored values kept across stores to other addresses (#841, #840)
 *
 * cc45 gives a load of g+offset the value a store in the same block wrote
 * there, across stores into other globals and other bytes of the same one
 * (after the addresses are folded, #841); a direct ZP call does not store
 * an argument for a parameter the callee never reads; a struct whose
 * member is a pointer to volatile is not volatile itself (#840). The values
 * are what matter: forwarded across other globals / elements; not across
 * an overlapping byte, a store through a pointer to the same global, a
 * call, for a volatile global; a static function with an unread parameter
 * before a read one (the other slots where they were), and one whose every
 * parameter is constant; p->count of a struct with a volatile char *.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

signed int G[8];
signed int H;
volatile signed int VG;
signed int A1[50];
signed int A2[50][50];
unsigned char hits;

struct Dev { volatile unsigned char *reg; signed int count; };
struct Dev dev;
unsigned char cell;

static __attribute__((noinline)) signed int across(void) {
    G[0] = 5;
    H = 3;
    G[1] = 4;
    G[7] = 9;
    return G[0] * 100 + H * 10 + G[1];         /* 534 */
}

/* the high byte of G[2] changed between */
static __attribute__((noinline)) signed int overlap(void) {
    G[2] = 0x1234;
    ((unsigned char *)G)[5] = 0x56;
    return G[2];                               /* 0x5634 */
}

/* p may point into G */
static __attribute__((noinline)) signed int viaPtr(signed int *p) {
    G[3] = 5;
    *p = 1;
    return G[3];
}

static __attribute__((noinline)) void bump(void) { G[4] += 10; hits++; }

static __attribute__((noinline)) signed int acrossCall(void) {
    G[4] = 2;
    bump();
    return G[4];                               /* 12 */
}

static __attribute__((noinline)) signed int vol(void) {
    VG = 7;
    return VG;
}

/* the first parameter never read: its slot not stored, the second where it was */
static __attribute__((noinline)) signed int second(signed int unused, signed int x, unsigned char y) {
    return x * 2 + y;
}

/* the issue's p8: every parameter constant */
static void p8(signed int *a, signed int (*b)[50], signed int v, signed int w) {
    signed int l = v + 5;
    a[l] = w;
    a[l + 1] = a[l];
    a[l + 30] = l;
    b[l][l] = l;
    b[l + 20][l] = a[l];
}

static __attribute__((noinline)) signed int devCount(struct Dev *d, signed int v) {
    d->count = v;
    *d->reg = 0x5A;
    return d->count;
}

int main(void) {
    unsigned char i;
    signed int k;
    for (i = 0; i < 10; i++) RESULT(i) = 0;

    RESULT(0) = (across() == 534 && G[0] == 5 && H == 3 && G[1] == 4 && G[7] == 9) ? 1 : 0;

    RESULT(1) = (overlap() == 0x5634 && G[2] == 0x5634) ? 2 : 0;

    RESULT(2) = (viaPtr(&G[3]) == 1 && viaPtr(&G[5]) == 5 && G[5] == 1) ? 3 : 0;

    RESULT(3) = (acrossCall() == 12 && hits == 1) ? 4 : 0;

    RESULT(4) = (vol() == 7 && VG == 7) ? 5 : 0;

    k = 0;
    for (i = 0; i < 3; i++) k += second(1000 + i, 20 + i, (unsigned char)(i + 1));
    RESULT(5) = k == (40 + 1) + (42 + 2) + (44 + 3) ? 6 : 0;

    p8(A1, A2, 3, 7);
    RESULT(6) = (A1[8] == 7 && A1[9] == 7 && A1[38] == 8 && A2[8][8] == 8 && A2[28][8] == 7) ? 7 : 0;

    dev.reg = &cell;
    RESULT(7) = (devCount(&dev, 300) == 300 && dev.count == 300 && cell == 0x5A) ? 8 : 0;

    /* the struct's pointer used to reach its own count */
    dev.reg = (volatile unsigned char *)&dev.count;
    RESULT(8) = (devCount(&dev, 0x1111) == 0x115A && dev.count == 0x115A) ? 9 : 0;

    RESULT(9) = 0xAA;
    return 0;
}
