/* test_exit_ptr_fastcall.c — a __fastcall__ pointer is called in the ZP
 * convention in both conventions, and a ZP function's address goes in it as
 * it is: exit(n) through one gives n at $FD/$FE (#1335) */
#include <stdlib.h>

typedef __fastcall__ void (*zp_exit_fn)(int);

__fastcall__ void (*volatile direct)(int);
zp_exit_fn volatile through_typedef;

__attribute__((noinline)) static void call_it(__fastcall__ void (*f)(int), int status) {
    f(status);
}

int main(void) {
    direct = exit;
    through_typedef = exit;
    if (direct != through_typedef) return 2;
    call_it(through_typedef, 0x0144);
    return 1;
}
