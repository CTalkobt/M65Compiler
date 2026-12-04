/* test_auto_xemu.c — auto type deduction (C23 auto x = e, GCC __auto_type; #811)
 *
 * auto with no type specifier and an initializer: the variable takes the
 * initializer's type after lvalue conversion (an array or a string decays to
 * a pointer to its element). typeof(expression) gives the same types.
 * Checks: a pointer from &a[i] and from an array, a call's result (long, a
 * library function's size_t), a member (signed char, a member array, through
 * ->), the usual arithmetic conversions (signedness and width), pointer
 * arithmetic and a pointer difference, float, a for loop's counter, file
 * scope, const auto on a pointer, __auto_type, typeof of an expression,
 * auto int keeping its C meaning.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B 0C AA
 */

#include <string.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct Node { int v; signed char c; long big; char name[6]; struct Node *next; };

unsigned char screen[16];
auto counter = 40000;                   /* file scope: an int (40000 fits 16 bits) */
auto lcount = 100000;                   /* a long */

static __attribute__((noinline)) long scale(int a) { return a * 1000L; }
static __attribute__((noinline)) signed char neg(signed char a) { return -a; }

int main(void) {
    for (int i = 0; i < 13; i++) RESULT(i) = 0;

    /* 1: a pointer from &a[i] and from an array (decayed) */
    auto p = &screen[2];
    auto q = screen;
    *p = 0x55;
    q[3] = 0x66;
    RESULT(0) = (sizeof(p) == 2 && sizeof(q) == 2 && screen[2] == 0x55 && screen[3] == 0x66 && p + 1 == q + 3) ? 1 : 0;

    /* 2: a call's result: long, size_t */
    auto big = scale(70);
    auto len = strlen("hello");
    RESULT(1) = (sizeof(big) == 4 && big == 70000L && sizeof(len) == 2 && len == 5) ? 2 : 0;

    /* 3: a signed result keeps its sign */
    auto m = neg(5);
    RESULT(2) = (sizeof(m) == 1 && m < 0 && m == -5) ? 3 : 0;

    /* 4: members: signed char, a member array (a pointer), through -> */
    struct Node n;
    n.v = 7; n.c = -9; n.big = 123456L; strcpy(n.name, "abc"); n.next = &n;
    auto c = n.c;
    auto nm = n.name;
    auto nx = n.next->next;
    auto bg = nx->big;
    RESULT(3) = (sizeof(c) == 1 && c == -9 && sizeof(nm) == 2 && nm[1] == 'b' && nx == &n && sizeof(bg) == 4 &&
                 bg == 123456L) ? 4 : 0;

    /* 5: arithmetic: a signed char promoted, widened by a long */
    signed char s8 = -3;
    auto w = s8 * 2;            /* signed int */
    auto lw = s8 * 100000L;     /* signed long */
    RESULT(4) = (sizeof(w) == 2 && w == -6 && w < 0 && sizeof(lw) == 4 && lw == -300000L) ? 5 : 0;

    /* 6: unsigned stays unsigned */
    unsigned int u = 65535u;
    auto uu = u + 1u;           /* unsigned int: wraps */
    auto ul = u + 1L;           /* long: does not */
    RESULT(5) = (uu == 0 && sizeof(uu) == 2 && ul == 65536L && sizeof(ul) == 4) ? 6 : 0;

    /* 7: pointer arithmetic, a pointer difference */
    auto e = p + 3;
    auto d = e - p;
    RESULT(6) = (e == &screen[5] && d == 3 && sizeof(d) == 2) ? 7 : 0;

    /* 8: float */
    auto f = 1.5;
    auto g = f * 4;
    RESULT(7) = (sizeof(f) == 5 && g == 6.0 && (int)g == 6) ? 8 : 0;

    /* 9: a for loop's counter; a ternary between int and long */
    int total = 0;
    for (auto i = 0; i < 5; i++) total += i;
    auto t = total > 5 ? total : 2L;
    RESULT(8) = (total == 10 && sizeof(t) == 4 && t == 10) ? 9 : 0;

    /* 10: file scope */
    RESULT(9) = (sizeof(counter) == 2 && counter == 40000u && sizeof(lcount) == 4 && lcount == 100000L) ? 10 : 0;

    /* 11: const auto on a pointer (the pointer is const), __auto_type */
    const auto cp = &n;
    cp->v = 11;
    __auto_type at = n.v + 1;
    RESULT(10) = (n.v == 11 && at == 12 && sizeof(at) == 2) ? 11 : 0;

    /* 12: typeof of expressions; auto int keeps its C meaning */
    typeof(scale(1)) tl = 70000L;
    typeof(n.name) tn = "xy";
    typeof(s8 * 2) tw = -1;
    auto int ai = 4;
    RESULT(11) = (sizeof(tl) == 4 && tl == 70000L && sizeof(tn) == 6 && tn[1] == 'y' && sizeof(typeof(screen)) == 16 && tw < 0 &&
                  sizeof(ai) == 2 && ai == 4) ? 12 : 0;

    RESULT(12) = 0xAA;
    return 0;
}
