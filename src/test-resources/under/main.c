/* main.c — resident code under the mapped overlays' window (#944).
 *
 * The program (about 18 KB: safe.c's and back.c's bulk) reaches the window
 * __far functions are mapped into ($6000-$7FFF here). ln45 puts there code
 * that never runs while an overlay is mapped (safe.c's: only main calls
 * it) and keeps out of it what the far code calls (back.c). Checks, at
 * $C0C0 (01 each, $AA after):
 *   1  code under the window runs (s_chain(3) = 18)
 *   2  a far call from main, calling back resident code (farf(5) = 11)
 *   3  a far call from code under the window returns into it (w_call(7) = 50)
 *   4  code under the window runs again after the overlay ran (s_chain(4) = 58)
 *   5  a second far call from main after that (farf(20) = 41)
 * The test script checks in the map that w_call is in the window and back
 * is not.
 */
#include "under.h"

int main(void) {
    volatile unsigned char *res = (volatile unsigned char *)0xC0C0;
    res[0] = s_chain(3) == 18;
    res[1] = farf(5) == 11;
    res[2] = w_call(7) == 50;
    res[3] = s_chain(4) == 58;
    res[4] = farf(20) == 41;
    res[5] = 0xAA;
    return 0;
}
