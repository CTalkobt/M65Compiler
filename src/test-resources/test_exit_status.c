/* test_exit_status.c — exit(n) with no atexit handler gives n at $FD/$FE
 * (#1329: exit's atexit call, dropped by the linker when no handler was
 * registered, took the load of the status with it: __exit got what A/X held) */
#include <stdlib.h>

__attribute__((noinline)) static int nonzero(int v) { return v != 0; }

int main(void) {
    if (nonzero(1)) exit(0x012B);
    return 0;
}
