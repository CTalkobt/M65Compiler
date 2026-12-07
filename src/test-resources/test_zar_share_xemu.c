/* test_zar_share_xemu.c — a static-allocation function's base-page block
 * (.zar, #65): its named locals never live together share bytes
 *
 * Each function makes calls (zar_ext, never inlined)
 * and keeps pointers / counters across them, so cc45 puts them in its block.
 *   [0] two phases: p then q (pointers), each in its own loop: they share
 *   [1] a local live around a loop beside one only inside it: they must not
 *       share (the loop's back edge keeps the outer one live)
 *   [2] a long in one phase, two ints in the next
 *   [3] a value computed straight into a shared local's bytes (a store
 *       target) while the other local is still needed until just before
 *   [4] calls two deep: the callee's block shared too, the caller's values
 *       kept across the call
 *   [5] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

volatile unsigned char sink;
__attribute__((noinline)) void zar_ext(unsigned char x) { sink = x; }   /* (kept a call) */

unsigned char buf[32];
unsigned char *gp;

unsigned int phases(unsigned char n) {
    unsigned char *p = gp, *q;
    unsigned int a = 0, b;
    unsigned char i;
    for (i = 0; i < n; i++) { a += p[i]; zar_ext(p[i]); }
    q = gp + 8;
    b = a;
    for (i = 0; i < n; i++) { b += q[i]; zar_ext(q[i]); }
    return b;
}

unsigned int around(unsigned char n) {
    unsigned char *outer = gp;   /* live around the whole loop */
    unsigned int total = 0;
    unsigned char i;
    for (i = 0; i < n; i++) {
        unsigned char *inner = gp + 16 + i;   /* only inside the body */
        zar_ext(*inner);
        total += *inner + outer[i];
        zar_ext(outer[i]);
    }
    return total;
}

unsigned long widths(unsigned char n) {
    unsigned long big = 0;
    unsigned char *p = gp;
    unsigned char i;
    unsigned int x, y;
    for (i = 0; i < n; i++) { big += (unsigned long)p[i] << 16; zar_ext(p[i]); }
    x = (unsigned int)(big >> 16);
    zar_ext((unsigned char)x);
    y = x * 3;
    zar_ext((unsigned char)y);
    return (unsigned long)x + y;
}

unsigned int stored(unsigned char n) {
    unsigned char *p = gp + 4;
    unsigned char *q;
    unsigned int s = 0;
    unsigned char i;
    for (i = 0; i < n; i++) { s += p[i]; zar_ext(p[i]); }
    q = p + n;          /* computed from p into q's home: p's last use */
    for (i = 0; i < n; i++) { s += q[i]; zar_ext(q[i]); }
    return s;
}

unsigned int deep2(unsigned char k) {
    unsigned char *a = gp + k, *b;
    unsigned int r = 0;
    unsigned char i;
    for (i = 0; i < 3; i++) { r += a[i]; zar_ext(a[i]); }
    b = gp + k + 3;
    for (i = 0; i < 3; i++) { r += b[i]; zar_ext(b[i]); }
    return r;
}

unsigned int deep1(void) {
    unsigned char *p = gp;
    unsigned int t = 0, u;
    unsigned char j;
    for (j = 0; j < 2; j++) { t += deep2(j) + p[j]; zar_ext(p[j]); }
    u = t;
    for (j = 0; j < 2; j++) { u += deep2(j + 4); zar_ext(j); }
    return u;
}

int main(void) {
    unsigned char k;
    for (k = 0; k < 6; k++) OUT[k] = 0;
    for (k = 0; k < 32; k++) buf[k] = k;
    gp = buf;
    /* 0+1+2+3 then 8+9+10+11 */
    OUT[0] = phases(4) == 6 + 38 ? 1 : 2;
    /* sum of buf[16+i] + buf[i], i < 5: (16+17+18+19+20) + (0+1+2+3+4) */
    OUT[1] = around(5) == 90 + 10 ? 1 : 2;
    /* big = (0+1+2) << 16, x = 3, y = 9 */
    OUT[2] = widths(3) == 3 + 9 ? 1 : 2;
    /* p = buf+4: 4+5+6, then q = buf+7: 7+8+9 */
    OUT[3] = stored(3) == 15 + 24 ? 1 : 2;
    /* deep2(k) = buf[k..k+5] summed = 6k + 15;
       t = deep2(0) + 0 + deep2(1) + 1 = 15 + 21 + 1 = 37;
       u = 37 + deep2(4) + deep2(5) = 37 + 39 + 45 = 121 */
    OUT[4] = deep1() == 121 ? 1 : 2;
    OUT[5] = 0xAA;
    return 0;
}
