; libtemp.inc — the library's temporary base-page bytes (5: LIBTEMP to
; LIBTEMP+4): $F6-$FA on the MEGA65; $88-$8C on the C64 (ca45 --target=c64
; defines __C64__), where $F5-$FA are the KERNAL's (its interrupt rewrites
; the keyboard table pointer at $F5/$F6) (Target.hpp's libTemp)
#ifdef __C64__
LIBTEMP = $88
#else
LIBTEMP = $F6
#endif
