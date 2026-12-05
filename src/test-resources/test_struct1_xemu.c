/* test_struct1_xemu.c — 1-byte structs and unions are moved as one byte
 * (#991: a 16-bit access wrote the byte after one). Each object sits
 * before a guard byte that must stay unchanged.
 *
 * Results at $C0C0 (01 = pass):
 *   +0 *p = s, s = *p (guards intact)
 *   +1 array elements, a struct member of one
 *   +2 by value, returned, through a pointer parameter
 *   +3 initializers, compound literals, a union, bit-fields in a char
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct S1 { char a; };
union U1 { char c; unsigned char u; };
struct Bits { unsigned char lo : 3; unsigned char hi : 5; };
struct Pair { struct S1 s; char guard; };

struct { struct S1 s; char guard; } g1 = {{7}, 0x5A};
struct { struct S1 s; char guard; } g2 = {{0}, 0xA5};
struct S1 arr[4] = {{1}, {2}, {3}, {4}};
struct Pair pr = {{9}, 0x3C};

static struct S1 twice(struct S1 s) { s.a *= 2; return s; }
static void put(struct S1 *d, struct S1 v) { *d = v; }
static struct S1 make(char c) { struct S1 r; r.a = c; return r; }

int main(void) {
    struct S1 *p = &g1.s;
    struct S1 l;
    union U1 u1, *pu;
    struct { union U1 u; char guard; } gu = {{0x11}, 0x77};
    struct { struct Bits b; char guard; } gb = {{1, 2}, 0x66};
    struct Bits bl;

    g2.s = *p;
    l = g2.s;
    l.a = 8;
    *p = l;
    OUT[0] = g1.s.a == 8 && g1.guard == 0x5A && g2.s.a == 7 && g2.guard == (char)0xA5;

    arr[1] = arr[3];
    arr[2] = arr[0];
    pr.s = arr[1];
    OUT[1] = arr[0].a == 1 && arr[1].a == 4 && arr[2].a == 1 && arr[3].a == 4 && pr.s.a == 4 && pr.guard == 0x3C;

    l = twice(arr[1]);
    put(&g2.s, make(21));
    put(&arr[0], twice(l));
    OUT[2] = l.a == 8 && g2.s.a == 21 && g2.guard == (char)0xA5 && arr[0].a == 16 && arr[1].a == 4;

    u1.u = 0x42;
    pu = &gu.u;
    *pu = u1;
    l = (struct S1){33};
    bl = gb.b;
    bl.hi = 31;
    gb.b = bl;
    OUT[3] = gu.u.c == 0x42 && gu.guard == 0x77 && l.a == 33 && gb.b.lo == 1 && gb.b.hi == 31 && gb.guard == 0x66;

    OUT[4] = 0xAA;
    return 0;
}
