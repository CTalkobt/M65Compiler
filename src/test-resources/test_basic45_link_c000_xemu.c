/* test_basic45_link_c000_xemu.c — C functions with data at $C000-$CFFF,
 * called from BASIC (test_basic45_link_c000_xemu.bas, built with basic45
 * --link this file; #1090).
 *
 * crt0 maps the ROM at $C000-$CFFF out for the C code on every SYS, and
 * __basic_call maps it in again on each return to BASIC, so BASIC's disk
 * commands (in that ROM) work between the calls.
 */
#include <mega65.h>

/* the stack's share $CC00-$CFFF (#pragma cc45 stack_size applies to the
 * file with main, and a --link file has none) */
asm(".global __stack_size\n__stack_size = $400");
#pragma section("hidata", 0xC200)

__section("hidata") unsigned char hival = 0x40;   /* (initial value at $C200) */

/* the high byte of the stack pointer: in $C000-$CFFF */
unsigned char stkh;

/* hival + 1, kept; 0 when the ROM is still mapped in or the stack is not up
 * there */
unsigned char bump_hi(void) {
    asm("tsy\n sty _stkh");
    if (VREG_CTRL_A & 0x20) return 0;
    if (stkh < 0xC0 || stkh > 0xCF) return 0;
    return ++hival;
}

/* the address of hival: 1 when it is $C200 */
unsigned char hi_at(void) {
    return (unsigned int)&hival == 0xC200;
}
