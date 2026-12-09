/* lto_split/pta_main.c — *p of `extern T (*p)[M]` is the array p points
 * to, not a T read through p: it was the array's first character taken as
 * an address (#1095, GCC's strlen-6 split one function per file).
 * Results at $C0C0: [0] *pca, *pva, pca[1], (*pva)[1]  [1] $AA sentinel */
#include <string.h>
#define OUT ((volatile unsigned char *)0xC0C0)
extern const char (*pca)[3];
extern char (*pva)[4];
int main(void) {
    const char *s = *pca;
    char *v = *pva;
    OUT[0] = strlen(s) == 2 && strlen(v) == 2 && pca[1][0] == 'x' && (*pva)[1] == 'e' && sizeof *pva == 4;
    OUT[1] = 0xAA;
    return 0;
}
