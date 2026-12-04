/* test_member_defaults_xemu.c — default member initializers (#810)
 *
 * struct Ball { int x = 160, y = 100; char colour = 1; }: an object created
 * without an initializer for a member gets its default value; an explicit
 * initializer for a member overrides it. Checks: globals (none, designated,
 * positional), locals (none, constant, run-time values), statics, arrays of
 * structs and nested members, a derived struct, several types (long, float,
 * a string pointer, a char array, a negative, a bit-field, an enumerator, an
 * expression), a copy, a compound literal.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */

#include <string.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

enum Mode { OFF, SLOW, FAST };

struct Ball { int x = 160, y = 100; char colour = 1; };

struct Kinds {
    long big = 70000L;
    float f = 1.5;
    const char *name = "ball";
    char tag[6] = "ab";
    signed int neg = -3;
    unsigned flag : 1 = 1;
    unsigned level : 3 = 5;
    enum Mode mode = FAST;
    int area = 2 * 80;
    int plain;               /* no default: zero in a global */
};

struct Pair { struct Ball a, b; int k = 7; };
struct Big : Ball { int z = 9; };

struct Ball g1;
struct Ball g2 = { .x = 0 };
struct Ball g3 = { 5 };
struct Ball garr[3] = { { 1 }, [2] = { .colour = 4 } };
struct Kinds gk;
struct Pair gp = { .b = { 11, 12 } };

static int ball_ok(struct Ball *b, int x, int y, char c) { return b->x == x && b->y == y && b->colour == c; }

static int kinds_ok(struct Kinds *k) {
    return k->big == 70000L && k->f == 1.5 && strcmp(k->name, "ball") == 0 && strcmp(k->tag, "ab") == 0 &&
           k->neg == -3 && k->flag == 1 && k->level == 5 && k->mode == FAST && k->area == 160;
}

static __attribute__((noinline)) int value(int v) { return v; }

static int counter(void) {
    static struct Ball s;     /* a static local: its defaults in its data */
    return ++s.x;
}

int main(void) {
    for (int i = 0; i < 10; i++) RESULT(i) = 0;

    /* 1: globals without, with a designated and with a positional initializer */
    RESULT(0) = (ball_ok(&g1, 160, 100, 1) && ball_ok(&g2, 0, 100, 1) && ball_ok(&g3, 5, 100, 1)) ? 1 : 0;

    /* 2: an array of structs; nested members */
    RESULT(1) = (ball_ok(&garr[0], 1, 100, 1) && ball_ok(&garr[1], 160, 100, 1) && ball_ok(&garr[2], 160, 100, 4) &&
                 ball_ok(&gp.a, 160, 100, 1) && ball_ok(&gp.b, 11, 12, 1) && gp.k == 7) ? 2 : 0;

    /* 3: several types in a global (a member without a default is zero) */
    RESULT(2) = (kinds_ok(&gk) && gk.plain == 0) ? 3 : 0;

    /* 4: locals without an initializer and with constant ones */
    struct Ball l1;
    struct Ball l2 = { .y = 1 };
    struct Kinds lk;
    RESULT(3) = (ball_ok(&l1, 160, 100, 1) && ball_ok(&l2, 160, 1, 1) && kinds_ok(&lk)) ? 4 : 0;

    /* 5: a local initialized with run-time values */
    struct Ball l3 = { value(3), .colour = (char)value(9) };
    struct Kinds lk2 = { .neg = value(4) };
    RESULT(4) = (ball_ok(&l3, 3, 100, 9) && lk2.neg == 4 && lk2.level == 5 && lk2.area == 160) ? 5 : 0;

    /* 6: local arrays and nested members */
    struct Pair lp[2];
    struct Pair lq = { { 1, 2, 3 } };
    RESULT(5) = (ball_ok(&lp[1].b, 160, 100, 1) && lp[1].k == 7 && ball_ok(&lq.a, 1, 2, 3) &&
                 ball_ok(&lq.b, 160, 100, 1) && lq.k == 7) ? 6 : 0;

    /* 7: a derived struct inherits its base's defaults */
    struct Big d;
    struct Big e = { .x = 2 };
    RESULT(6) = (d.x == 160 && d.y == 100 && d.colour == 1 && d.z == 9 && e.x == 2 && e.y == 100 && e.z == 9) ? 7 : 0;

    /* 8: a copy keeps the values copied; a static local */
    l1.x = 1;
    l1.y = 2;
    struct Ball l4 = l1;
    int c1 = counter(), c2 = counter();
    RESULT(7) = (ball_ok(&l4, 1, 2, 1) && c1 == 161 && c2 == 162) ? 8 : 0;

    /* 9: a compound literal */
    struct Ball cl = (struct Ball){ .y = 5 };
    RESULT(8) = ball_ok(&cl, 160, 5, 1) ? 9 : 0;

    RESULT(9) = 0xAA;
    return 0;
}
