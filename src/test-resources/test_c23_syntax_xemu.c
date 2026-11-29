/* test_c23_syntax_xemu.c — C23 literals and keywords (#799-#802): binary
 * constants, digit separators, static_assert with and without a message,
 * bool / true / false / nullptr without <stdbool.h>
 *
 * Results at $C0C0 (01 = pass):
 *   [0] binary constants (#801): 0b101, 0B1111'0000, suffixes (u, L, UL,
 *       ULL), the type of a hex one (0b1111111111111111 is 65535), a case
 *       label, an array size, #if
 *   [1] digit separators (#802): 1'000, 0xD0'20, 0b1010'0101, octal 0'17,
 *       1'000'000L, floats 1'000.5 / 1.2'5e1'0 (whole), 0x1'0p0; in #if and
 *       through a macro (its argument and a stringized one)
 *   [2] static_assert (#800): file scope, a block, a struct body, with and
 *       without a message, _Static_assert's one-argument form
 *   [3] bool / true / false (#799): sizeof (1), _Bool's conversion (b = 5 is
 *       1), true + true == 2, !true, a function taking and returning bool,
 *       #if true
 *   [4] nullptr (#799): any pointer type (char *, struct *, a function
 *       pointer, a typedef'd pointer), == / !, as an argument and a return
 *       value, (int)nullptr with a cast; <stdbool.h> on top still works
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

/* ---- [0] binary ---- */
#if 0b101 != 5 || 0B1'0 != 2
#error "binary constant in #if"
#endif
static unsigned char bin_arr[0b1000];
static unsigned int bin_sel(unsigned int v) {
    switch (v) {
    case 0b11: return 1;
    case 0b1'00: return 2;
    default: return 0;
    }
}
static unsigned char t_binary(void) {
    volatile unsigned char r = 0b00000101;
    unsigned long big = 0b1000'0000'0000'0000'0000'0000'0000'0001UL;
    return r == 5 && 0B1111'0000 == 0xF0 && 0b1u == 1 && 0b1L == 1L && sizeof(0b1L) == 4 &&
           0b1111111111111111 == 0xFFFF && 0b1111111111111111 == 65535u &&
           big == 0x80000001UL && 0b11ULL == 3 && sizeof bin_arr == 8 &&
           bin_sel(3) == 1 && bin_sel(4) == 2 && bin_sel(5) == 0;
}

/* ---- [1] digit separators ---- */
#if 1'000 != 1000 || 0xD0'20 != 0xD020
#error "digit separators in #if"
#endif
#define TWICE(x) ((x) * 2)
#define STR(x) #x
#define XSTR(x) STR(x)
static unsigned char t_separators(void) {
    unsigned int a = 1'000;
    unsigned int h = 0xD0'20;
    unsigned char b = 0b1010'0101;
    unsigned int o = 0'17;                 /* octal: 15 */
    unsigned long m = 1'000'000L;
    float f = 1'000.5f;
    float e = 1.2'5e1'0;                    /* 1.25e10 */
    float x = 0x1'0p0;                      /* 16.0 */
    const char *s = STR(1'000);           /* the spelling kept */
    return a == 1000 && h == 0xD020 && b == 0xA5 && o == 15 && m == 1000000L &&
           f == 1000.5f && e > 1.24e10f && e < 1.26e10f && x == 16.0f &&
           TWICE(1'0) == 20 && s[0] == '1' && s[1] == '\'' && s[2] == '0' && s[5] == 0; // a comment after 1'0
}

/* ---- [2] static_assert ---- */
static_assert(sizeof(int) == 2);
static_assert(sizeof(long) == 4, "long is 4 bytes");
_Static_assert(1 + 1 == 2);
struct sa_member {
    char a;
    static_assert(sizeof(char) == 1);
    int b;
    _Static_assert(sizeof(int) == 2, "in a struct body");
};
static unsigned char t_static_assert(void) {
    static_assert(sizeof(struct sa_member) == 3);
    static_assert(0b11 == 3, "a binary constant");
    {
        static_assert(1'0 == 10);
    }
    return sizeof(struct sa_member) == 3;
}

/* ---- [3] bool / true / false ---- */
#if !true || false
#error "true / false in #if"
#endif
static bool negate(bool v) { return !v; }
static unsigned char t_bool(void) {
    bool b = 5;
    bool t = true, f = false;
    volatile int sum = true + true;
    return sizeof(bool) == 1 && sizeof(true) == 1 && b == 1 && t && !f && sum == 2 &&
           !true == 0 && negate(false) == true && negate(t) == false && (true ? 1 : 0);
}

/* ---- [4] nullptr ---- */
struct node { int v; struct node *next; };
typedef char *str_t;
static int seven(void) { return 7; }
static int is_null(const void *p) { return p == nullptr; }
static char *none(void) { return nullptr; }
static unsigned char t_nullptr(void) {
    char *p = nullptr;
    struct node n = { 1, nullptr };
    int (*fp)(void) = nullptr;
    str_t q = nullptr;
    int i = (int)nullptr;
    unsigned char ok = p == nullptr && !n.next && fp == nullptr && q == 0 && i == 0 &&
                       is_null(nullptr) && none() == nullptr && sizeof(nullptr) == 2;
    fp = seven;
    p = (char *)&n;
    ok = ok && fp != nullptr && fp() == 7 && p != nullptr && !is_null(p);
    p = nullptr;
    return ok && !p;
}

/* <stdbool.h> after the keywords: its macros give the same */
#include <stdbool.h>
static unsigned char t_stdbool(void) {
    bool b = true;
    return b && sizeof(true) == 1 && __bool_true_false_are_defined == 1
#if true
           && 1
#else
           && 0
#endif
        ;
}

int main(void) {
    OUT[5] = 0;
    OUT[0] = t_binary();
    OUT[1] = t_separators();
    OUT[2] = t_static_assert();
    OUT[3] = t_bool();
    OUT[4] = t_nullptr() && t_stdbool();
    OUT[5] = 0xAA;
    return 0;
}
