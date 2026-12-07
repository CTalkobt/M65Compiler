/* test_cc_zp_to_stack_va.c — a ZP-convention object calls a variadic function
 * defined in a stack-convention object (test_cc_zp_to_stack_va_callee.c).
 * A variadic callee takes the stack convention, and cc45 makes the call that
 * way: no thunk (#1060: ln45 had bridged it as a ZP call, which got the
 * arguments wrong). So does a callee with more than 32 bytes of parameters
 * (nine longs). Results at $4000: vsum(3, 10, 20, 30) = 60, then
 * vsum(1, 0x1234) = 0x1234, then l9(1, ..., 9) = 45, then $FF.
 */
unsigned int vsum(unsigned char n, ...);
unsigned long l9(unsigned long a, unsigned long b, unsigned long c, unsigned long d, unsigned long e,
                 unsigned long f, unsigned long g, unsigned long h, unsigned long i);

int main(void) {
    volatile unsigned char *out = (volatile unsigned char *)0x4000;
    unsigned int a = vsum(3, 10, 20, 30);
    unsigned int b = vsum(1, 0x1234);
    out[0] = (unsigned char)a;
    out[1] = (unsigned char)(a >> 8);
    out[2] = (unsigned char)b;
    out[3] = (unsigned char)(b >> 8);
    out[4] = (unsigned char)l9(1, 2, 3, 4, 5, 6, 7, 8, 9);
    out[5] = 0xFF;
    return 0;
}
