/* test_vec_frame_xemu.c — GCC vector operations in functions with a stack
 * frame (#1063): an operand's address loaded from the frame (ldax.local
 * keeps its high byte in __zp_scratch) must not overwrite the address
 * already put there for the other operand
 *
 * Each function is #pragma cc45 recurse (a stack frame), the operations in
 * a loop (the compound literal and the result in frame temporaries):
 *   [0] short elements, + of a compound literal (GTE 20050604-1's)
 *   [1] short elements, - and ^ of a local vector
 *   [2] char elements, & and | of a compound literal
 *   [3] a scalar operand (v + k)
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

typedef unsigned short v4hi __attribute__ ((vector_size (8)));
typedef unsigned char v8qi __attribute__ ((vector_size (8)));

union { v4hi v; unsigned short s[4]; } u;
v4hi w;
v8qi q;

#pragma cc45 recurse
void add_lit(void) {
    unsigned int i;
    for (i = 0; i < 2; i++) u.v += (v4hi) { 12, 32768 };
}

#pragma cc45 recurse
unsigned int sub_xor(unsigned char n) {
    v4hi a = { 1000, 2000, 3000, 4000 };
    v4hi m = { 0x00FF, 0xFF00, 0x0F0F, 0xF0F0 };
    unsigned char i;
    for (i = 0; i < n; i++) {
        a -= (v4hi) { 10, 20, 30, 40 };
        a ^= m;
    }
    w = a;
    return a[0] + a[3];
}

#pragma cc45 recurse
void and_or(void) {
    unsigned char i;
    q = (v8qi) { 0xFF, 0x0F, 0xF0, 0x55, 0xAA, 0x00, 0x81, 0x7E };
    for (i = 0; i < 2; i++) {
        q &= (v8qi) { 0xF0, 0xFF, 0x3C, 0x0F, 0xFF, 0xFF, 0x01, 0x70 };
        q |= (v8qi) { 0x01, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00 };
    }
}

#pragma cc45 recurse
unsigned int scalar(unsigned int k) {
    v4hi a = { 1, 2, 3, 4 };
    unsigned char i;
    for (i = 0; i < 3; i++) a = a + k;
    return a[0] + a[1] + a[2] + a[3];
}

int main(void) {
    unsigned char i;
    for (i = 0; i < 5; i++) OUT[i] = 0;
    add_lit();
    OUT[0] = (u.s[0] == 24 && u.s[1] == 0 && u.s[2] == 0 && u.s[3] == 0) ? 1 : 2;
    {
        /* one pass: (1000-10)^0x00FF = 990^255 = 0x0321, (4000-40)^0xF0F0 = 0x0F78^0xF0F0 = 0xFF88 */
        unsigned int r = sub_xor(1);
        OUT[1] = (r == (unsigned int)(0x0321 + 0xFF88) && w[1] == (unsigned short)((2000 - 20) ^ 0xFF00) &&
                  w[2] == (unsigned short)((3000 - 30) ^ 0x0F0F)) ? 1 : 2;
    }
    and_or();
    OUT[2] = (q[0] == 0xF1 && q[1] == 0x0F && q[2] == 0x30 && q[3] == 0x05 && q[4] == 0xAA && q[5] == 0x80 &&
              q[6] == 0x01 && q[7] == 0x70) ? 1 : 2;
    OUT[3] = (scalar(5) == 1 + 2 + 3 + 4 + 4 * 15) ? 1 : 2;
    OUT[4] = 0xAA;
    return 0;
}
