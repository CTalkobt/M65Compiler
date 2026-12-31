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
u8 ops(const u8 *p, u8 k) {
    u8 t1 = *p ^ k, t2 = *p & k, t3 = *p | k, t4 = *p + k;
    return (u8)(t1 + t2 * 3 + t3 * 5 + t4 * 7);
}
void ark(state_t *state, const u8 *rk) {
    u8 i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j) (*state)[i][j] ^= rk[(i * 4) + j];
}
u8 members(const struct rec *s, u8 k) {
    return (u8)((s->x ^ k) + (s->z & k) + (s->w | k));
}
u8 peeks(void) {
    u8 m = *(volatile u8 *)0xDC08 | 0x80;   /* (a constant address: lda $DC08) */
    u8 n = *(u8 *)0x0400 ^ 0x0F;
    return (u8)(m & 0x80) + n;
}

int main(void) {
    u8 n, ok, k = vk;
    u8 x = 0xC3;
    unsigned want;

    /* +0 */
    want = (u8)(((x ^ k) + (x & k) * 3 + (x | k) * 5 + (u8)(x + k) * 7));
    OUT[0] = ops(&x, k) == (u8)want;

    /* +1 */
    for (n = 0; n < 16; n++) { a[n] = (u8)(n * 17 + 1); b[n] = (u8)(n * 29 + 7); c[n] = a[n] ^ b[n]; }
    ark((state_t *)a, b);
    ok = 1;
    for (n = 0; n < 16; n++) if (a[n] != c[n]) ok = 0;
    OUT[1] = ok;

    /* +2 */
    OUT[2] = members(&r1, k) == (u8)((3 ^ 0x5A) + (9 & 0x5A) + (0x40 | 0x5A));

    /* +3 */
    *(u8 *)0x0400 = 0x33;
    OUT[3] = peeks() == (u8)(0x80 + (0x33 ^ 0x0F));

    OUT[4] = 0xAA;
    return 0;
}
