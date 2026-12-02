/* fix_clock.h — clock() as #863 fixes it, for the hardware tests (-DFIX_CLOCK)
 * until the library's is fixed: the library's negated the KERNAL's frame
 * counter with NEGQ, which the 45GS02 does not have ($42 $42 $42 negates A
 * alone), so clock() stepped back 255 frames whenever the counter's low byte
 * was 0. Defined here, the program's clock() takes the library's place. */
#pragma once
#ifdef FIX_CLOCK
/* clock() as #863 fixes it (the library's negated the counter with NEGQ,
 * which the 45GS02 does not have: A alone was negated, and clock() stepped
 * back 255 frames now and then): 2^24 minus the counter, complemented + 1 */
asm("    .global _clock\n"
    "proc _clock\n"
    "    .reg_clobbers A, X, Y, Z\n"
    "    .flag_clobbers C, N, Z, V\n"
    "@read:\n"
    "    lda $110C\n"
    "    ldx $110D\n"
    "    ldy $110E\n"
    "    cmp $110C\n"
    "    bne @read\n"
    "    cpx $110D\n"
    "    bne @read\n"
    "    cpy $110E\n"
    "    bne @read\n"
    "    eor #$FF\n"
    "    clc\n"
    "    adc #1\n"
    "    pha\n"
    "    txa\n"
    "    eor #$FF\n"
    "    adc #0\n"
    "    tax\n"
    "    tya\n"
    "    eor #$FF\n"
    "    adc #0\n"
    "    tay\n"
    "    pla\n"
    "    ldz #0\n"
    "    rts\n"
    "    .func_flags zp_call\n"
    "endproc\n");
#endif
