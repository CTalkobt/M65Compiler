/* test_hyppo_xemu.c — <hyppo.h>'s hypervisor DOS calls (#1245): the
 * registers reach the trap and its results come back
 *
 * Results at $C0C0 (01 = pass):
 *   [0] hyppo_os_version() and hyppo_dos_version(): not 0, not $FFFF
 *   [1] a function the hypervisor does not have ($4E): carry clear, A $FF
 *   [2] hyppo_select_drive(hyppo_current_drive()) succeeds, and the default
 *       drive is the current one after
 *   [3] a name set (hyppo_setname, X/Y its address) and a load of a file
 *       that is not there: fails, and hyppo_error() is not 0
 *   [4] the trap in hand-written assembly: selectdrive with X = 0 loaded
 *       just before it, X written again after it (ca45 kept the first load,
 *       #1245), then drive 0 current; the drive selected before restored
 *   [5] $AA sentinel
 */
#include <hyppo.h>
#define OUT ((volatile unsigned char *)0xC0C0)

char missing[] = "NOSUCHFILE.PRG";   /* ASCII */
volatile unsigned char drv;

/* selectdrive from assembly: X ($00, the drive) is loaded just before
 * the trap and X written again after it; ca45 used to take the first load
 * as dead and drop it, and the trap got X's $FF from before (#1245) */
unsigned char scratch;
asm(
    "    .global _asm_select0\n"
    "_asm_select0:\n"
    "    ldx #$ff\n"
    "    stx _scratch\n"
    "    ldx #$00\n"
    "    lda #$06\n"
    "    sta $d640\n"
    "    clv\n"
    "    ldx #1\n"
    "    lda #0\n"
    "    rol a\n"
    "    rts\n");
extern unsigned char asm_select0(void);

int main(void) {
    unsigned int os = hyppo_os_version(), dos = hyppo_dos_version();
    unsigned char a;
    OUT[0] = os != 0 && os != 0xFFFF && dos != 0 && dos != 0xFFFF;
    OUT[1] = __jsr_raw(__hyppo_trap, .A = 0x4E, .A -> a).Carry == 0 && a == 0xFF;
    drv = hyppo_current_drive();
    OUT[2] = hyppo_select_drive(drv) && hyppo_current_drive() == drv;
    OUT[3] = hyppo_setname(missing) && !hyppo_loadfile(0x40000UL) && hyppo_error() != 0;
    OUT[4] = asm_select0() == 1 && hyppo_current_drive() == 0 && hyppo_select_drive(drv);
    OUT[5] = 0xAA;
    return 0;
}
