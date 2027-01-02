; fm_loop.inc — the C64's 32 x 32 -> 64-bit mantissa product, inline in
; float_rom.s45's __float_mul (#1403) and float_fast.s45's __ffast_mul (#1422)
;
; __fm_p = __fm_a * the multiplier (__fm_m, __fm_m3), a byte of the
; multiplier at a time: 8 rounds, the 4 bytes at once (a zero byte's adds
; skipped). The multiplier's bytes are shifted out; X = 0 after it.
; The operands: fm_product.inc.
    lda #0
    sta __fm_p
    sta __fm_p+1
    sta __fm_p+2
    sta __fm_p+3
    sta __fm_p+4
    sta __fm_p+5
    sta __fm_p+6
    sta __fm_p+7
    ldx #8
@r:                         ; P = 2P + the multiplier's bits * a
    asl __fm_p
    rol __fm_p+1
    rol __fm_p+2
    rol __fm_p+3
    rol __fm_p+4
    rol __fm_p+5
    rol __fm_p+6
    rol __fm_p+7
    asl __fm_m3
    bcc @n3
    clc
    lda __fm_p+3
    adc __fm_a
    sta __fm_p+3
    lda __fm_p+4
    adc __fm_a+1
    sta __fm_p+4
    lda __fm_p+5
    adc __fm_a+2
    sta __fm_p+5
    lda __fm_p+6
    adc __fm_a+3
    sta __fm_p+6
    bcc @n3
    inc __fm_p+7
@n3:
    asl __fm_m+2
    bcc @n2
    clc
    lda __fm_p+2
    adc __fm_a
    sta __fm_p+2
    lda __fm_p+3
    adc __fm_a+1
    sta __fm_p+3
    lda __fm_p+4
    adc __fm_a+2
    sta __fm_p+4
    lda __fm_p+5
    adc __fm_a+3
    sta __fm_p+5
    bcc @n2
    inc __fm_p+6
    bne @n2
    inc __fm_p+7
@n2:
    asl __fm_m+1
    bcc @n1
    clc
    lda __fm_p+1
    adc __fm_a
    sta __fm_p+1
    lda __fm_p+2
    adc __fm_a+1
    sta __fm_p+2
    lda __fm_p+3
    adc __fm_a+2
    sta __fm_p+3
    lda __fm_p+4
    adc __fm_a+3
    sta __fm_p+4
    bcc @n1
    inc __fm_p+5
    bne @n1
    inc __fm_p+6
    bne @n1
    inc __fm_p+7
@n1:
    asl __fm_m
    bcc @n0
    clc
    lda __fm_p
    adc __fm_a
    sta __fm_p
    lda __fm_p+1
    adc __fm_a+1
    sta __fm_p+1
    lda __fm_p+2
    adc __fm_a+2
    sta __fm_p+2
    lda __fm_p+3
    adc __fm_a+3
    sta __fm_p+3
    bcc @n0
    inc __fm_p+4
    bne @n0
    inc __fm_p+5
    bne @n0
    inc __fm_p+6
    bne @n0
    inc __fm_p+7
@n0:
    dex
    bne @r
