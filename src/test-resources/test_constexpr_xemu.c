/* test_constexpr_xemu.c — constexpr variables (#804)
 *
 * A constexpr object's value where a constant is needed: array sizes, case
 * labels, _Static_assert, enum values, static and file-scope initializers,
 * another constexpr; signed, unsigned char, long and float ones; one in a
 * block hiding a file-scope one, and the file-scope one after the block; its
 * address (an object like a const); the C23 keyword only where a specifier
 * goes (a variable named constexpr is not taken for it).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

constexpr unsigned int N = 4;
constexpr unsigned int M = N * 3;
constexpr signed int NEG = -2;
constexpr unsigned char SMALL = 200;
constexpr signed long BIG = 100000L;
constexpr float HALF = 0.5;

unsigned char arr[N];
unsigned char arr2[M + 1];
_Static_assert(sizeof arr2 == 13, "M + 1");
_Static_assert(NEG < 0, "NEG is signed");
enum { E = N * 10 };
unsigned int g = M + E;          /* 52 */
float gf = HALF * 4;             /* 2.0 */

static unsigned char pick(unsigned int k) {
    switch (k) {
    case N: return 1;
    case M: return 2;
    case (unsigned int)E: return 3;
    default: return 0;
    }
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 9; i++) RESULT(i) = 0;

    RESULT(0) = (sizeof arr == 4 && sizeof arr2 == 13) ? 1 : 0;
    RESULT(1) = (pick(4) == 1 && pick(12) == 2 && pick(40) == 3 && pick(5) == 0) ? 2 : 0;
    RESULT(2) = (g == 52 && E == 40) ? 3 : 0;
    RESULT(3) = (NEG * 3 == -6 && SMALL + 100 == 300 && BIG / 10 == 10000L) ? 4 : 0;
    RESULT(4) = (gf == 2.0 && HALF + HALF == 1.0) ? 5 : 0;
    {
        constexpr unsigned int N = 9;     /* hides the file's */
        static unsigned char local[N];
        static unsigned int s = N + 1;
        RESULT(5) = (sizeof local == 9 && s == 10) ? 6 : 0;
    }
    {
        const unsigned int *p = &N;
        RESULT(6) = (*p == 4 && sizeof arr == N) ? 7 : 0;
    }
    {
        int constexpr = 3;                /* an identifier here */
        RESULT(7) = constexpr + 1 == 4 ? 8 : 0;
    }

    RESULT(8) = 0xAA;
    return 0;
}
