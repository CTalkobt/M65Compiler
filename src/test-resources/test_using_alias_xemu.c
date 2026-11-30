/* test_using_alias_xemu.c — using Name = type; (#798)
 *
 * Each alias is checked against the typedef it is the same as: its size, a
 * value through it, a call through it, its signedness. Scalar, signed and
 * unsigned, pointer, function pointer, function type, arrays, struct (defined
 * in the alias and named), far pointer, typeof, an alias of an alias, one in
 * a block, and an identifier named using. Check 7's r is a pointer where
 * check 5's block had an array named r (the array's shape was kept, #798).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

using byte  = unsigned char;
using sbyte = signed char;
using word  = unsigned int;
using bptr  = byte *;
using fp    = signed int (*)(signed int);
using fnt   = signed int(signed int);
using row   = unsigned int[2];
using mat   = byte[2][3];
using pt    = struct P { signed int x, y; };
using ptp   = struct P *;
using fstr  = char __far *;
long G;
using gty   = typeof(G);
using byte2 = byte;

typedef signed int (*fp_td)(signed int);
typedef unsigned int row_td[2];

static signed int dbl(signed int v) { return v * 2; }

byte buf[4];

static __attribute__((noinline)) word sum(row r) { return r[0] + r[1]; }

int main(void) {
    unsigned char i;
    for (i = 0; i < 12; i++) RESULT(i) = 0;

    {
        byte b = 255;
        word w = b + 1;
        RESULT(0) = (sizeof(byte) == 1 && w == 256 && sizeof(word) == 2) ? 1 : 0;
    }
    {
        sbyte s = -1;
        signed int k = s;
        RESULT(1) = (s < 0 && k == -1) ? 2 : 0;
    }
    {
        bptr p = buf;
        p[2] = 0x42;
        RESULT(2) = (sizeof(bptr) == 2 && buf[2] == 0x42) ? 3 : 0;
    }
    {
        fp f = dbl;
        fp_td g = f;
        fnt *h = dbl;
        RESULT(3) = (f(21) == 42 && g(-4) == -8 && h(5) == 10 && sizeof(fp) == sizeof(fp_td)) ? 4 : 0;
    }
    {
        row r = {3, 4};
        row_td t = {5, 6};
        RESULT(4) = (sizeof(row) == 4 && sizeof(row) == sizeof(row_td) && sum(r) == 7 && sum(t) == 11) ? 5 : 0;
    }
    {
        mat m;
        m[1][2] = 9;
        RESULT(5) = (sizeof(mat) == 6 && sizeof(m[1]) == 3 && m[1][2] == 9) ? 6 : 0;
    }
    {
        pt a = {-3, 7};
        ptp q = &a;
        struct P *r = q;
        RESULT(6) = (sizeof(pt) == 4 && q->x == -3 && r->y == 7) ? 7 : 0;
    }
    {
        fstr f = (fstr)(unsigned long)(unsigned int)buf;
        f[1] = 0x33;
        RESULT(7) = (sizeof(fstr) == 4 && buf[1] == 0x33) ? 8 : 0;
    }
    {
        gty v = 70000L;
        byte2 c = 300;      /* a byte: 44 */
        RESULT(8) = (sizeof(gty) == 4 && v == 70000L && sizeof(byte2) == 1 && c == 44) ? 9 : 0;
    }
    {
        using local = long;
        local l = 100000;
        RESULT(9) = (sizeof(local) == 4 && l / 10 == 10000) ? 10 : 0;
    }
    {
        int using = 5;      /* not a keyword */
        using = using + 1;
        RESULT(10) = using == 6 ? 11 : 0;
    }

    RESULT(11) = 0xAA;
    return 0;
}
