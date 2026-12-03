/* test_tag_types_xemu.c — a struct, union or enum tag as a type name (#807)
 *
 * P p; for struct P p;, as in C++, while no ordinary identifier (variable,
 * function, parameter, enumerator) of the name is visible: C's struct stat
 * stat; still declares an object. Checks: a struct (a member pointing to its
 * own type), a union, an enum, a base named bare (struct Dog : Base), methods,
 * casts, sizeof and typeof, an array and a pointer of one, a tag and a
 * file-scope object of one name, a local variable and a parameter hiding a
 * tag for their scope only, a typedef of the same name, a function's
 * parameter and result.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct P { signed int x, y; P *next; };
union U { unsigned int w; unsigned char b[2]; };
enum E { E_A, E_B = 5, E_C };
struct Base { int b; };
struct Dog : Base { int d; };
struct V {
    int x;
    void set(int v) { this->x = v; }
    int twice() { return this->x * 2; }
};
struct S2 { int s; };
struct S2 S2;                  /* the object S2; struct S2 its type */
struct Q { int q; };
typedef struct T { char t; } T;

P chain[3];
U gu;

static __attribute__((noinline)) P make(signed int x, signed int y) {
    P r;
    r.x = x; r.y = y; r.next = 0;
    return r;
}

static __attribute__((noinline)) int sum(P *p) {
    int n = 0;
    for (; p; p = p->next) n += p->x;
    return n;
}

static __attribute__((noinline)) int hide(int Q) { return Q + 1; }   /* the parameter hides struct Q */

int main(void) {
    for (int i = 0; i < 11; i++) RESULT(i) = 0;

    /* 1: a struct, its member a pointer to its own type */
    P a = make(3, -4);
    P b = make(5, 6);
    a.next = &b;
    RESULT(0) = (sum(&a) == 8 && a.y == -4 && sizeof(P) == 6) ? 1 : 0;

    /* 2: a union */
    U u;
    u.w = 0x1234;
    gu = u;
    RESULT(1) = (gu.b[0] == 0x34 && gu.b[1] == 0x12 && sizeof(U) == 2) ? 2 : 0;

    /* 3: an enum */
    E e = E_C;
    RESULT(2) = (e == 6 && (int)E_B == 5) ? 3 : 0;

    /* 4: a base named bare, and the derived type by its tag */
    Dog d;
    d.b = 7; d.d = 8;
    Base *bp = (Base *)&d;
    RESULT(3) = (bp->b == 7 && d.d == 8 && sizeof(Dog) == 4) ? 4 : 0;

    /* 5: methods on a variable of the tag type */
    V v;
    v.set(21);
    RESULT(4) = (v.twice() == 42) ? 5 : 0;

    /* 6: casts, sizeof and typeof of the tag */
    void *q = &b;
    typeof(P) c = *(P *)q;
    RESULT(5) = (c.x == 5 && sizeof(P *) == 2 && sizeof(c) == sizeof(P)) ? 6 : 0;

    /* 7: an array and a pointer of the type */
    for (int i = 0; i < 3; i++) { chain[i] = make(i + 1, 0); chain[i].next = i < 2 ? &chain[i + 1] : 0; }
    P *pp = chain;
    RESULT(6) = (sum(pp) == 6) ? 7 : 0;

    /* 8: a tag and a file-scope object of one name: S2 is the object */
    S2.s = 9;
    struct S2 s2copy = S2;
    RESULT(7) = (s2copy.s == 9 && sizeof(S2) == 2) ? 8 : 0;

    /* 9: a local variable and a parameter hide a tag for their scope only */
    int ok9 = 0;
    {
        int Q = 4;          /* Q the variable here */
        ok9 = Q * 2 == 8;
    }
    Q qv;                   /* struct Q again */
    qv.q = hide(10);
    RESULT(8) = (ok9 && qv.q == 11) ? 9 : 0;

    /* 10: a typedef of the tag's name (typedef struct T T) */
    T t;
    t.t = 10;
    RESULT(9) = (t.t == 10 && sizeof(T) == 1) ? 10 : 0;

    RESULT(10) = 0xAA;
    return 0;
}
