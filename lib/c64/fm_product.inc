; fm_product.inc — the operands of fm_loop.inc's product
__fm_p = $08                ; the product, LSB first (8 bytes: the library's scratch)
__fm_a = $88                ; the multiplicand, LSB first (LIBTEMP, 4 bytes)
__fm_m3 = $8C               ; the multiplier's top byte (LIBTEMP+4)
.extern __fm_m              ; its low bytes, LSB first (3 bytes: float_rom.s45's)
