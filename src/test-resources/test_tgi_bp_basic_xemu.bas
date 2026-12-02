' test_tgi_bp_basic_xemu.bas -- one bitplane screen drawn by BASIC 65 and by
' C's <tgi.h> (#656; basic45 --link test_tgi_bp_basic_xemu.c)
'
' Results POKEd at $C0C0 (1 = pass):
'   [0] C opens the screen (mega65-bp320.tgi, 4 planes): BASIC's draw screen
'   [1] the interpreter's LINE, BOX, DOT in the left half, C's tgi_line,
'       tgi_bar, tgi_setpixel the same 160 pixels right: the same plane bytes
'   [2] C reads a pixel BASIC drew (tgi_getpixel)
'   [3] BASIC reads pixels C drew (PIXEL)
'   [4] C closes it: the entry gone from BASIC's screen table
'   [5] $AA sentinel
start: sys {setup} : rreg a
  if a = 0 then poke 49344, 1
  pen 0, 5 : line 8,10,99,10 : box 8,20,99,40,1 : line 30,90,30,120
  line 8,50,60,80 : dot 3,3
  pen 0, 9 : box 17,130,90,151,1
  pen 0, 14 : line 1,199,159,160
  sys {cdraw}
  sys {compare} : rreg a, x
  if a = 0 and x = 0 then poke 49345, 1
  sys {cget}, 3, 3 : rreg a
  if a = 5 then poke 49346, 1
  if pixel(163,3) = 5 and pixel(200,140) = 9 and pixel(319,160) = 14 then poke 49347, 1
  sys {finish}
  bank 0 : v = peek(7980) : bank 128
  if (v and 64) = 0 then poke 49348, 1
  poke 49349, 170
  end
