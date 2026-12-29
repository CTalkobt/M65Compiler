#!/bin/bash
# test_font45.sh — font45 (#466): the readers (hand-drawn text, BDF, PSF1,
# PSF2, a C64 charset) and writers (an 8x8 charset, <font.h>'s fonts at 1,
# 2 and 4 bpp; C, assembly, binary), against golden files and bytes worked
# out by hand; the variants, the range and the errors.
cd "$(dirname "$0")/../.." || exit 1
F=./bin/font45
T=src/test-resources/font45
D=build/test/font45
mkdir -p "$D"
passed=0; failed=0
pass() { echo "PASS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }
hexof() { xxd -p "$1" | tr -d '\n'; }

# the hand-drawn font, proportional 1 bpp: the golden file (checked by hand)
$F convert $T/tiny.txt --bpp 1 --encoding ascii --proportional -o $D/tiny.bin >/dev/null && cmp -s $D/tiny.bin $T/tiny_p1.golden &&
    pass "hand-drawn glyphs: a proportional 1 bpp font (the header, widths 2/4/4/1, A B I's rows)" ||
    fail "hand-drawn glyphs: $(hexof $D/tiny.bin | head -c 80)"
# BDF: ascent 3 + descent 1, A's BBX on the baseline, j's below it
$F convert $T/tiny.bdf --bpp 1 --encoding ascii --proportional -o $D/bdf.bin >/dev/null && cmp -s $D/bdf.bin $T/tinybdf_p1.golden &&
    pass "BDF: the cell from FONT_ASCENT / DESCENT, each BBX placed by its offset (a descender)" ||
    fail "BDF: $(hexof $D/bdf.bin | head -c 80)"
# 2 bpp: A's first row 0110 -> 00 11 11 00 -> $3C, 4 pixels one byte; fixed (no width table)
$F convert $T/tiny.txt --bpp 2 --encoding ascii --range 65-65 -o $D/a2.bin >/dev/null &&
    [ "$(hexof $D/a2.bin)" = "4634010505414102000401003cc3ffc3c3" ] &&
    pass "2 bpp, fixed: coverage as levels 0-3, the leftmost pixel in the top bits" ||
    fail "2 bpp: $(hexof $D/a2.bin)"
# 4 bpp: a full pixel is 15
$F convert $T/tiny.txt --bpp 4 --encoding ascii --range 73-73 -o $D/i4.bin >/dev/null &&
    [ "$(hexof $D/i4.bin)" = "463401050549490400010100f0f0f0f0f0" ] &&
    pass "4 bpp: a full pixel 15 (I's one column)" || fail "4 bpp: $(hexof $D/i4.bin)"
# the 8x8 charset: ASCII order, A at 65; screen-code order, a (none) at 1 and A at 65,
# 128-255 the inverse
$F convert $T/tiny.txt --charset ascii -o $D/cs.bin >/dev/null &&
    [ "$(xxd -s $((65*8)) -l 8 -p $D/cs.bin)" = "6090f09090000000" ] && [ "$(stat -c %s $D/cs.bin)" = 2048 ] &&
    pass "an 8x8 charset in ASCII order (2048 bytes, A at 65)" || fail "charset ascii: $(xxd -s $((65*8)) -l 8 -p $D/cs.bin)"
$F convert $T/tiny.txt --charset screencode -o $D/sc.bin >/dev/null &&
    [ "$(xxd -s $((65*8)) -l 8 -p $D/sc.bin)" = "6090f09090000000" ] &&
    [ "$(xxd -s $((193*8)) -l 8 -p $D/sc.bin)" = "9f6f0f6f6fffffff" ] &&
    pass "screen-code order: A at 65, its inverse at 193" || fail "charset screencode: $(xxd -s $((193*8)) -l 8 -p $D/sc.bin)"
$F convert $T/tiny.txt --charset petscii --count 512 -o $D/pe.bin >/dev/null &&
    [ "$(stat -c %s $D/pe.bin)" = 4096 ] && [ "$(xxd -s $((193*8)) -l 8 -p $D/pe.bin)" = "6090f09090000000" ] &&
    pass "PETSCII order, 512 characters: A at 193 (the shifted letters)" || fail "charset petscii: $(xxd -s $((193*8)) -l 8 -p $D/pe.bin)"
# a C64 charset read back: the same 2048 bytes (and with a load address)
$F convert $D/cs.bin --from ascii --charset ascii -o $D/cs2.bin >/dev/null && cmp -s $D/cs.bin $D/cs2.bin &&
    { printf '\x00\x30'; cat $D/cs.bin; } > $D/cs_la.64c && $F convert $D/cs_la.64c --from ascii --charset ascii -o $D/cs3.bin >/dev/null && cmp -s $D/cs.bin $D/cs3.bin &&
    pass "a C64 charset read back, with or without its load address" || fail "charset read back"
# PSF1 and PSF2: two glyphs each
python3 - "$D" <<'PYEOF'
import sys, struct
d = sys.argv[1]
g0 = bytes([0x18, 0x24, 0x42, 0x42, 0x7e, 0x42, 0x42, 0x00])
psf1 = bytes([0x36, 0x04, 0, 8]) + bytes(8 * 65) + g0 + bytes(8 * 190)
open(d + '/t1.psf', 'wb').write(psf1)
hdr = struct.pack('<8I', 0x864ab572, 0, 32, 0, 66, 16, 8, 10)   # 10 wide: 2 bytes a row
rows = b''.join(bytes([0xff, 0xc0]) if y == 0 else bytes([0x80, 0x40]) for y in range(8))
psf2 = hdr + bytes(16 * 65) + rows
open(d + '/t2.psf', 'wb').write(psf2)
PYEOF
$F convert $D/t1.psf --from ascii --charset ascii -o $D/p1.bin >/dev/null && [ "$(xxd -s $((65*8)) -l 8 -p $D/p1.bin)" = "182442427e424200" ] &&
    pass "PSF1: 256 glyphs, 8 wide" || fail "PSF1: $(xxd -s $((65*8)) -l 8 -p $D/p1.bin)"
$F convert $D/t2.psf --bpp 1 --encoding ascii --range 65-65 -o $D/p2.bin >/dev/null && [ "$(hexof $D/p2.bin)" = "4634010807414101000a0200ffc08040804080408040804080408040" ] &&
    pass "PSF2: the header's height, width and glyph size (10 pixels wide, 2 bytes a row)" || fail "PSF2: $(hexof $D/p2.bin)"
# the variants: bold widens by one, outline by two
$F convert $T/tiny.txt --bpp 1 --encoding ascii --proportional --bold --range 73-73 -o $D/ib.bin >/dev/null &&
    [ "$(xxd -s 12 -l 1 -p $D/ib.bin)" = "02" ] && [ "$(xxd -s 13 -l 1 -p $D/ib.bin)" = "c0" ] &&
    $F convert $T/tiny.txt --bpp 1 --encoding ascii --proportional --outline --range 73-73 -o $D/io.bin >/dev/null &&
    [ "$(xxd -s 12 -l 1 -p $D/io.bin)" = "03" ] && [ "$(xxd -s 13 -l 1 -p $D/io.bin)" = "a0" ] &&
    pass "--bold (I two wide), --outline (I's sides, the glyph cleared)" || fail "variants: $(hexof $D/ib.bin) $(hexof $D/io.bin)"
# --map: a code's glyph under another
$F convert $T/tiny.txt --bpp 1 --encoding ascii --map 65=90 --range 90-90 -o $D/m.bin >/dev/null && [ "$(xxd -s 12 -l 5 -p $D/m.bin)" = "6090f09090" ] &&
    pass "--map 65=90: A's glyph at Z" || fail "--map: $(hexof $D/m.bin)"
# C and assembly
$F convert $T/tiny.txt --bpp 1 --encoding ascii --proportional -o $D/tf.c >/dev/null &&
    grep -q 'const unsigned char tf\[264\] = {' $D/tf.c && grep -q '#define TF_HEIGHT 5' $D/tf.h && grep -q 'extern const unsigned char tf\[264\];' $D/tf.h &&
    $F convert $T/tiny.txt --bpp 1 --encoding ascii --proportional --name tiny -o $D/tf.s45 >/dev/null && grep -q '^tiny:$' $D/tf.s45 && grep -q '    .byte \$46, \$34' $D/tf.s45 &&
    pass "C (an array, a header with its macros) and ca45 assembly (--name)" || fail "C / assembly"
$F convert $T/tiny.txt --charset ascii --load-at 0x3000 -o $D/la.prg >/dev/null && [ "$(xxd -l 2 -p $D/la.prg)" = "0030" ] && [ "$(stat -c %s $D/la.prg)" = 2050 ] &&
    pass "--load-at: a two-byte load address in front" || fail "--load-at"
# the default encoding, PETSCII (cc45's literals): A at 193, B 194, I 201, a space 32
$F convert $T/tiny.txt --bpp 1 --proportional -o $D/pet.bin >/dev/null &&
    [ "$(xxd -s 5 -l 2 -p $D/pet.bin)" = "20c9" ] && [ "$(xxd -s $((12 + 193 - 32)) -l 2 -p $D/pet.bin)" = "0404" ] &&
    [ "$(xxd -s $((12 + 201 - 32)) -l 1 -p $D/pet.bin)" = "01" ] && [ "$(xxd -s $((12 + 65 - 32)) -l 1 -p $D/pet.bin)" = "00" ] &&
    $F convert $T/tiny.txt --bpp 1 --encoding screencode -o $D/scr.bin >/dev/null && [ "$(xxd -s 5 -l 2 -p $D/scr.bin)" = "2049" ] &&
    pass "--encoding: PETSCII by default (A at 193, I at 201), screencode (A at 65)" || fail "--encoding: $(xxd -l 8 -p $D/pet.bin) $(xxd -l 8 -p $D/scr.bin)"
# a C64 charset in screen-code order (the default --from): screen code 1 is a, 65 is A
$F convert $D/sc.bin --charset ascii -o $D/sc2.bin >/dev/null && [ "$(xxd -s $((65*8)) -l 8 -p $D/sc2.bin)" = "6090f09090000000" ] &&
    $F convert $D/sc.bin --charset screencode -o $D/sc3.bin >/dev/null && cmp -s $D/sc.bin $D/sc3.bin &&
    pass "--from screencode (the default): a C64 charset decoded, and written back the same" || fail "--from screencode"

# TrueType (a font make_ttf.py writes: I a bar, L, O with a hole), 10 pixels: the golden file
python3 $T/make_ttf.py $D/tiny.ttf &&
    $F convert $D/tiny.ttf --size 10 --bpp 1 --proportional --encoding ascii -o $D/ttf.bin >/dev/null && cmp -s $D/ttf.bin $T/tinyttf_p1.golden &&
    [ "$(xxd -s $((12 + 48 + 41*10)) -l 10 -p $D/ttf.bin)" = "00606060606060600000" ] &&
    [ "$(xxd -s $((12 + 48 + 47*10)) -l 10 -p $D/ttf.bin)" = "007c7c6c6c6c7c7c0000" ] &&
    $F list $D/tiny.ttf --size 10 | grep -q '32:3 73:4 76:7 79:7' &&
    pass "TrueType: rasterized at --size 10 (ascent 8), the advances, O's hole" || fail "TrueType: $(xxd -l 16 -p $D/ttf.bin)"
# an image: a BMP sheet of 4x5 cells, 2 across and 1 down (A, B), and a marker sheet
python3 - "$D" <<'PYEOF'
import sys, struct
d = sys.argv[1]
def bmp(path, rows):          # rows: strings of '.' / '#', top row first; 24-bit, bottom-up
    h, w = len(rows), len(rows[0])
    pad = (-w * 3) % 4
    px = b''.join(b''.join(b'\xff\xff\xff' if c == '#' else b'\x00\x00\x00' for c in r) + b'\0' * pad for r in reversed(rows))
    open(path, 'wb').write(b'BM' + struct.pack('<IHHI', 54 + len(px), 0, 0, 54) +
                           struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(px), 2835, 2835, 0, 0) + px)
bmp(d + '/grid.bmp', ['.##.###.', '#..##..#', '#####.#.', '#..##..#', '#..####.'] + ['........'] * 5)
bmp(d + '/mark.bmp', ['#..#.#......', '#..##.......', '##.##.......', '#..##.......', '#..##.......'])
PYEOF
$F convert $D/grid.bmp --grid 4x5 --first 65 --bpp 1 --proportional --encoding ascii -o $D/grid.bin >/dev/null &&
    [ "$(hexof $D/grid.bin)" = "463401050541440101040100""05050202""6090f09090""e090a090e0""0000000000""0000000000" ] &&
    $F convert $D/mark.bmp --marker --first 65 --bpp 1 --proportional --encoding ascii -o $D/mark.bin >/dev/null &&
    [ "$(xxd -s 6 -l 1 -p $D/mark.bin)" = "43" ] && [ "$(xxd -s 12 -l 3 -p $D/mark.bin)" = "030207" ] &&
    pass "images: a BMP sheet on --grid 4x5 (A, B and two blank cells; widths from the lit columns, a blank one half the cell), a --marker sheet (three glyphs 3, 2, 7 wide)" ||
    fail "images: $(hexof $D/grid.bin) / $(hexof $D/mark.bin)"
# a MEGA65 ROM image: its lower / upper case set at $29800 (--upper: $29000), in screen-code order
python3 - "$D" <<'PYEOF'
import sys
d = bytearray(131072)
d[0x9800 + 8:0x9800 + 16] = bytes([0, 0, 0x3c, 0x06, 0x3e, 0x66, 0x3e, 0])          # screen code 1 there: a
d[0x9000 + 8:0x9000 + 16] = bytes([0x18, 0x3c, 0x66, 0x7e, 0x66, 0x66, 0x66, 0])    # and here: A
open(sys.argv[1] + '/m65.rom', 'wb').write(d)
PYEOF
$F convert $D/m65.rom --charset ascii -o $D/rom.bin >/dev/null && [ "$(xxd -s $((97*8)) -l 8 -p $D/rom.bin)" = "00003c063e663e00" ] &&
    $F convert $D/m65.rom --upper --charset ascii -o $D/romu.bin >/dev/null && [ "$(xxd -s $((97*8)) -l 8 -p $D/romu.bin)" = "183c667e66666600" ] &&
    pass "a ROM image (128 KB): its character set at \$29800, --upper \$29000, decoded from screen codes" || fail "ROM: $(xxd -s $((97*8)) -l 8 -p $D/rom.bin)"
# font45's own fonts read back: binary (with a load address), C, assembly
$F convert $D/ttf.bin --bpp 1 --proportional -o $D/back.bin >/dev/null && cmp -s $D/ttf.bin $D/back.bin &&
    $F convert $D/tiny.ttf --size 10 --bpp 1 --proportional --encoding ascii -o $D/ttfc.c >/dev/null &&
    $F convert $D/ttfc.c --bpp 1 --proportional -o $D/backc.bin >/dev/null && cmp -s $D/ttf.bin $D/backc.bin &&
    $F convert $D/tiny.ttf --size 10 --bpp 2 --encoding ascii -o $D/ttfa.s45 >/dev/null &&
    $F convert $D/tiny.ttf --size 10 --bpp 2 --encoding ascii -o $D/ttfa.bin >/dev/null &&
    $F convert $D/ttfa.s45 --bpp 2 -o $D/backa.bin >/dev/null && cmp -s $D/ttfa.bin $D/backa.bin &&
    $F convert $D/ttf.bin --bpp 1 --proportional --load-at 0x2000 -o $D/la.prg >/dev/null && $F list $D/la.prg | grep -q 'glyphs:   4' &&
    pass "font45's own fonts read back (binary, a load address, C, assembly): the same bytes again" || fail "read back"
# the preview: a PNG
$F preview $D/tiny.ttf --size 10 --text OIL --scale 2 -o $D/p.png >/dev/null && [ "$(head -c 8 $D/p.png | xxd -p)" = "89504e470d0a1a0a" ] &&
    pass "preview: a PNG of the glyphs and a sample line" || fail "preview"

# glyph sets: NCM (A at entry 5: row 0 0110 -> pixels 1, 2: $50 $05, the left pixel the low nibble; row 1 1001:
# $05 $50; row 2 1111: $55 $55), FCM with a
# shadow (I's column at x 0, its shadow at x 1 one row down), the characters from offset 64
$F convert $T/tiny.txt --ncm --palette 5,1 --range 193-193 -o $D/n.bin >/dev/null &&
    [ "$(xxd -l 12 -p $D/n.bin)" = "4634010805c1c10404100101" ] && [ "$(stat -c %s $D/n.bin)" = 128 ] &&
    [ "$(xxd -s 64 -l 2 -p $D/n.bin)" = "5005" ] && [ "$(xxd -s 72 -l 2 -p $D/n.bin)" = "0550" ] && [ "$(xxd -s 80 -l 3 -p $D/n.bin)" = "555500" ] &&
    $F convert $T/tiny.txt --fcm --palette 3,1 --shadow 9 --range 201-201 -o $D/f.bin >/dev/null &&
    [ "$(xxd -s 7 -l 5 -p $D/f.bin)" = "0802080101" ] && [ "$(xxd -s 64 -l 2 -p $D/f.bin)" = "0300" ] &&
    [ "$(xxd -s $((64 + 8)) -l 2 -p $D/f.bin)" = "0309" ] && [ "$(xxd -s $((64 + 40)) -l 2 -p $D/f.bin)" = "0009" ] &&
    $F convert $T/tiny.txt --fcm --range 193-194 -o $D/fc.c >/dev/null && grep -q '^_Alignas(64) const unsigned char fc\[' $D/fc.c &&
    grep -q '#define FC_COLS 1' $D/fc.h && $F convert $T/tiny.txt --fcm --range 193-194 -o $D/fa.s45 >/dev/null &&
    grep -q '^    .align 64$' $D/fa.s45 && ! $F convert $D/n.bin --bpp 1 -o $D/x.bin 2>/dev/null &&
    pass "glyph sets: NCM's nibbles, FCM with a shadow, the characters at 64, C _Alignas(64) / assembly .align 64" ||
    fail "glyph sets: $(xxd -l 16 -p $D/n.bin) $(xxd -s 64 -l 16 -p $D/n.bin) / $(xxd -s 64 -l 48 -p $D/f.bin)"
# segment fonts: 7 segments at 2 bpp, 8 all lit (level 3), 1 lit and unlit (1); 16 segments' letters; no ghost
$F convert --segments 7 --size 16 --bpp 2 --encoding ascii --range 48-57 -o $D/s7.bin >/dev/null &&
    python3 - "$D/s7.bin" <<'PYEOF' &&
import sys
d = open(sys.argv[1], 'rb').read()
h, first, rb = d[3], d[5], d[10]
def levels(c):
    g = d[12 + (c - first) * h * rb: 12 + (c - first + 1) * h * rb]
    return {(b >> s) & 3 for b in g for s in (6, 4, 2, 0)}
assert levels(ord('8')) == {0, 3}, levels(ord('8'))
assert levels(ord('1')) == {0, 1, 3}, levels(ord('1'))
PYEOF
    $F list --segments 16 --size 24 | grep -q 'glyphs:   75' && $F list --segments 7 --size 24 --no-ghost | grep -q 'glyphs:   52' &&
    ! $F convert --segments 9 -o $D/x.bin 2>/dev/null &&
    pass "segment fonts: 7 at 2 bpp (8 all lit, 1 lit and dim), 16 segments' 75 glyphs, the errors" || fail "segment fonts"
# --pack: a pack45 stream that unpacks to the font
$F convert $T/tiny.txt --bpp 1 --proportional -o $D/up.bin >/dev/null &&
    $F convert $T/tiny.txt --bpp 1 --proportional --pack 0x46000 -o $D/pk.bin >/dev/null &&
    ./bin/pack45 -x $D/pk.bin $D/pk.out --raw >/dev/null 2>&1 && cmp -s $D/up.bin $D/pk.out &&
    [ "$(xxd -l 5 -p $D/pk.bin)" = "0100600400" ] &&
    pass "--pack: a pack45 stream (format 1, to \$46000) that unpacks to the font" || fail "--pack: $(xxd -l 8 -p $D/pk.bin)"

# --center: I (one column) in the middle of its 8 (column 3), A (4 wide) from column 2
$F convert $T/tiny.txt --charset ascii --center -o $D/cc.bin >/dev/null &&
    [ "$(xxd -s $((73*8)) -l 1 -p $D/cc.bin)" = "10" ] && [ "$(xxd -s $((65*8)) -l 1 -p $D/cc.bin)" = "18" ] &&
    pass "--center: narrow glyphs centred in the 8x8 cells" || fail "--center: $(xxd -s $((73*8)) -l 8 -p $D/cc.bin)"

# list and the errors
$F list $T/tiny.bdf | grep -q 'glyphs:   2 (codes 65-106)' && pass "list: the glyphs and their codes" || fail "list"
printf 'A: 01z0\n' > $D/bad.txt
! $F convert $D/bad.txt --bpp 1 --encoding ascii -o $D/x.bin 2>$D/e1 && grep -q "'z' in a row" $D/e1 &&
    ! $F convert $D/cs.bin --charset nonsense -o $D/x.bin 2>$D/e2 && grep -q 'ascii, screencode or petscii' $D/e2 &&
    ! $F convert $D/t1.psf --bpp 3 --encoding ascii -o $D/x.bin 2>$D/e3 && grep -q -- '--bpp is 1, 2 or 4' $D/e3 &&
    ! $F convert /nonexistent.bdf -o $D/x.bin 2>$D/e4 && grep -q 'cannot read' $D/e4 &&
    pass "errors: a bad row character, an unknown order, a bpp, a missing file" || fail "errors: $(cat $D/e1 $D/e2 $D/e3 $D/e4)"

# --tall: 8x16 characters for CHARY16 (4096 bytes): A (.##. #..# #### #..# #..#)
# has its even rows 0, 2, 4 at 65 * 8 and its odd rows 1, 3 at 2048 + 65 * 8;
# screen-code order's inverse at 193 is inverted in both halves (all 16 rows)
$F convert $T/tiny.txt --charset ascii --tall -o $D/tall.bin >/dev/null &&
    [ "$(stat -c %s $D/tall.bin)" = 4096 ] &&
    [ "$(xxd -s $((65 * 8)) -l 8 -p $D/tall.bin)" = "60f0900000000000" ] &&
    [ "$(xxd -s $((2048 + 65 * 8)) -l 8 -p $D/tall.bin)" = "9090000000000000" ] &&
    $F convert $T/tiny.txt --charset screencode --tall -o $D/talls.bin >/dev/null &&
    [ "$(xxd -s $((193 * 8)) -l 8 -p $D/talls.bin)" = "9f0f6fffffffffff" ] &&
    [ "$(xxd -s $((2048 + 193 * 8)) -l 8 -p $D/talls.bin)" = "6f6fffffffffffff" ] &&
    pass "--tall: an 8x16 charset, the even rows first and the odd rows 2048 bytes later (inverse too)" ||
    fail "--tall: $(xxd -s $((65 * 8)) -l 8 -p $D/tall.bin) $(xxd -s $((2048 + 65 * 8)) -l 8 -p $D/tall.bin)"

# --fcm --tall: 16-row cells, two characters each (A: rows 0 2 4, then 1 3); flags bit 3, rows x 16
$F convert $T/tiny.txt --fcm --tall --range 193-193 -o $D/tallf.bin >/dev/null &&
    [ "$(xxd -s 3 -l 1 -p $D/tallf.bin)" = 10 ] && [ "$(xxd -s 8 -l 1 -p $D/tallf.bin)" = 0a ] &&
    [ "$(xxd -s 11 -l 1 -p $D/tallf.bin)" = 01 ] &&
    [ "$(xxd -s 64 -l 24 -p $D/tallf.bin)" = "000101000000000001010101000000000100000100000000" ] &&
    [ "$(xxd -s 128 -l 16 -p $D/tallf.bin)" = "01000001000000000100000100000000" ] &&
    ! $F convert $T/tiny.txt --bpp 1 --tall -o $D/tallb.bin 2>/dev/null &&
    pass "--fcm --tall: a cell's even rows, then its odd rows (FONT_TALL, rows x 16); --tall with --bpp refused" ||
    fail "--fcm --tall: $(xxd -s 0 -l 12 -p $D/tallf.bin) $(xxd -s 64 -l 24 -p $D/tallf.bin) $(xxd -s 128 -l 16 -p $D/tallf.bin)"
# a 16-row font (BDF-free: a PSF2 8x16 made here) through --tall and read back with --tall: the same bytes
python3 - "$D" <<'PYEOF'
import sys, struct
d = sys.argv[1]
hdr = struct.pack('<8I', 0x864ab572, 0, 32, 0, 256, 16, 16, 8)
glyphs = b''.join(bytes([(c * 7 + y * 13) & 0xff for y in range(16)]) for c in range(256))
open(d + '/t16.psf', 'wb').write(hdr + glyphs)
PYEOF
$F convert $D/t16.psf --charset ascii --tall -o $D/t16.bin >/dev/null 2>&1 &&
    $F convert $D/t16.bin --tall --from ascii --charset ascii --tall -o $D/t16b.bin >/dev/null && cmp -s $D/t16.bin $D/t16b.bin &&
    [ "$(xxd -s $((2048 + 65 * 8)) -l 1 -p $D/t16.bin)" = "$(printf '%02x' $(( (65 * 7 + 1 * 13) & 255 )))" ] &&
    ! $F convert $T/tiny.txt --charset ascii --tall --count 512 -o $D/x.bin 2>$D/te && grep -q '256 characters' $D/te &&
    ! $F convert $D/cs.bin --tall --charset ascii -o $D/x.bin 2>$D/te2 && grep -q "4096 bytes" $D/te2 &&
    pass "--tall: a 16-row font's rows all kept, read back the same; 512 characters, a 2 KB set read as 8x16 refused" ||
    fail "--tall round trip: $(cat $D/te)"

# --vfn: a TGI vector font. A Hershey font's strokes (tiny.jhf: H, I, and J
# with its record split over two lines; 'H' from code 72, its lowest point
# the baseline; x from the left edge, y up): H = (1,21)-(1,0), (9,21)-(9,0),
# (1,11)-(9,11), the last operation's X bit 7
$F convert $T/tiny.jhf --first 72 --vfn -o $D/tj.vfn >/dev/null &&
    [ "$(xxd -l 9 -p $D/tj.vfn)" = "54434800$(printf '%02x%02x' $((288 + 2 * 92 + 12 + 4 + 4 & 255)) $((288 + 2 * 92 + 12 + 4 + 4 >> 8)))150015" ] &&
    [ "$(xxd -s $((9 + 40)) -l 3 -p $D/tj.vfn)" = "0a0808" ] &&
    [ "$(xxd -s $((9 + 95 + 80)) -l 6 -p $D/tj.vfn)" = "50005c006000" ] &&
    [ "$(xxd -s $((9 + 95 + 190 + 80)) -l 20 -p $D/tj.vfn)" = "0115018009150980010b898b0415848004158480" ] &&
    [ "$(xxd -s $((9 + 95 + 190)) -l 2 -p $D/tj.vfn)" = "8000" ] &&
    pass "--vfn from a Hershey font: the header (top 21, bottom 0), widths, offsets, H's moves and lines, an empty character \$80 \$00" ||
    fail "--vfn Hershey: $(xxd -p $D/tj.vfn | tr -d '\n' | head -c 120)"
# a bitmap font filled with strokes, read back (.vfn as an input): the same
# charset and <font.h> font as straight from the source (a descender too)
$F convert $T/tiny.txt --vfn -o $D/tiny.vfn >/dev/null && $F convert $D/tiny.vfn --charset ascii -o $D/vrt.bin >/dev/null &&
    $F convert $T/tiny.txt --charset ascii -o $D/vdir.bin >/dev/null && cmp -s $D/vrt.bin $D/vdir.bin &&
    $F convert $T/tiny.bdf --vfn -o $D/bdf.vfn >/dev/null &&
    $F convert $D/bdf.vfn --bpp 1 --encoding ascii --proportional --range 65-106 -o $D/vrt2.bin >/dev/null && cmp -s $D/vrt2.bin $T/tinybdf_p1.golden &&
    pass "--vfn filled: a row's (or a column's) runs of pixels each a line; read back, the source's pixels" ||
    fail "--vfn filled: the round trip differs"
# fewer strokes: tiny.txt's I (one column) is one vertical line, not a line a row
[ "$(xxd -s $((9 + 95 + 190 + 2 * (73 - 32))) -l 4 -p $D/tiny.vfn | head -c 2)" != "" ] &&
    o=$(( $(xxd -s $((9 + 95 + 2 * (73 - 32))) -l 1 -p $D/tiny.vfn | sed 's/^/0x/') + 256 * $(xxd -s $((9 + 95 + 2 * (73 - 32) + 1)) -l 1 -p $D/tiny.vfn | sed 's/^/0x/') )) &&
    [ "$(xxd -s $((9 + 95 + 190 + o)) -l 4 -p $D/tiny.vfn)" = "00048080" ] &&
    pass "--vfn filled: a glyph drawn by columns when that takes fewer lines (I: one line)" ||
    fail "--vfn columns: $(xxd -s $((9 + 95 + 190 + o)) -l 8 -p $D/tiny.vfn)"
# .vfn read back and written again: the same bytes; list and preview read it
$F convert $D/tj.vfn --vfn -o $D/tj2.vfn >/dev/null && cmp -s $D/tj.vfn $D/tj2.vfn &&
    $F list $D/tj.vfn | grep -q 'glyphs:   95' && $F preview $T/tiny.jhf --first 72 -o $D/tj.png >/dev/null && [ -s $D/tj.png ] &&
    pass "a .vfn read back: written again the same; list; a Hershey font's preview" || fail "--vfn read back"
# errors: a point past -64..63 (a TrueType size too big is the same check), the forms
printf '12345  3NVR!R[\n' > $D/tall.jhf
! $F convert $D/tall.jhf --first 72 --size 100 --vfn -o $D/x.vfn 2>$D/v1 && grep -q 'points are -64..63' $D/v1 &&
    ! $F convert $T/tiny.txt --vfn --charset ascii -o $D/x.vfn 2>$D/v2 && grep -q 'not with --charset' $D/v2 &&
    ! $F convert $T/tiny.txt --vfn -o $D/x.c 2>$D/v3 && grep -q 'tgi_load_vectorfont' $D/v3 &&
    printf '12345 10MW\n' > $D/short.jhf && ! $F convert $D/short.jhf --vfn -o $D/x.vfn 2>$D/v4 && grep -q 'end early' $D/v4 &&
    pass "--vfn errors: a point out of range, --charset, a C output, a glyph cut short" ||
    fail "--vfn errors: $(cat $D/v1 $D/v2 $D/v3 $D/v4)"
# the library's vector fonts (#1286): one for each vendored Hershey font, each read back whole, the licence beside
nj=$(ls third_party/hershey-fonts/*.jhf | wc -l); nv=$(ls lib/build/fonts/*.vfn 2>/dev/null | wc -l); bad=""
for v in lib/build/fonts/*.vfn; do $F list "$v" | grep -q 'glyphs:   95 (codes 32-126)' || bad="$bad $v"; done
[ "$nj" -gt 0 ] && [ "$nv" = "$nj" ] && [ -z "$bad" ] && cmp -s lib/build/fonts/COPYING third_party/hershey-fonts/COPYING &&
    pass "lib/build/fonts: $nv Hershey vector fonts, each 95 characters, with the fonts' COPYING" ||
    fail "lib/build/fonts: $nv .vfn for $nj .jhf; not read back:$bad"
# every shipped font drawn as its .jhf draws it (#1290): the strokes exactly, the widths, top and bottom
python3 src/test/check_hershey_fonts.py >$D/hf 2>&1 && pass "$(tail -1 $D/hf)" || fail "the shipped fonts: $(cat $D/hf)"
# font45 path (#1289): the fonts' directory, a font by name (with or without .vfn), an unknown one refused with the list
fd=$(cd lib/build/fonts && pwd -P)
[ "$($F path)" = "$fd" ] && [ "$($F path futural)" = "$fd/futural.vfn" ] && [ "$($F path timesr.vfn)" = "$fd/timesr.vfn" ] &&
    ! $F path nosuch >/dev/null 2>$D/p1 && grep -q 'no font nosuch' $D/p1 && grep -q ' futural ' $D/p1 &&
    ! $F path ../fonts/futural >/dev/null 2>&1 &&
    pass "font45 path: the directory, a font by name, an unknown one refused naming the fonts" ||
    fail "font45 path: $($F path futural 2>&1) $(cat $D/p1)"
# preview of a glyph set (#1291): drawn back from the bytes convert writes, as the VIC-IV reads them, in the boot
# palette: a tall NCM 7-segment 8 (16x16, entry 2 red) and an FCM A from a 4-entry ramp (16-19), pixel for pixel
$F convert --segments 7 --ncm --tall --palette 2,1 --range 56-56 -o $D/seg8.bin >/dev/null &&
    $F preview --segments 7 --ncm --tall --palette 2,1 --range 56-56 --scale 1 --text "" -o $D/seg8.png >/dev/null &&
    python3 src/test/check_cell_preview.py $D/seg8.bin $D/seg8.png 2:f00000 >$D/cp1 &&
    $F convert $T/tiny.txt --fcm --palette 16,4 --range 193-193 -o $D/fa.bin >/dev/null &&
    $F preview $T/tiny.txt --fcm --palette 16,4 --range 193-193 --scale 1 --text "" -o $D/fa.png >/dev/null &&
    python3 src/test/check_cell_preview.py $D/fa.bin $D/fa.png 16:e00000 17:f05000 18:f0b000 19:e0e000 >$D/cp2 &&
    ! $F preview $T/tiny.txt --fcm --bpp 2 -o $D/x.png 2>/dev/null &&
    pass "preview --fcm / --ncm (--tall): the glyph set's bytes as the VIC-IV shows them, in the boot palette" ||
    fail "preview of a glyph set: $(cat $D/cp1 $D/cp2 2>/dev/null)"

echo "font45 tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
