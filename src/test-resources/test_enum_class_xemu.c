/* test_enum_class_xemu.c — enum class / enum struct and underlying types (#812)
 *
 * enum class Name { ... }: enumerators named Name::A only (two enums may
 * have the same enumerator names), a value converted to an integer only by
 * a cast, comparisons between values of one enum; an underlying type (enum
 * class Dir : char) sets the size and signedness, also of a plain enum (C23
 * enum E : long). Checks: the values, E::A for a plain enum too, sizes,
 * comparisons, a switch on one, casts both ways, a parameter and a result,
 * a struct member and an array of a one-byte enum, a signed underlying type,
 * an enumerator naming an earlier one in its own enum, the type by its tag
 * (Dir d;, #807).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

enum class Dir : char { Up, Down, Left = 5, Right };
enum class Key { Up = 10, Down, Fire = Down + 4 };     /* Up / Down again: no clash */
enum struct Small : signed char { Neg = -2, Zero, One };
enum Big : long { BIG_A = 1, BIG_B = 0x12345 };        /* a plain enum with an underlying type */
enum Plain { P_A = 3, P_B };

struct Pad { char tag; Dir d; char end; };

Dir dirs[4];

static __attribute__((noinline)) Dir turn(Dir d) {
    switch (d) {
    case Dir::Up:    return Dir::Right;
    case Dir::Right: return Dir::Down;
    case Dir::Down:  return Dir::Left;
    default:         return Dir::Up;
    }
}

static __attribute__((noinline)) int code(Key k) { return (int)k * 2; }

int main(void) {
    for (int i = 0; i < 12; i++) RESULT(i) = 0;

    /* 1: the values, by cast */
    RESULT(0) = ((int)Dir::Up == 0 && (int)Dir::Down == 1 && (int)Dir::Left == 5 && (int)Dir::Right == 6) ? 1 : 0;

    /* 2: another enum class with the same enumerator names; one naming an earlier one */
    RESULT(1) = ((int)Key::Up == 10 && (int)Key::Down == 11 && (int)Key::Fire == 15) ? 2 : 0;

    /* 3: sizes: char, int (the default), signed char, long */
    RESULT(2) = (sizeof(Dir) == 1 && sizeof(Key) == 2 && sizeof(Small) == 1 && sizeof(enum Big) == 4 &&
                 sizeof(dirs) == 4) ? 3 : 0;

    /* 4: comparisons between values of one enum */
    Dir d = Dir::Left;
    Dir e = Dir::Right;
    RESULT(3) = (d != e && d < e && e > d && d == Dir::Left && !(d >= e)) ? 4 : 0;

    /* 5: a switch on one, a parameter and a result */
    Dir t = turn(turn(turn(Dir::Up)));   /* Up -> Right -> Down -> Left */
    RESULT(4) = (t == Dir::Left && turn(t) == Dir::Up) ? 5 : 0;

    /* 6: casts both ways */
    Dir c = (Dir)6;
    int n = (int)c + code(Key::Down);
    RESULT(5) = (c == Dir::Right && n == 28) ? 6 : 0;

    /* 7: a struct member and an array of a one-byte enum */
    struct Pad p;
    p.tag = 0x11; p.d = Dir::Down; p.end = 0x22;
    for (int i = 0; i < 4; i++) dirs[i] = (Dir)i;
    RESULT(6) = (sizeof(struct Pad) == 3 && p.tag == 0x11 && p.end == 0x22 && p.d == Dir::Down &&
                 dirs[3] == (Dir)3 && ((unsigned char *)dirs)[2] == 2) ? 7 : 0;

    /* 8: a signed underlying type */
    Small s = Small::Neg;
    signed int sv = (signed int)s;
    RESULT(7) = (sv == -2 && (signed int)Small::One == 0 && s < Small::Zero) ? 8 : 0;

    /* 9: a plain enum with an underlying type: 32-bit values, still an integer */
    enum Big b = BIG_B;
    long bl = b + 1;
    RESULT(8) = (bl == 0x12346L && Big::BIG_A == 1) ? 9 : 0;

    /* 10: E::A for a plain enum, which still converts */
    int pv = Plain::P_B + P_A;
    RESULT(9) = (pv == 7) ? 10 : 0;

    /* 11: the enum class through a pointer */
    Dir *dp = &d;
    *dp = Dir::Up;
    RESULT(10) = (d == Dir::Up && *dp == Dir::Up) ? 11 : 0;

    RESULT(11) = 0xAA;
    return 0;
}
