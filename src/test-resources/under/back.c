/* back.c — resident code the far function calls (and bulk that may not
 * go under the window, so the program reaches it) */
#include "under.h"

unsigned int back(unsigned int x) { return x * 2; }

__naked void b_pad(void) { __asm__(".res 6000"); }
