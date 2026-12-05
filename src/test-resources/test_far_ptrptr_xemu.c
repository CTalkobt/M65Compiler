/* test_far_ptrptr_xemu.c — far and near pointers to pointers (#990):
 * typedef char *cp; cp __far *pp, and char * __far *pp, are far pointers
 * to 2-byte pointers ("__farp char *"); before, the pointee was read as a
 * char and the typedef's level lost. Data in bank 4 ($40600-$406FF).
 *
 * Results at $C0C0 (01 = pass):
 *   +0 cp __far *pp: p[i] =, read, the pointer's target, sizeof
 *   +1 char * __far *q: the same; ++, +=, -- of an element
 *   +2 parameters, &pp[i], a second declarator, struct pointers
 *   +3 char * __near *n over __zp pointers
 *   +4 cp *x (no far pointer): a char **, not a char * (the typedef's
 *      level was dropped when the declarator had a '*')
 *   +5 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

typedef char *cp;
struct P { int v; char tag; };

char text[8] = "abcdefg";
struct P ps[2] = {{100, 'x'}, {200, 'y'}};
__zp char *zps[2];

static void shift(char * __far *a) { a[2] = a[0] + 1; }
static char at(cp __far *a, int i) { return *a[i]; }
static char *arr[3];
cp *gx = arr;
static char nth(cp *a, int i) { return a[i][1]; }

int main(void) {
    cp __far *pp = (cp __far *)0x40600;
    char * __far *q = (char * __far *)0x40610, * __far *q2 = (char * __far *)0x40620;
    struct P * __far *sp = (struct P * __far *)0x40630;
    cp __far *r;
    char * __near *n = (char * __near *)zps;
    char c;

    pp[0] = text;
    pp[1] = text + 3;
    *(char __far *)0x40604L = 0x55;   /* the byte after pp[1] */
    OUT[0] = *pp[1] == 'd' && pp[0][2] == 'c' && *(char __far *)0x40604L == 0x55 && sizeof(*pp) == 2 &&
             sizeof(pp) == 4 && sizeof(pp[3]) == 2;

    q[0] = text;
    q[1] = q[0];
    q[1] += 2;
    q[1]++;
    c = *q[1];
    q[1]--;
    OUT[1] = c == 'd' && *q[1] == 'c' && q[0] == text;

    shift(q);
    r = &pp[1];
    q2[0] = text + 6;
    sp[0] = &ps[1];
    sp[1] = ps;
    sp[0]->v += 5;
    OUT[2] = *q[2] == 'b' && at(pp, 1) == 'd' && **r == 'd' && *q2[0] == 'g' && ps[1].v == 205 &&
             sp[1]->tag == 'x' && sp[0]->tag == 'y';

    n[0] = text + 1;
    n[1] = n[0] + 4;
    OUT[3] = *zps[0] == 'b' && *n[1] == 'f' && zps[1] == text + 5;

    {
        cp *x = arr;
        arr[1] = text + 2;
        x[2] = text + 4;
        OUT[4] = sizeof(*x) == 2 && sizeof(*gx) == 2 && *x[1] == 'c' && gx[2] == text + 4 && nth(gx, 1) == 'd' &&
                 x + 1 == &arr[1];
    }

    OUT[5] = 0xAA;
    return 0;
}
