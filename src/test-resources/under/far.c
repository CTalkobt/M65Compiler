/* far.c — the far function: runs in the mapped window and calls resident
 * code, which ln45 must therefore keep out of the window */
#include "under.h"

__far unsigned int farf(unsigned int x) { return back(x) + 1; }
