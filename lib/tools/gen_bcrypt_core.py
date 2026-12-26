#!/usr/bin/env python3
# gen_bcrypt_core.py — writes lib/stdlib_asm/bcrypt_core.s45 (#941) to stdout:
#   python3 lib/tools/gen_bcrypt_core.py > lib/stdlib_asm/bcrypt_core.s45

# Blowfish's P and S: the hex digits of pi's fraction (18 + 1024 words)
def arctan_inv(x, one):
    s = t = one // x; x2 = x * x; n = 1; sign = -1
    while t:
        t //= x2; n += 2; s += sign * (t // n); sign = -sign
    return s
BITS = (18 + 1024) * 32 + 64
one = 1 << BITS
pi = 4 * (4 * arctan_inv(5, one) - arctan_inv(239, one))
frac = pi - (3 << BITS)
words = []
for i in range(18 + 1024):
    frac <<= 32
    words.append(frac >> BITS); frac &= one - 1
P, S = words[:18], [words[18 + 256 * k: 18 + 256 * (k + 1)] for k in range(4)]
assert P[0] == 0x243F6A88 and S[0][0] == 0xD1310BA6 and S[3][255] == 0x3AC372E6, (hex(P[0]), hex(S[3][255]))


o = []
def e(s=''): o.append(s)

def table(name, vals):
    e(f'{name}:')
    for i in range(0, len(vals), 16):
        e('    .byte ' + ', '.join(f'${v:02X}' for v in vals[i:i + 16]))

e('''; SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception
; bcrypt_core.s45 — bcrypt's hash for <crypto.h>'s bcrypt_pbkdf (#941):
;
;   unsigned char __bf_hash(const unsigned char sha2pass[64],
;             const unsigned char sha2salt[64], unsigned char out[32])
;                                   0, or 1: no far memory for pi's copy
;
; as OpenBSD's bcrypt_hash: Blowfish's state from pi, expandstate(salt,
; pass), 64 times expand0state(salt) and expand0state(pass), then the 32
; bytes "OxychromaticBlowfishSwatDynamite" encrypted 64 times (ECB), its
; eight words written little-endian. About 67,500 Blowfish encryptions,
; 6.1 s on a MEGA65: most of the time a key takes to read (bcrypt_pbkdf:
; 2 x rounds hashes for an SSH key).
;
; The state (P: 18 words, S: 4 x 256) is kept as byte planes, plane j the
; words' byte j (the low first), so that F's four S-box reads are indexed
; loads; two rounds a pass (16 unrolled measured no faster, 650 bytes
; more). The planes start as pi's fractional hex digits (data). At the
; first call they are copied to far memory (far_malloc: 4,168 bytes in
; bank 5, else 4), and copied back by DMA after each hash: the state is
; pi's again between calls, and the key material is gone.
;
; Written by lib/tools/gen_bcrypt_core.py (pi's digits computed there).

; no calls through pointers here (ln45's call graph)
.weak cc45.icallinfo
cc45.icallinfo = 1

.global ___bf_hash
.extern _far_malloc, ___dma_copy_far

; zero page: L $10-$13, R $14-$17 (the low byte first), F's sum $18-$1B,
; the key's pointer $1C/$1D, the data's $1E/$1F
XL = $10
XR = $14
T = $18
KP = $1C
DP = $1E
''')

SIZE = 18 * 4 + 1024 * 4
e('.segment "data"')
e('; the state: P\'s planes, then S[0]\'s ... S[3]\'s; pi\'s digits at the start')
e('__bf_st:')
for j in range(4):
    table(f'__bf_p{j}', [(w >> (8 * j)) & 255 for w in P])
for k in range(4):
    for j in range(4):
        table(f'__bf_s{k}{j}', [(w >> (8 * j)) & 255 for w in S[k]])
e(f'BFSIZE = {SIZE}')
cd = b'OxychromaticBlowfishSwatDynamite'
e('; "OxychromaticBlowfishSwatDynamite" as eight big-endian words, the low byte first')
cdl = []
for w in range(8):
    cdl += list(reversed(cd[4 * w:4 * w + 4]))
table('CDATA', cdl)
e('''
.segment "bss"
FP:         .res 3          ; the far copy (bank, low, high): 0 until made
PASS:       .res 2
SALT:       .res 2
OUTP:       .res 2
DOFF:       .res 1          ; the data's offset (expandstate), 0-63
HASDATA:    .res 1
IDX:        .res 1
CNT:        .res 1
CD:         .res 32         ; the 32 bytes encrypted at the end
OL:         .res 4          ; an encryption's result: L
OR:         .res 4          ; R

.segment "code"
''')

# --- the encryption
e('''; Blowfish's encryption of L (XL) and R (XR) in place, with the state:
; two rounds a pass, P[i]'s xor before each
proc __bf_enc
    .zp_uses $10, $11, $12, $13, $14, $15, $16, $17
    .zp_clobbers $10, $11, $12, $13, $14, $15, $16, $17, $18, $19, $1A, $1B
    .reg_clobbers A, X, Y, Z
    .flag_clobbers C, N, Z, V
    ldz #0
@pass:''')
for a, b in (('XL', 'XR'), ('XR', 'XL')):
    e(f'    ; {a} ^= P[i], {b} ^= F({a})')
    e('    tza')
    e('    tay')
    for j in range(4):
        e(f'    lda {a}+{j}')
        e(f'    eor __bf_p{j},y')
        e(f'    sta {a}+{j}')
    e('    inz')
    e(f'    ldx {a}+3')
    e(f'    ldy {a}+2')
    e('    clc')
    for j in range(4):
        e(f'    lda __bf_s0{j},x')
        e(f'    adc __bf_s1{j},y')
        e(f'    sta T+{j}')
    e(f'    ldx {a}+1')
    e(f'    ldy {a}+0')
    e('    clc')
    for j in range(4):
        e(f'    lda T+{j}')
        e(f'    eor __bf_s2{j},x')
        e(f'    adc __bf_s3{j},y')
        e(f'    eor {b}+{j}')
        e(f'    sta {b}+{j}')
e('    cpz #16')
e('    beq @last')
e('    jmp @pass')
e('@last:                      ; the halves swapped: L ^ P[16], R ^ P[17]')
for j in range(4):
    e(f'    lda XR+{j}')
    e(f'    eor __bf_p{j}+17')
    e('    tax')
    e(f'    lda XL+{j}')
    e(f'    eor __bf_p{j}+16')
    e(f'    sta XR+{j}')
    e(f'    stx XL+{j}')
e('''    ldq XL                  ; the result for the callers (OL, OR)
    stq OL
    ldq XR
    stq OR
    rts
endproc
''')

e('''; P ^= the key's stream: P[i] ^= the big-endian word at (KP) + 4i mod 64
proc __bf_keyxor
    .zp_uses $1C, $1D
    .reg_clobbers A, X, Y
    .flag_clobbers C, N, Z, V
    ldx #0
    ldy #3
@word:''')
for j in range(4):
    e('    lda (KP),y')
    e(f'    eor __bf_p{j},x')
    e(f'    sta __bf_p{j},x')
    if j < 3:
        e('    dey')
e('''    tya                     ; (Y: 4i) + 7, mod 64
    clc
    adc #7
    and #63
    tay
    inx
    cpx #18
    bne @word
    rts
endproc

; with data (expandstate): L and R ^= its next two big-endian words
proc __bf_mix
    .zp_uses $10, $11, $12, $13, $14, $15, $16, $17, $1E, $1F
    .reg_clobbers A, X, Y
    .flag_clobbers C, N, Z, V
    lda HASDATA
    beq @rts
    ldy DOFF
    ldx #3
@l:
    lda (DP),y
    eor XL,x
    sta XL,x
    iny
    dex
    bpl @l
    ldx #3
@r:
    lda (DP),y
    eor XR,x
    sta XR,x
    iny
    dex
    bpl @r
    tya
    and #63
    sta DOFF
@rts:
    rts
endproc
''')

# expand: KP the key, DP / HASDATA the data
e('''; expandstate (HASDATA) or expand0state: the key at (KP), the data at (DP)
proc __bf_expand
    .zp_uses $1C, $1D, $1E, $1F
    .zp_clobbers $10, $11, $12, $13, $14, $15, $16, $17, $18, $19, $1A, $1B
    .reg_clobbers A, X, Y, Z
    .flag_clobbers C, N, Z, V
    jsr __bf_keyxor
    lda #0
    sta DOFF
    ldx #7
@zero:
    sta XL,x
    dex
    bpl @zero
    sta IDX
@p:
    jsr __bf_mix
    jsr __bf_enc
    ldx IDX''')
for j in range(4):
    e(f'    lda OL+{j}')
    e(f'    sta __bf_p{j},x')
    e(f'    lda OR+{j}')
    e(f'    sta __bf_p{j}+1,x')
e('''    inx
    inx
    stx IDX
    cpx #18
    bne @p
    lda #0
    sta IDX''')
for k in range(4):
    e(f'@s{k}:')
    e('    jsr __bf_mix')
    e('    jsr __bf_enc')
    e('    ldx IDX')
    for j in range(4):
        e(f'    lda OL+{j}')
        e(f'    sta __bf_s{k}{j},x')
        e(f'    lda OR+{j}')
        e(f'    sta __bf_s{k}{j}+1,x')
    e('    inx')
    e('    inx')
    e('    stx IDX')
    e(f'    bne @s{k}')
e('''    rts
endproc

; DMA's addresses for the far copy: C clear, from the state to it ($10-$13
; the copy's linear address, $14-$17 the state's); C set, back
proc __bf_addrs
    .zp_clobbers $10, $11, $12, $13, $14, $15, $16, $17, $18, $19
    .reg_clobbers A, X, Y, Z
    .flag_clobbers C, N, Z
    php
    lda FP+1
    sta $10
    lda FP+2
    sta $11
    lda FP
    sta $12
    lda #0
    sta $13
    sta $16
    sta $17
    lda #<__bf_st
    sta $14
    lda #>__bf_st
    sta $15
    lda #<BFSIZE
    sta $18
    lda #>BFSIZE
    sta $19
    plp
    bcc @rts
    ldq $10                 ; back: the addresses swapped
    stq $1C
    ldq $14
    stq $10
    ldq $1C
    stq $14
@rts:
    rts
endproc

; the far copy made (once) from bank A; Z clear when it was given
proc __bf_alloc
    .zp_clobbers $10, $11, $12, $13, $14, $15, $16, $17, $18, $19
    .reg_clobbers A, X, Y, Z
    .flag_clobbers C, N, Z, V
    sta $14
    lda #0
    sta $15
    lda #<FP
    sta $10
    lda #>FP
    sta $11
    lda #<BFSIZE
    sta $12
    lda #>BFSIZE
    sta $13
    jsr _far_malloc
    lda FP
    ora FP+1
    ora FP+2
    rts
endproc

; sha2pass $10, sha2salt $12, out $14
proc ___bf_hash
    .zp_uses $10, $11, $12, $13, $14, $15
    .zp_clobbers $10, $11, $12, $13, $14, $15, $16, $17, $18, $19, $1A, $1B, $1C, $1D, $1E, $1F
    .reg_clobbers A, X, Y, Z
    .flag_clobbers C, N, Z, V
    lda $10
    sta PASS
    lda $11
    sta PASS+1
    lda $12
    sta SALT
    lda $13
    sta SALT+1
    lda $14
    sta OUTP
    lda $15
    sta OUTP+1
    lda FP                  ; the far copy of pi's state
    ora FP+1
    ora FP+2
    bne @have
    lda #5
    jsr __bf_alloc
    bne @made
    lda #4
    jsr __bf_alloc
    bne @made
    lda #1
    rts
@made:
    clc                     ; the state to it
    jsr __bf_addrs
    jsr ___dma_copy_far
@have:
    ; expandstate(salt, pass)
    jsr __bf_kpass
    lda SALT
    sta DP
    lda SALT+1
    sta DP+1
    lda #1
    sta HASDATA
    jsr __bf_expand
    lda #0
    sta HASDATA
    lda #64
    sta CNT
@rounds:
    lda SALT
    sta KP
    lda SALT+1
    sta KP+1
    jsr __bf_expand
    jsr __bf_kpass
    jsr __bf_expand
    dec CNT
    bne @rounds
    ldx #31
@cd:
    lda CDATA,x
    sta CD,x
    dex
    bpl @cd
    lda #64
    sta CNT
@ecb:
    ldx #0
@blk:
    stx IDX
    txa
    tay
    ldx #0
@ld:
    lda CD,y
    sta XL,x
    iny
    inx
    cpx #8
    bne @ld
    jsr __bf_enc
    ldy IDX
    ldx #0
@st:
    lda OL,x                ; (OR follows OL)
    sta CD,y
    iny
    inx
    cpx #8
    bne @st
    tya
    tax
    cpx #32
    bne @blk
    dec CNT
    bne @ecb
    lda OUTP
    sta KP
    lda OUTP+1
    sta KP+1
    ldy #31
@out:
    lda CD,y
    sta (KP),y
    lda #0
    sta CD,y
    dey
    bpl @out
    ldx #7
@clr:
    sta XL,x
    sta T,x
    dex
    bpl @clr
    sec                     ; pi's state back
    jsr __bf_addrs
    jsr ___dma_copy_far
    lda #0
    rts
    .func_flags zp_call
endproc

proc __bf_kpass
    .reg_clobbers A
    .flag_clobbers N, Z
    lda PASS
    sta KP
    lda PASS+1
    sta KP+1
    rts
endproc''')
print('\n'.join(o))
