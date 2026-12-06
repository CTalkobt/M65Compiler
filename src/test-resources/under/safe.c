/* safe.c — code only main calls: ln45 places it under the mapped overlays'
 * window (#944), the program being too large to end below it */
#include "under.h"

unsigned int s_chain(unsigned int n) {
    unsigned int r = 0, i;
    for (i = 0; i < n; i++) r = r * 3 + i + 1;
    return r;
}

/* runs under the window and calls into the overlay: the return comes back
 * here, so ovl.s45 must map the window back to bank 0 first */
unsigned int w_call(unsigned int x) {
    unsigned int a = farf(x);
    return a * 3 + s_chain(2);
}

/* (bulk: the file's code larger than the 8 KB window; never called) */
__naked void s_pad(void) { __asm__(".res 9000"); }
