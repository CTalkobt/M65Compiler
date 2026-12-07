/* lto_conv/stack.c — the stack-convention half of lto_conv (built with
 * -fno-zpcall); see zp.c */

struct Pair { unsigned int lo, hi; };

/* in zp.c (ZP convention) */
unsigned int z_twice(unsigned int v);
unsigned long z_add(unsigned long a, unsigned char b);

unsigned int s_mix(unsigned char a, unsigned int b, unsigned char c) { return a * b + c; }

unsigned long s_long(unsigned long v, unsigned int k) { return v * k + k; }

struct Pair s_pair(const unsigned int *p) {
    struct Pair r;
    r.lo = p[1];
    r.hi = p[0];
    return r;
}

/* stack -> ZP: z_twice(n) + (z_add(70000, 5) truncated to 16 bits) + 1 */
unsigned int s_back(unsigned int n) {
    unsigned int t = z_twice(n);
    unsigned long l = z_add(70000UL, 5);
    return t + (unsigned int)l + 1;
}

unsigned int s_step(unsigned int n) { return z_twice(n) + 1; }

float s_scale(float f, unsigned char k) { return f * k + 0.5f; }
