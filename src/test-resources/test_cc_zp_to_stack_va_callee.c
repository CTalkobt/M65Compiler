/* test_cc_zp_to_stack_va_callee.c — the stack-convention (-fno-zpcall)
 * callees of test_cc_zp_to_stack_va.c: a variadic one, and one with 36
 * bytes of parameters */
#include <stdarg.h>

unsigned int vsum(unsigned char n, ...) {
    va_list ap;
    unsigned int s = 0;
    va_start(ap, n);
    while (n--) s += va_arg(ap, unsigned int);
    va_end(ap);
    return s;
}

unsigned long l9(unsigned long a, unsigned long b, unsigned long c, unsigned long d, unsigned long e,
                 unsigned long f, unsigned long g, unsigned long h, unsigned long i) {
    return a + b + c + d + e + f + g + h + i;
}
