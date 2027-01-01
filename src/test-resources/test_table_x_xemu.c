/* test_table_x_xemu.c — p[k] = tbl[p[k]] (#1345): a byte table at a byte
 * index read with X (ldx k / lda tbl,x), Y kept for the loop's (p),y
 * accesses; p[k] read and written through (p),y with Y = k when p (a
 * register variable) is not written in the loop, the address used twice.
 * Also a loop that steps its pointer (the single-access rule), one with a
 * call, tables at offsets and a 16-bit element beside them. Expected values
 * computed outside cc45 (cc -DHOST)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the rolled S-box loop (SubBytes' p[k] = sbox[p[k]])
 *   [1] a pointer stepped in the loop
 *   [2] a call in the loop
 *   [3] offsets, a word beside
 *   [4..6] 0
 *   [7] $AA sentinel
 */
#ifdef HOST
#include <stdio.h>
#include <stdint.h>
typedef uint8_t U8;
typedef uint16_t U16;
static U8 OUT[8];
#else
#define OUT ((volatile unsigned char *)0xC0C0)
typedef unsigned char U8;
typedef unsigned short U16;
#endif
static U8 sbox[256];
static const U8 small[8] = {3, 1, 4, 1, 5, 9, 2, 6};
static U16 words[8] = {1000, 2000, 3000, 4000, 5000, 6000, 7000, 8000};
static U8 st[16], st2[20];
static U8 calls;
typedef U8 state_t[4][4];
static void sub(state_t *state) {
    U8 *p = (U8 *)state;
    U8 k;
    for (k = 0; k < 16; k++) p[k] = sbox[p[k]];
}
static U8 step(U8 *p, U8 n) {
    U8 k, acc = 0;
    for (k = 0; k < n; k++) { acc = (U8)(acc + sbox[*p]); *p = (U8)(acc ^ small[k & 7]); p++; }
    return acc;
}
static U8 bump(U8 x) { calls++; return (U8)(x + 7); }
static void withcall(U8 *p) {
    U8 k;
    for (k = 0; k < 12; k++) p[k] = bump(sbox[p[k]]);
}
static U16 mixed(U8 *p) {
    U8 k;
    U16 s = 0;
    for (k = 0; k < 8; k++) {
        p[k] = (U8)(small[k] + sbox[(U8)(p[k] + 1)]);
        s = (U16)(s + words[p[k] & 7] + p[k]);
    }
    return s;
}
static U16 sum(const U8 *p, U8 n) {
    U16 s = 0;
    U8 i;
    for (i = 0; i < n; i++) s = (U16)(s * 3 + p[i]);
    return s;
}
int main(void) {
    U16 i;
    U8 r1;
    U16 r3, h0, h1, h2, h3;
    for (i = 0; i < 8; i++) OUT[i] = 0;
    for (i = 0; i < 256; i++) sbox[i] = (U8)((i * 7 + 99) ^ (i >> 3));
    for (i = 0; i < 16; i++) st[i] = (U8)(i * 17 + 5);
    for (i = 0; i < 20; i++) st2[i] = (U8)(200 - i * 9);
    sub((state_t *)st);
    sub((state_t *)(st2 + 2));
    h0 = sum(st, 16);
    r1 = step(st2, 20);
    h1 = sum(st2, 20);
    withcall(st2 + 4);
    h2 = sum(st2, 20);
    r3 = mixed(st + 3);
    h3 = sum(st, 16);
#ifdef HOST
    printf("%04X %02X %04X %04X %u %04X %04X\n", h0, r1, h1, h2, calls, r3, h3);
#endif
    OUT[0] = h0 == 0x1606;
    OUT[1] = r1 == 0x70 && h1 == 0xA6F3;
    OUT[2] = h2 == 0x6E6D && calls == 12;
    OUT[3] = r3 == 0xA80A && h3 == 0x01A4;
    OUT[7] = 0xAA;
    return 0;
}
