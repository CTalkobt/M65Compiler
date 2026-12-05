/* test_shadow_array_xemu.c — a parameter or local with the name of an
 * earlier file-scope array is indexed with its own type (#992: it took the
 * global's element type and dimensions: p[1] = x wrote 16 bits at p + 2).
 *
 * Results at $C0C0 (01 = pass):
 *   +0 unsigned char *p over a global signed int p[4] (the issue's case)
 *   +1 over a global struct array; a local pointer of the name
 *   +2 over a 2-D global array; a pointer-to-pointer parameter
 *   +3 a local char of the name of a global long pointer
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

typedef signed int ent_t;
static ent_t p[4];
static struct { signed int fd; unsigned char a, b; } q[4];
static long m[3][5];
static long *lp;
static unsigned char buf[8];
static char *strs[2] = {"ab", "cd"};

static void p16(unsigned char *p, unsigned int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void q2(unsigned char *q) { q[1] = 0x77; q[2] = q[1] + 1; }
static unsigned char m2(unsigned char *m) { m[3] = 9; return m[3] + m[0]; }
static char second(char **m) { return m[1][1]; }

static unsigned char guards(void) {
    unsigned char i, ok = 1;
    for (i = 0; i < 8; i++) if (buf[i] != 0xEE && (i < 2 || i > 4)) ok = 0;
    return ok;
}

int main(void) {
    unsigned char i, r;

    for (i = 0; i < 8; i++) buf[i] = 0xEE;
    p16(buf + 2, 0x1234);
    p[0] = 1;
    OUT[0] = guards() && buf[2] == 0x12 && buf[3] == 0x34 && p[0] == 1;

    for (i = 0; i < 8; i++) buf[i] = 0xEE;
    q2(buf + 1);
    {
        unsigned char *q = buf + 4;
        q[0] = 5;
    }
    q[1].a = 3;
    OUT[1] = buf[2] == 0x77 && buf[3] == 0x78 && buf[4] == 5 && buf[1] == 0xEE && buf[5] == 0xEE && q[1].a == 3;

    for (i = 0; i < 8; i++) buf[i] = 0xEE;
    buf[0] = 1;
    r = m2(buf);
    m[2][4] = 7;
    OUT[2] = r == 10 && buf[3] == 9 && buf[4] == 0xEE && m[2][4] == 7 && second(strs) == 'd';

    {
        char lp = 3;
        lp += 2;
        OUT[3] = lp == 5;
    }

    OUT[4] = 0xAA;
    return 0;
}
