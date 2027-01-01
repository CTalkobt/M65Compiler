/* test_member_chain_xemu.c — nested member offsets from a parameter (#1371)
 *
 * p->v.b is p + 4 + 2: with p a parameter nothing writes, the two adds are
 * one (p + 6) and every member of p->v is reached from p itself. A
 * parameter the function changes (p = p->next) keeps its adds; so does one
 * whose address is taken.
 * Each check writes 1 at $C0C0 + i (0 if wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 01 01 01 01 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct in { int a; int b; unsigned char c; };
struct rec { struct rec *next; int k; struct in v; };

static struct rec r0, r1;

__attribute__((noinline)) static void set(struct rec *p) {
    p->v.b = 5;
    p->k = 7;
    p->v.a = p->k + 1;
    p->v.c = 9;
}

/* p changes between the member accesses */
__attribute__((noinline)) static int walk(struct rec *p) {
    int s = p->v.b;
    p = p->next;
    return s * 100 + p->v.b;
}

/* p's address taken: another pointer may change it */
__attribute__((noinline)) static void bump(struct rec **pp) { *pp = (*pp)->next; }
__attribute__((noinline)) static int taken(struct rec *p) {
    int s = p->v.a;
    bump(&p);
    return s * 100 + p->v.a;
}

/* a chain through two levels of a parameter, read and written */
__attribute__((noinline)) static int twice(struct rec *p) {
    p->v.b += p->v.a;
    return p->v.b + p->v.c;
}

int main(void) {
    r0.next = &r1;
    r1.next = &r0;
    set(&r0);
    RESULT(0) = r0.v.b == 5 && r0.k == 7 && r0.v.a == 8 && r0.v.c == 9;
    r1.v.b = 3;
    r1.v.a = 4;
    RESULT(1) = walk(&r0) == 503;
    RESULT(2) = taken(&r0) == 804;
    RESULT(3) = twice(&r0) == 13 + 9 && r0.v.b == 13;
    RESULT(4) = walk(&r1) == 313;
    RESULT(5) = 0xAA;
    return 0;
}
