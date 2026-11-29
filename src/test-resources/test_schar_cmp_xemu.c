/* test_schar_cmp_xemu.c — signed char comparisons done on the bytes (#826)
 *
 * cc45 compares two sign-extended bytes (or one and a constant in
 * -128..127) as bytes: a - b with C = not less from N xor V, <= / > with the
 * operands swapped. Each relation of the edge values -128, -1, 0, 1, 127, in
 * both orders (the overflowing pairs -128 < 127 and 127 > -128 among them):
 * v[] is ascending, so v[i] OP v[j] is i OP j on the (unsigned) indexes.
 * Variables against variables as values and as branches, against constants,
 * a sign-extended expression, and a loop `for (c = ...; c <= b; ++c)`.
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

signed char v[5] = {-128, -1, 0, 1, 127};
signed char ga, gb;
unsigned char gu;
unsigned int n;

static unsigned char lt(signed char a, signed char b) { return a < b; }
static unsigned char le(signed char a, signed char b) { return a <= b; }
static unsigned char gt(signed char a, signed char b) { return a > b; }
static unsigned char ge(signed char a, signed char b) { return a >= b; }

int main(void) {
    unsigned char i, j, ok;
    signed char c;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    /* 1: relations as values (through the functions' parameters) */
    ok = 1;
    for (i = 0; i < 5; i++)
        for (j = 0; j < 5; j++) {
            if (lt(v[i], v[j]) != (i < j)) ok = 0;
            if (le(v[i], v[j]) != (i <= j)) ok = 0;
            if (gt(v[i], v[j]) != (i > j)) ok = 0;
            if (ge(v[i], v[j]) != (i >= j)) ok = 0;
        }
    RESULT(0) = ok ? 1 : 0;

    /* 2: relations as branches, on globals */
    ok = 1;
    for (i = 0; i < 5; i++)
        for (j = 0; j < 5; j++) {
            unsigned char r = 0, want = 0;
            ga = v[i];
            gb = v[j];
            if (ga < gb) r |= 1;
            if (ga <= gb) r |= 2;
            if (ga > gb) r |= 4;
            if (ga >= gb) r |= 8;
            if (ga == gb) r |= 16;
            if (ga != gb) r |= 32;
            if (i < j) want |= 1;
            if (i <= j) want |= 2;
            if (i > j) want |= 4;
            if (i >= j) want |= 8;
            if (i == j) want |= 16;
            if (i != j) want |= 32;
            if (r != want) ok = 0;
        }
    RESULT(1) = ok ? 2 : 0;

    /* 3: against constants (the edges too) */
    ok = 1;
    for (i = 0; i < 5; i++) {
        ga = v[i];
        if ((ga < -1) != (i < 1)) ok = 0;
        if ((ga <= 0) != (i <= 2)) ok = 0;
        if ((ga > 1) != (i > 3)) ok = 0;
        if ((ga >= 127) != (i >= 4)) ok = 0;
        if ((ga > -128) != (i > 0)) ok = 0;
        if ((ga <= -128) != (i == 0)) ok = 0;
        if ((ga < 127) != (i < 4)) ok = 0;
        if ((ga >= -1) != (i >= 1)) ok = 0;
    }
    RESULT(2) = ok ? 3 : 0;

    /* 4: the operands in both orders: a constant on the left */
    ok = 1;
    for (i = 0; i < 5; i++) {
        gb = v[i];
        if ((0 < gb) != (i > 2)) ok = 0;
        if ((-1 >= gb) != (i <= 1)) ok = 0;
    }
    RESULT(3) = ok ? 4 : 0;

    /* 5: a sign-extended expression: (signed char)(u ^ 0x80) */
    ok = 1;
    for (i = 0; i < 5; i++) {
        gu = (unsigned char)v[i] ^ 0x80;    /* back to v[i] through the cast */
        gb = 0;
        if (((signed char)(gu ^ 0x80) < gb) != (i < 2)) ok = 0;
        if (((signed char)(gu ^ 0x80) >= v[3]) != (i >= 3)) ok = 0;
    }
    RESULT(4) = ok ? 5 : 0;

    /* 6: the loop of the issue: for (c = -3; c <= gb; ++c) */
    ok = 1;
    n = 0;
    gb = 2;
    for (c = -3; c <= gb; ++c) n++;
    if (n != 6) ok = 0;
    n = 0;
    gb = -128;
    for (c = -3; c <= gb; ++c) n++;
    if (n != 0) ok = 0;
    n = 0;
    gb = 126;
    for (c = 120; c < gb; ++c) n++;
    if (n != 6) ok = 0;
    RESULT(5) = ok ? 6 : 0;

    /* 7: equality of the bytes (already bytes before) and the values -1 / 0 */
    ok = 1;
    for (i = 0; i < 5; i++)
        for (j = 0; j < 5; j++)
            if ((v[i] == v[j]) != (i == j) || (v[i] != v[j]) != (i != j)) ok = 0;
    RESULT(6) = ok ? 7 : 0;

    RESULT(7) = 0xAA;
    return 0;
}
