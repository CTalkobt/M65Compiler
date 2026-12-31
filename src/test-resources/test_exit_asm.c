/* test_exit_asm.c — exit() takes its status from $10/$11 (the ZP convention's
 * first argument), not from what A/X happen to hold (#1329: with no atexit
 * handler the linker dropped exit's handlers' call and the load of $10/$11
 * with it, so __exit took A/X) */
#include <stdlib.h>

__asm__(".extern _exit");

int main(void) {
    __asm__("lda #$2C");
    __asm__("sta $10");
    __asm__("lda #$01");
    __asm__("sta $11");
    __asm__("lda #$66");
    __asm__("ldx #$77");
    __asm__("jsr _exit");
    return 1;
}
