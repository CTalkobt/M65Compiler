#pragma cc45 no_zp_save
/* test_ctor_xemu.c - struct constructors (#814): a method named after the
 * struct, run when an object is created with arguments
 *
 * Expected at $C0C0: 01 x 16, AA
 */
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;
typedef unsigned int u16;

static u8 order[8], norder;

struct Point {
    u8 x, y;
    Point(u8 x0, u8 y0) { this->x = x0; this->y = y0; }
    u16 sum(void) { return this->x + this->y; }
};
typedef struct Point Point_t;

struct Counter {
    u16 n = 100;            /* default member initializer, set before the constructor */
    u8 step;
    Counter(u8 s) { this->step = s; this->n += s; }
};

struct Base {
    u8 tag;
    Base(u8 t) { this->tag = t; order[norder++] = 1; }
    virtual u8 kind(void) { return 1; }
};
struct Derived : Base {
    u8 extra;
    u16 w;
    Derived(u8 t, u8 e) : Base(t), w(e * 10) { this->extra = e; order[norder++] = 2; }
    virtual u8 kind(void) { return 2; }   /* (cc45: an override is declared virtual too) */
};

struct Def {
    u8 a, b;
    Def(u8 a0, u8 b0 = 7) { this->a = a0; this->b = b0; }   /* a default argument */
};

struct Zero {
    u8 v;
    Zero() { this->v = 42; }
};

static struct Point mid(struct Point a, struct Point b) { return Point((a.x + b.x) / 2, (a.y + b.y) / 2); }
static u8 px(struct Point p) { return p.x; }

static void check(u8 i, u8 ok) { R(i) = ok ? 1 : 0x80 | i; }

void main(void) {
    struct Point p(3, 4);                     /* declared with arguments */
    check(0, p.x == 3 && p.y == 4);
    struct Point q = Point(10, 20);           /* T(args) as the initializer */
    check(1, q.x == 10 && q.y == 20);
    Point_t r(5, 6);                          /* through a typedef */
    check(2, r.sum() == 11);
    struct Point m = mid(p, q);               /* T(args) as a value returned */
    check(3, m.x == 6 && m.y == 12);
    check(4, px(Point(9, 1)) == 9);           /* T(args) as an argument */
    p = Point(1, 2);                          /* assigned */
    check(5, p.x == 1 && p.y == 2);
    struct Counter c(5);                      /* after the default member initializer */
    check(6, c.n == 105 && c.step == 5);
    norder = 0;
    struct Derived d(7, 3);                   /* the base's constructor first */
    check(7, d.tag == 7 && d.extra == 3 && d.w == 30);
    check(8, norder == 2 && order[0] == 1 && order[1] == 2);
    check(9, d.kind() == 2);                  /* the vtable set before the constructor */
    struct Base *bp = (struct Base *)&d;
    check(10, bp->kind() == 2);
    struct Def e(4);                          /* a default argument */
    check(11, e.a == 4 && e.b == 7);
    struct Def f(4, 9);
    check(12, f.b == 9);
    struct Zero z = Zero();                   /* no parameters: T() */
    check(13, z.v == 42);
    u8 i, s = 0;
    for (i = 0; i < 3; i++) {                 /* run each time the declaration is reached */
        struct Point t(i, i);
        s += t.x + t.y;
    }
    check(14, s == 6);
    check(15, Point(2, 3).sum() == 5);        /* a method of the temporary */
    R(16) = 0xAA;
}
