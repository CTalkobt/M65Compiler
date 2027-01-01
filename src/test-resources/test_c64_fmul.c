/* test_c64_fmul.c: __float_mul (RAM) against __float_mul_rom (the C64 BASIC ROM's
   FMULT) over 1500 operand pairs: zeros, underflow, exponents near the
   scaling limit, zero low bytes, all-ones mantissas (#1403). Writes the
   mismatches (16 bits) at $C0D4 and $AA at $C0D6, the first mismatch's
   a, b, ROM and RAM results at $C0C0. test_target.sh runs it on mmemu. */
extern unsigned char _float_a[5], _float_b[5];
extern void _float_mul(void);
extern void _float_mul_rom(void);
static unsigned long seed = 12345;
static unsigned char rnd(void) { seed = seed * 1103515245UL + 12345UL; return (unsigned char)(seed >> 16); }
unsigned char A[5], B[5], R1[5];
int main(void) {
    unsigned n, bad = 0, i;
    volatile unsigned char *o = (unsigned char *)0xC0C0;
    for (n = 0; n < 1500; n++) {
        unsigned char k = rnd();
        for (i = 0; i < 5; i++) { A[i] = rnd(); B[i] = rnd(); }
        /* exponents: spread, near 128 sums, large sums, zeros */
        if (k < 40) { A[0] = 64 + (rnd() & 127); B[0] = 256 - A[0] - (rnd() & 3); }
        else if (k < 60) { A[0] = 190 + (rnd() & 63); B[0] = 190 + (rnd() & 63); }
        else if (k < 70) A[0] = 0;
        else if (k < 80) B[0] = 0;
        else if (k < 120) { A[4] = 0; if (k & 1) A[3] = 0; }
        else if (k < 160) { B[4] = 0; B[3] = 0; if (k & 1) B[2] = 0; }
        else if (k < 180) { A[1] |= 0x7F; A[2] = A[3] = A[4] = 0xFF; B[1] |= 0x7F; B[2] = B[3] = 0xFF; }
        else { A[0] = 100 + (rnd() & 63); B[0] = 100 + (rnd() & 63); }
        *(volatile unsigned char *)0x68 = 0;
        for (i = 0; i < 5; i++) { _float_a[i] = A[i]; _float_b[i] = B[i]; }
        _float_mul_rom();
        for (i = 0; i < 5; i++) R1[i] = _float_a[i];
        for (i = 0; i < 5; i++) { _float_a[i] = A[i]; _float_b[i] = B[i]; }
        _float_mul();
        for (i = 0; i < 5; i++) if (_float_a[i] != R1[i]) break;
        if (i < 5) {
            if (!bad) { for (i = 0; i < 5; i++) { o[i] = A[i]; o[5 + i] = B[i]; o[10 + i] = R1[i]; o[15 + i] = _float_a[i]; } }
            bad++;
        }
    }
    o[20] = bad; o[21] = bad >> 8; o[22] = 0xAA;
    return 0;
}
