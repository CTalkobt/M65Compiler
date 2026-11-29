/* test_signed_compound_xemu.c — compound assignment on signed variables in memory (#837)
 *
 * x >>= n, x /= n, x %= n and x *= n on a signed global, file static,
 * static local, array element and struct member are signed operations (an
 * arithmetic shift, a signed division), as x = x >> n is. The values are
 * what matter: negative values of 1, 2 and 4 bytes; a local and *p >>= n
 * (already right) beside them; an unsigned global (still a logical shift).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct S { unsigned char t; signed int v; signed long l; };

signed int g;
static signed int sg;
signed long gl;
signed char gc;
signed int arr[3];
struct S gs;
unsigned int ug;

static __attribute__((noinline)) void shifts(void) { g >>= 1; sg >>= 2; gl >>= 3; gc >>= 1; }
static __attribute__((noinline)) void elems(void) { arr[1] >>= 1; gs.v >>= 2; gs.l >>= 4; }
static __attribute__((noinline)) signed int counter(void) {
    static signed int s = -64;
    s >>= 1;
    return s;
}
static __attribute__((noinline)) void divs(void) { g /= 4; sg %= 7; gl /= 10; gc *= -3; }
static __attribute__((noinline)) signed int local(signed int x, signed int *p) { x >>= 2; *p >>= 1; return x; }
static __attribute__((noinline)) void ushift(void) { ug >>= 1; }

int main(void) {
    unsigned char i;
    signed int pv = -30;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    g = -100; sg = -100; gl = -100000L; gc = -100;
    shifts();
    RESULT(0) = (g == -50 && sg == -25 && gl == -12500L && gc == -50) ? 1 : 0;

    arr[1] = -7; gs.v = -1000; gs.l = -64L;
    elems();
    RESULT(1) = (arr[1] == -4 && gs.v == -250 && gs.l == -4L && arr[0] == 0 && arr[2] == 0) ? 2 : 0;

    RESULT(2) = (counter() == -32 && counter() == -16) ? 3 : 0;

    g = -100; sg = -100; gl = -1234567L; gc = 20;
    divs();
    RESULT(3) = (g == -25 && sg == -2 && gl == -123456L && gc == -60) ? 4 : 0;

    RESULT(4) = (local(-100, &pv) == -25 && pv == -15) ? 5 : 0;

    ug = 0x8000u;
    ushift();
    RESULT(5) = ug == 0x4000u ? 6 : 0;

    /* positive values unchanged by the sign */
    g = 100; gl = 100000L; gc = 100;
    shifts();
    RESULT(6) = (g == 50 && gl == 12500L && gc == 50) ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
