/* test_exit_ptr.c — exit(n) through a function pointer gives n at $FD/$FE
 * (#1335: in the stack convention the pointer held the ZP-convention exit's
 * own address, skipping ln45's stack-to-ZP thunk, and the argument was lost;
 * GCC torture test pr54937's pattern) */
#include <stdlib.h>

void (*volatile terminate_me)(int);

__attribute__((noinline)) static void t(int c) {
    int i;
    for (i = 0; i < c; i++)
        if (i) terminate_me(0x2A);
}

int main(void) {
    terminate_me = exit;
    t(100);
    return 1;
}
