' test_basic45_link_c000_xemu.bas -- BASIC calling C with $C000-$CFFF as
' the C code's RAM (basic45 --link; #1090)
'
' Results POKEd at $C0C0 (1 = pass):
'   [0] SYS {bump_hi}: the ROM mapped out and the stack at $Cxxx in C,
'       the variable at $C200 bumped ($40 -> $41)
'   [1] back in BASIC: the ROM at $C000 mapped in ($D030 bit 5) and the
'       NMI vector as before the SYS
'   [2] a disk file written and read back (the KERNAL's DOS code, in the
'       ROM at $C000)
'   [3] SYS {bump_hi} again: $42, kept
'   [4] PEEK in BANK 0 reads the C variable at $C200 (RAM): $42
'   [5] $AA sentinel
start: nv = peek(792) + 256 * peek(793)
  sys {hi_at} : rreg a
  sys {bump_hi} : rreg b
  if a = 1 and b = 65 then poke 49344, 1
  if (peek(53296) and 32) = 32 and peek(792) + 256 * peek(793) = nv then poke 49345, 1
  dopen#1, "c000test", w
  print#1, "HELLO"
  dclose
  dopen#1, "c000test"
  input#1, a$
  dclose
  if a$ = "HELLO" then poke 49346, 1
  sys {bump_hi} : rreg b
  if b = 66 then poke 49347, 1
  bank 0 : v = peek({hival}) : bank 128
  if v = 66 then poke 49348, 1
  poke 49349, 170
  end
