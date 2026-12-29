; mathu.inc — the math unit as the library's assembly uses it: the MEGA65's
; multiplier and divider ($D768-$D77F), or on the C64 (ca45 --target=c64
; defines __C64__) a block of RAM of the same layout with the work done in
; software (lib/c64/mathu.s45)
;
;   MU_FRAC  the quotient's fraction (32 bits)  $D768
;   MU_Q     the quotient (32 bits)             $D76C
;   MU_A     the dividend / multiplicand        $D770
;   MU_B     the divisor / multiplier           $D774
;   MU_P     the product (64 bits)              $D778
;   MU_BUSY  bit 7: the divider is busy         $D70F
;
; The MEGA65's product follows its inputs and a write to MU_A or MU_B
; starts a division. The C64's computes on demand: MU_MUL before the
; product is read, MU_DIV (MU_A / MU_B: the quotient and its fraction) or
; MU_DIVI (the quotient only) before the quotient is (its MU_BUSY is 0).
; Both keep A, X, Y and the flags; on the MEGA65 they are nothing.
#ifdef __C64__
.extern __mu
.extern __mu_mul
.extern __mu_div
.extern __mu_divi
#define MU_FRAC __mu
#define MU_Q __mu+4
#define MU_A __mu+8
#define MU_B __mu+12
#define MU_P __mu+16
#define MU_BUSY __mu+24
#define MU_MUL jsr __mu_mul
#define MU_DIV jsr __mu_div
#define MU_DIVI jsr __mu_divi
#else
MU_FRAC = $D768
MU_Q    = $D76C
MU_A    = $D770
MU_B    = $D774
MU_P    = $D778
MU_BUSY = $D70F
#define MU_MUL
#define MU_DIV
#define MU_DIVI
#endif
