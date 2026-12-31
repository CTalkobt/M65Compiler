/* test_exit_ptr_data.c — exit(n) through a pointer a static initializer set
 * (the address relocated in the data) gives n at $FD/$FE (#1335) */
#include <stdlib.h>

void (*volatile initial)(int) = exit;

int main(void) {
    initial(0x0133);
    return 1;
}
