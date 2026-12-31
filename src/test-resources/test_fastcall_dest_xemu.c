/* test_fastcall_dest_xemu.c — a ZP function's address reaches a
 * __fastcall__ pointer as its own address wherever the pointer gets it, and a
 * plain pointer gets the s2z bridge, also inside a call that is itself an
 * argument of a ZP routine (Issue #1341; #1335 covered variables and direct
 * arguments). In a -fno-zpcall file a __fastcall__ pointer holding the
 * bridge, or a plain one holding the function itself, loses the argument.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] a struct member assigned (s.put = rec)
 *   [1] an array element assigned (tbl[1] = rec)
 *   [2] assigned through a pointer to the pointer (*pp = rec)
 *   [3] a struct initializer list ({ .put = rec }, static and local)
 *   [4] an array initializer list of a __fastcall__ typedef (static and local)
 *   [5] a cast to a __fastcall__ pointer type (in code and in a static
 *       initializer of a plain-typed object)
 *   [6] a plain pointer parameter of a call that is itself an argument of a
 *       __fastcall__ function: the bridge (the call is stack-convention)
 *   [7] assigned through a pointer parameter (void set(zp_fn *pp) { *pp = rec; })
 *   [8] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

typedef __fastcall__ void (*zp_fn)(int);

static volatile int got;

/* the ZP-convention target: records its argument */
N __fastcall__ void rec(int v) { got = v; }

struct ops { int tag; __fastcall__ void (*put)(int); };

static struct ops s_static = { 1, rec };
static struct ops s_desig = { .put = rec };
static zp_fn tbl_static[2] = { 0, rec };
static void *plain_cast = (void *)(__fastcall__ void (*)(int))rec;

N static int via(zp_fn f, int v) { got = 0; f(v); return got == v; }

/* a plain (stack-convention) pointer parameter: called with stack arguments */
N static int plain_call(void (*f)(int), int v) { got = 0; f(v); return got == v; }
N __fastcall__ int zp_and(int a, int b) { return a && b; }

/* hands a callback back through a pointer parameter */
N static void set(zp_fn *pp) { *pp = rec; }

int main(void) {
    struct ops s;
    zp_fn tbl[2];
    zp_fn one;
    zp_fn *pp = &one;
    struct ops s_local = { 2, rec };
    zp_fn tbl_local[2] = { rec, 0 };
    zp_fn c;
    volatile unsigned char r;

    s.put = rec;
    OUT[0] = via(s.put, 0x1201);

    tbl[1] = rec;
    OUT[1] = via(tbl[1], 0x2302);

    *pp = rec;
    OUT[2] = via(one, 0x3403);

    r = via(s_static.put, 0x4504) && via(s_desig.put, 0x4505) && via(s_local.put, 0x4506);
    OUT[3] = r;

    r = via(tbl_static[1], 0x5607) && via(tbl_local[0], 0x5608);
    OUT[4] = r;

    c = (__fastcall__ void (*)(int))rec;
    r = via(c, 0x6709) && via((zp_fn)plain_cast, 0x670A);
    OUT[5] = r;

    /* plain_call's argument is a plain pointer even though plain_call(...)
       is an argument of the __fastcall__ zp_and */
    OUT[6] = zp_and(plain_call(rec, 0x780B), 1);

    one = 0;
    set(&one);
    OUT[7] = via(one, 0x890C);

    OUT[8] = 0xAA;
    return 0;
}
