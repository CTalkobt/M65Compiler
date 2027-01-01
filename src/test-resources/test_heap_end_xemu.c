/* test_heap_end_xemu.c — the heap's end, and malloc's split (#1393)
 *
 * A 1000-byte-element vector pushed until realloc fails, after 12 KB of BSS.
 * On the C64 the heap ran to $C000 (over BASIC's ROM and the software stack),
 * where a 32000-byte block "fitted"; and malloc's split wrote $02 (the C64's
 * Z register: a caller's local) and $0B.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the pushes stop with NULL, below 32 elements
 *   [1] every element pushed reads back what was written to it
 *   [2] a local kept across mallocs that split blocks
 *   [3] a block of 100 after the vector's freed
 *   [4] $AA sentinel
 */
#include <vector.h>
#include <stdlib.h>
#define OUT ((volatile unsigned char *)0xC0C0)

static volatile unsigned char pad[12001];

__attribute__((noinline)) unsigned char splits(unsigned char k) {
    unsigned char a = k, b = (unsigned char)(k + 1), c = (unsigned char)(k + 2);
    void *p1 = malloc(10), *p2 = malloc(30), *p3 = malloc(50);
    unsigned char ok = p1 && p2 && p3;
    free(p2);
    p2 = malloc(6);    /* a split of the freed 30 */
    ok = ok && p2 && a == k && b == (unsigned char)(k + 1) && c == (unsigned char)(k + 2);
    free(p1); free(p2); free(p3);
    return ok;
}

int main(void) {
    vec_t v;
    unsigned int n = 0, i;
    unsigned char *p, ok;
    for (i = 0; i < 5; i++) OUT[i] = 0;
    pad[0] = 1;
    vec_init(&v, 1000);
    while ((p = vec_push(&v, NULL)) != NULL && n < 64) { p[0] = (unsigned char)n; p[999] = (unsigned char)~n; n++; }
    OUT[0] = p == NULL && n > 0 && n < 32;
    ok = 1;
    for (i = 0; i < n; i++) {
        unsigned char *e = vec_at(&v, i);
        if (e == NULL || e[0] != (unsigned char)i || e[999] != (unsigned char)~i) ok = 0;
    }
    OUT[1] = ok;
    vec_free(&v);
    OUT[2] = splits(0x40) && splits(0x90);
    p = malloc(100);
    OUT[3] = p != NULL;
    free(p);
    OUT[4] = 0xAA;
    return 0;
}
