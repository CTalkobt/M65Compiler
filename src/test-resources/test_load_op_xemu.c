/* test_load_op_xemu.c — a byte load whose one use is the xor / and / or /
 * add right after it reads the byte in the op, eor (p),y (#1345: AES's
 * AddRoundKey, lda (key),y / eor (state),y / sta (state),y); a constant
 * address is still read as an absolute load
 *
 * Results at $C0C0 (01 = pass):
 *   +0 xor, and, or, add of *p and a value, p a parameter
 *   +1 p[k] with k a loop counter: AddRoundKey's (*state)[i][j] ^= key[...]
 *   +2 members at offsets of a struct through a pointer
 *   +3 a constant address (a CIA's TOD register read) and a RAM one
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char u8;
typedef u8 state_t[4][4];

u8 a[16], b[16], c[16];
struct rec { u8 x, y, z; u8 pad[7]; u8 w; };
struct rec r1 = { 3, 5, 9, {0}, 0x40 };
volatile u8 vk = 0x5A;

/* (not inlined: other files may call them) */
/* (the other operand a computed value: (k + 1), p[1] ^ ...) */
u8 ops(const u8 *p, u8 k) {
    u8 t1 = p[1] ^ (u8)(k + 1), t2 = p[2] & (u8)(k + 2), t3 = p[3] | (u8)(k + 3), t4 = p[4] + (u8)(k + 4);
    return (u8)(t1 + t2 * 3 + t3 * 5 + t4 * 7);
}
void ark(state_t *state, const u8 *rk) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j) (*state)[i][j] ^= rk[(i * 4) + j];
}
u8 members(const struct rec *s, u8 k) {
    return (u8)((s->x ^ (u8)(k + 1)) + (s->z & (u8)(k + 2)) + (s->w | (u8)(k + 3)));
}
u8 peeks(void) {
    u8 m = *(volatile u8 *)0xDC08 | 0x80;   /* (a constant address: lda $DC08) */
    u8 n = *(u8 *)0x0400 ^ (u8)(vk - 0x4B);   /* (0x0F) */
    return (u8)(m & 0x80) + n;
}

int main(void) {
    u8 n, ok, k = vk;
    u8 x[5] = { 0, 0xC3, 0x96, 0x21, 0xF0 };
    unsigned want;

    /* +0 */
    want = (u8)(((x[1] ^ (u8)(k + 1)) + (x[2] & (u8)(k + 2)) * 3 + (x[3] | (u8)(k + 3)) * 5 + (u8)(x[4] + (u8)(k + 4)) * 7));
    OUT[0] = ops(x, k) == (u8)want;

    /* +1 */
    for (n = 0; n < 16; n++) { a[n] = (u8)(n * 17 + 1); b[n] = (u8)(n * 29 + 7); c[n] = a[n] ^ b[n]; }
    ark((state_t *)a, b);
    ok = 1;
    for (n = 0; n < 16; n++) if (a[n] != c[n]) ok = 0;
    OUT[1] = ok;

    /* +2 */
    OUT[2] = members(&r1, k) == (u8)((3 ^ 0x5B) + (9 & 0x5C) + (0x40 | 0x5D));

    /* +3 */
    *(u8 *)0x0400 = 0x33;
    OUT[3] = peeks() == (u8)(0x80 + (0x33 ^ 0x0F));

    OUT[4] = 0xAA;
    return 0;
}
