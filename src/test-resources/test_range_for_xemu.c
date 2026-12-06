#pragma cc45 no_zp_save
/* test_range_for_xemu.c - range-based for over arrays (#809):
 * for (T v : a) takes each element by value, for (T *p : a) points at each
 * one; a's size must be known (an array, not a pointer)
 *
 * Also sizeof (x)[0], which is sizeof ((x)[0]) (the lowering's count)
 *
 * Expected at $C0C0: 01 x 17, AA
 */
#define R(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
typedef unsigned char u8;
typedef unsigned int u16;

u16 table[5] = {1, 2, 3, 40, 500};
signed char deltas[4] = {-1, 2, -3, 4};
char names[3][6] = {"AB", "CDE", "F"};
const char *words[3] = {"X", "YY", "ZZZ"};
struct P { u8 x, y; } pts[3] = {{1, 2}, {3, 4}, {5, 6}};
struct Box { u8 n; u16 vals[4]; } box = {4, {10, 20, 30, 40}};
u8 grid[2][3] = {{1, 2, 3}, {4, 5, 6}};

static u8 slen(const char *s) { u8 n = 0; while (*s++) n++; return n; }
static u16 sum_box(struct Box *b) { u16 s = 0; for (u16 v : b->vals) s += v; return s; }

static void check(u8 i, u8 ok) { R(i) = ok ? 1 : 0x80 | i; }

void main(void) {
    u16 s = 0;
    signed int ss = 0;
    u8 n = 0, k;
    u8 local[4] = {7, 8, 9, 10};

    for (u16 v : table) s += v;                 /* by value, a global */
    check(0, s == 546);
    for (signed char d : deltas) ss += d;       /* signed elements */
    check(1, ss == 2);
    s = 0;
    for (u8 v : local) s += v;                  /* a local array */
    check(2, s == 34);
    for (u8 *p : local) *p += 1;                /* a pointer to each element */
    check(3, local[0] == 8 && local[3] == 11);
    n = 0;
    for (char *nm : names) n += slen(nm);       /* rows of a 2-D array */
    check(4, n == 6);
    n = 0;
    for (const char *w : words) n += slen(w);   /* an array of pointers */
    check(5, n == 6);
    s = 0;
    for (struct P q : pts) s += q.x * q.y;      /* structs by value */
    check(6, s == 2 + 12 + 30);
    for (struct P *pp : pts) pp->x += 10;       /* pointers to structs */
    check(7, pts[0].x == 11 && pts[2].x == 15);
    check(8, sum_box(&box) == 100);             /* a member, through -> */
    s = 0;
    for (u16 v : box.vals) s += v;              /* a member, . */
    check(9, s == 100);
    s = 0;
    for (u8 v : grid[1]) s += v;                /* a row */
    check(10, s == 15);
    s = 0;
    for (u8 *row : grid) for (k = 0; k < 3; k++) s += row[k];   /* nested */
    check(11, s == 21);
    s = 0; n = 0;
    for (u16 v : table) {                       /* break / continue */
        if (v == 2) continue;
        if (v == 500) break;
        s += v; n++;
    }
    check(12, s == 44 && n == 3);
    s = 0;
    for (auto v : local) s += v;                /* auto */
    check(13, s == 38);
    s = 0;
    for (u8 a : local) for (u8 b : local) s += a == b;   /* nested range fors */
    check(14, s == 4);
    n = 0;
    for (u16 v : table) n++;                    /* the count */
    check(15, n == sizeof table / sizeof table[0]);
    check(16, sizeof (table)[0] == 2 && sizeof (pts)[1].y == 1 && sizeof (names)[0] == 6);
    R(17) = 0xAA;
}
