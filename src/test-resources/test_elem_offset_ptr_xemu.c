/* test_elem_offset_ptr_xemu.c — element addresses one constant index apart, through pointers (#824)
 *
 * cc45's CSE computes &p[i + c] as &p[i] (an element of p with the same i
 * computed in the block) plus c elements, and &b[i + 20][i] as &b[i][i] +
 * 20 rows, for a base that is not a global (a global's are folded already:
 * test_elem_offset_xemu.c). The values are what matter: p[i], p[i + 1],
 * p[i + 30], p[i - 1] through a pointer parameter; rows of a 2D array
 * (b[i], b[i + 20]); a struct member's array; i changed between two
 * accesses; elements of 1, 2 and 5 bytes; and &p[i] of a char and of an
 * int through one pointer (two addresses: the element size is part of it).
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

struct P { signed int x, y; unsigned char t; };      /* 5 bytes */
struct H { unsigned char n; signed int v[10]; };

signed int A1[50];
signed int A2[50][50];
unsigned char C[40];
struct P PS[12];
struct H HS;

/* the issue's p8 */
static __attribute__((noinline)) void p8(signed int *a, signed int (*b)[50], signed int v, signed int w) {
    signed int l = v + 5;
    a[l] = w;
    a[l + 1] = a[l];
    a[l + 30] = l;
    b[l][l] = l;
    b[l + 20][l] = a[l];
}

static __attribute__((noinline)) signed int around(signed int *p, signed int i) {
    p[i] = 10;
    p[i + 1] = 20;
    p[i - 1] = 30;
    p[i + 30] = 40;
    return p[i - 1] + p[i] + p[i + 1] + p[i + 30];
}

/* i changes between the accesses: &p[i + 1] after it is not the old one */
static __attribute__((noinline)) signed int moved(signed int *p, signed int i) {
    p[i] = 1;
    i = i + 3;
    p[i + 1] = 2;
    return p[i - 3] * 10 + p[i + 1];
}

static __attribute__((noinline)) unsigned char bytes(unsigned char *c, signed int i) {
    c[i] = 1;
    c[i + 1] = 2;
    c[i + 2] = 3;
    c[i - 1] = 4;
    return (unsigned char)(c[i - 1] + c[i] + c[i + 1] + c[i + 2]);
}

static __attribute__((noinline)) signed int fives(struct P *s, signed int i) {
    s[i].x = 100;
    s[i + 1].y = 200;
    s[i + 2].t = 7;
    s[i - 1].x = 300;
    return s[i].x + s[i + 1].y + s[i + 2].t + s[i - 1].x;
}

static __attribute__((noinline)) signed int member(struct H *h, signed int i) {
    h->v[i] = 5;
    h->v[i + 2] = 6;
    h->n = 9;
    return h->v[i] + h->v[i + 2] + h->n;
}

/* one pointer, a char and an int element of the same index */
static __attribute__((noinline)) signed int twoSizes(unsigned char *p, unsigned char i) {
    return p[i] + ((signed int *)p)[i];
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 8; i++) RESULT(i) = 0;

    p8(A1, A2, 3, 7);
    p8(A1, A2, 0, -2);
    RESULT(0) = (A1[8] == 7 && A1[9] == 7 && A1[38] == 8 && A2[8][8] == 8 && A2[28][8] == 7 &&
                 A1[5] == -2 && A1[6] == -2 && A1[35] == 5 && A2[5][5] == 5 && A2[25][5] == -2) ? 1 : 0;

    RESULT(1) = (around(A1, 12) == 100 && A1[11] == 30 && A1[12] == 10 && A1[13] == 20 && A1[42] == 40 &&
                 around(A1 + 1, 2) == 100 && A1[2] == 30) ? 2 : 0;

    A1[20] = 0; A1[24] = 0;
    RESULT(2) = (moved(A1, 20) == 12 && A1[20] == 1 && A1[24] == 2 && moved(A1, 30) == 12) ? 3 : 0;

    RESULT(3) = (bytes(C, 30) == 10 && C[29] == 4 && C[30] == 1 && C[31] == 2 && C[32] == 3 && bytes(C, 1) == 10) ? 4 : 0;

    RESULT(4) = (fives(PS, 5) == 607 && PS[5].x == 100 && PS[6].y == 200 && PS[7].t == 7 && PS[4].x == 300 &&
                 fives(PS, 1) == 607) ? 5 : 0;

    RESULT(5) = (member(&HS, 3) == 20 && HS.v[3] == 5 && HS.v[5] == 6 && HS.n == 9 && member(&HS, 0) == 20) ? 6 : 0;

    C[4] = 0x11;
    C[8] = 0x34; C[9] = 0x12;
    RESULT(6) = (twoSizes(C, 4) == 0x11 + 0x1234 && twoSizes(C + 1, 0) == 1 + 0x0201) ? 7 : 0;   /* (C[1], C[2]: bytes(C, 1)) */

    RESULT(7) = 0xAA;
    return 0;
}
