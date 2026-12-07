/* lto_conv/zp.c — calls between a ZP-convention file and a stack-convention
 * one (LTO stage B6, #1055). Built with the ZP convention (cc45's default);
 * stack.c with -fno-zpcall. Without LTO, ln45 bridges each call between the
 * two with a thunk; with LTO, both regenerated, the call is made in the
 * callee's convention and no thunk is generated.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] chars and ints, ZP -> stack
 *   [1] a long, and a long result, ZP -> stack
 *   [2] a pointer and a struct result (hidden result pointer), ZP -> stack
 *   [3] stack -> ZP: stack.c calls back into this file
 *   [4] a chain: ZP -> stack -> ZP, a value kept across the calls
 *   [5] a float argument and result, ZP -> stack
 *   [6] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct Pair { unsigned int lo, hi; };

/* in stack.c (stack convention) */
unsigned int s_mix(unsigned char a, unsigned int b, unsigned char c);
unsigned long s_long(unsigned long v, unsigned int k);
struct Pair s_pair(const unsigned int *p);
unsigned int s_back(unsigned int n);
unsigned int s_step(unsigned int n);
float s_scale(float f, unsigned char k);

/* called from stack.c */
unsigned int z_twice(unsigned int v) { return v * 2; }
unsigned long z_add(unsigned long a, unsigned char b) { return a + b; }
unsigned int z_chain(unsigned int n) { return s_step(n) + n; }

int main(void) {
    unsigned char i;
    for (i = 0; i < 7; i++) OUT[i] = 0;
    OUT[0] = (s_mix(3, 1000, 7) == 3 * 1000 + 7) ? 1 : 2;              /* 3007 */
    OUT[1] = (s_long(100000UL, 3) == 300003UL) ? 1 : 2;
    {
        static const unsigned int v[2] = { 0x1234, 0x5678 };
        struct Pair p = s_pair(v);
        OUT[2] = (p.lo == 0x5678 && p.hi == 0x1234) ? 1 : 2;
    }
    OUT[3] = (s_back(21) == 21 * 2 + 70000UL + 5 - 65536UL + 1) ? 1 : 2;  /* see stack.c */
    {
        unsigned int keep = z_twice(50);
        unsigned int c = z_chain(4);
        OUT[4] = (c == 13 && keep == 100) ? 1 : 2;   /* (4 * 2 + 1) + 4 */
    }
    OUT[5] = (s_scale(1.5f, 4) == 6.5f) ? 1 : 2;
    OUT[6] = 0xAA;
    return 0;
}
