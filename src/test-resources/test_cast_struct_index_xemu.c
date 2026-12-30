/* test_cast_struct_index_xemu.c — indexing a cast to a struct pointer
 * (Issue #1328: ((struct S *)buf)[i] stepped by 2, not sizeof(struct S))
 *
 * Results at $C0C0 (01 = pass):
 *   [0] ((struct S *)buf)[b].c / .y = v with b = 0..3 (8-byte struct), read
 *       back through buf as bytes and through a plain struct S * p[b]
 *   [1] a constant index, ((struct S *)buf)[3].c, and (buf + 8) cast
 *   [2] a 3-byte struct and a 5-byte union, stores and loads through the cast
 *   [3] a whole element copied out and in through the cast; (long *)buf[b]
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

struct S { int c, s, x, y; };                 /* 8 bytes */
struct T { unsigned char a; int b; };          /* 3 bytes */
union U { unsigned char raw[5]; long l; };     /* 5 bytes */

unsigned char buf[64];
volatile unsigned char g_b;

N static void put_c(unsigned char b, int v) { ((struct S *)buf)[b].c = v; }
N static void put_y(unsigned char b, int v) { ((struct S *)buf)[b].y = v; }
N static int get_y(unsigned char b) { return ((struct S *)buf)[b].y; }
N static void put3(void) { ((struct S *)buf)[3].c = 0x1234; }
N static void put_off(unsigned char b, int v) { ((struct S *)(buf + 8))[b].c = v; }
N static int get_ptr(unsigned char b) { struct S *p = (struct S *)buf; return p[b].c; }
N static void tput(unsigned char b, unsigned char a, int v) {
    ((struct T *)buf)[b].a = a; ((struct T *)buf)[b].b = v;
}
N static int tget(unsigned char b) { return ((struct T *)buf)[b].b; }
N static void uput(unsigned char b, unsigned char v) { ((union U *)buf)[b].raw[4] = v; }
N static unsigned char uget(unsigned char b) { return ((union U *)buf)[b].raw[4]; }
N static void lput(unsigned char b, long v) { ((long *)buf)[b] = v; }

static void clear(void) { unsigned char i; for (i = 0; i < sizeof buf; i++) buf[i] = 0; }
static int word(unsigned char at) { return buf[at] | (buf[at + 1] << 8); }

int main(void) {
    unsigned char ok, b;
    struct S e;

    ok = 1;
    clear();
    for (b = 0; b < 4; b++) { put_c(b, 100 + b); put_y(b, 200 + b); }
    for (b = 0; b < 4; b++) {
        if (word(b * 8) != 100 + b) ok = 0;
        if (word(b * 8 + 6) != 200 + b) ok = 0;
        if (get_y(b) != 200 + b) ok = 0;
        if (get_ptr(b) != 100 + b) ok = 0;
    }
    OUT[0] = ok;

    ok = 1;
    clear();
    put3();
    if (word(24) != 0x1234 || word(6) != 0) ok = 0;
    g_b = 2;
    put_off(g_b, 777);
    if (word(24) != 777) ok = 0;            /* buf + 8 + 2 * 8 */
    OUT[1] = ok;

    ok = 1;
    clear();
    for (b = 0; b < 5; b++) tput(b, 10 + b, 1000 + b);
    for (b = 0; b < 5; b++) {
        if (buf[b * 3] != 10 + b) ok = 0;
        if (word(b * 3 + 1) != 1000 + b) ok = 0;
        if (tget(b) != 1000 + b) ok = 0;
    }
    clear();
    for (b = 0; b < 4; b++) uput(b, 50 + b);
    for (b = 0; b < 4; b++) {
        if (buf[b * 5 + 4] != 50 + b) ok = 0;
        if (uget(b) != 50 + b) ok = 0;
    }
    OUT[2] = ok;

    ok = 1;
    clear();
    for (b = 0; b < 4; b++) put_c(b, 300 + b);
    g_b = 2;
    e = ((struct S *)buf)[g_b];
    if (e.c != 302) ok = 0;
    e.c = 999;
    ((struct S *)buf)[g_b + 1] = e;
    if (word(24) != 999 || word(16) != 302) ok = 0;
    clear();
    lput(3, 0x11223344L);
    if (buf[12] != 0x44 || buf[15] != 0x11) ok = 0;
    OUT[3] = ok;

    OUT[4] = 0xAA;
    return 0;
}
