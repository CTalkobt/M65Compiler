/* test_cmp16_hi_xemu.c: ca45's 16-bit compare with the high byte in A
   first (cmp NH / bne / lda M / cmp N / bcc, #1407): loops whose test
   follows the step that stored the high byte, high bytes equal and not,
   unsigned. Each result against a count worked out another way. */
#include <stdint.h>
#define OUT ((volatile uint8_t *)0xC0C0)

__attribute__((noinline)) unsigned steps(unsigned k, unsigned step, unsigned n) {
    unsigned c = 0;
    while (k < n) { c++; k += step; }
    return c;
}
__attribute__((noinline)) unsigned marks(unsigned char *f, unsigned n, unsigned p) {
    unsigned k = p, c = 0;
    while (k < n) { f[k & 63] ^= 1; k += p; c++; }
    return c;
}
static unsigned expect(unsigned k, unsigned step, unsigned n) {
    unsigned c = 0;
    if (k >= n) return 0;
    c = (n - k + step - 1) / step;   /* (no wrap in the cases below) */
    return c;
}
unsigned char fl[64];
int main(void) {
    static const unsigned cs[][3] = {
        {0, 1, 300}, {0, 3, 8191}, {250, 1, 260}, {255, 1, 256}, {256, 1, 256}, {0, 256, 1024},
        {1, 255, 1023}, {0x1F00, 0x10, 0x1FFF}, {0x1FF0, 1, 0x2001}, {5, 7, 5}, {6, 7, 5}, {0, 0x1234, 0x9000}};
    uint8_t ok0 = 1, ok1 = 1;
    unsigned i;
    for (i = 0; i < sizeof cs / sizeof cs[0]; i++)
        if (steps(cs[i][0], cs[i][1], cs[i][2]) != expect(cs[i][0], cs[i][1], cs[i][2])) ok0 = 0;
    if (marks(fl, 8191, 3) != 2730 || marks(fl, 300, 256) != 1 || marks(fl, 512, 256) != 1 || marks(fl, 513, 256) != 2) ok1 = 0;
    OUT[0] = ok0; OUT[1] = ok1; OUT[2] = 0xAA;
    return 0;
}
