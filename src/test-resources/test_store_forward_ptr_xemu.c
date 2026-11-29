/* test_store_forward_ptr_xemu.c — a load through a pointer of what was just stored there (#825)
 *
 * cc45's CSE gives a load the value a store in the same block wrote to the
 * same address, when nothing between may write memory and the pointer's
 * target is not volatile. The values are what matter: forwarded through a
 * pointer parameter, a local pointer and p->field; not across a store
 * through another pointer to the same array (a and b alias), a call, or for
 * a narrower load (a char read of an int stored); a constant stored; a
 * pointer variable changed between the store and the load.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct S { int a, b; unsigned char c; };

int arr[8];
struct S gs;
int hits;

static __attribute__((noinline)) int viaParam(int *a, unsigned char i, int w) {
    a[i] = w;
    a[i + 1] = a[i];          /* a[i]: w */
    return a[i] + a[i + 1];
}

static __attribute__((noinline)) int viaLocal(int *a, int w) {
    int *q = a + 2;
    *q = w;
    return *q;
}

static __attribute__((noinline)) int viaField(struct S *s, int v) {
    s->b = v;
    s->c = 7;
    return s->b + s->c;       /* the store of c is another address: b stays v */
}

/* a and b the same array: the store through b changes a[1] */
static __attribute__((noinline)) int alias(int *a, int *b) {
    a[1] = 10;
    b[1] = 20;
    return a[1];
}

static __attribute__((noinline)) void bump(void) { arr[3] += 5; hits++; }

/* the call changes arr[3] */
static __attribute__((noinline)) int acrossCall(int *a) {
    a[3] = 1;
    bump();
    return a[3];
}

/* an int stored, its low byte read */
static __attribute__((noinline)) unsigned char narrower(int *a) {
    a[4] = 0x1234;
    return *(unsigned char *)&a[4];
}

static __attribute__((noinline)) int constant(int *a) {
    a[5] = 300;
    return a[5] + 1;
}

/* the pointer changes between the store and the load */
static __attribute__((noinline)) int moved(int *a) {
    int *p = a;
    *p = 11;
    p = a + 1;
    *p = 22;
    p = a;
    return *p;
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 9; i++) RESULT(i) = 0;

    /* (two calls with other values: the parameters stay parameters) */
    RESULT(0) = (viaParam(arr, 6, 5) == 10 && arr[6] == 5 && arr[7] == 5 &&
                 viaParam(arr, 0, 21) == 42 && arr[0] == 21 && arr[1] == 21) ? 1 : 0;

    RESULT(1) = (viaLocal(arr + 1, 7) == 7 && arr[3] == 7 && viaLocal(arr, 99) == 99 && arr[2] == 99) ? 2 : 0;

    RESULT(2) = (viaField(&gs, 300) == 307 && gs.b == 300 && gs.c == 7) ? 3 : 0;

    RESULT(3) = (alias(arr, arr) == 20 && alias(arr, arr + 4) == 10) ? 4 : 0;

    RESULT(4) = (acrossCall(arr) == 6 && hits == 1) ? 5 : 0;

    RESULT(5) = narrower(arr) == 0x34 ? 6 : 0;

    RESULT(6) = (constant(arr) == 301 && arr[5] == 300) ? 7 : 0;

    RESULT(7) = (moved(arr) == 11 && arr[1] == 22) ? 8 : 0;

    RESULT(8) = 0xAA;
    return 0;
}
