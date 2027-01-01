#!/bin/bash

# Test script for ca45 assembler specific features (directives, etc.)

AS="${AS:-./bin/ca45}"
mkdir -p build/test

failed=0
passed=0

test_file() {
    local f=$1
    local bin_file="build/test/$(basename "$f" .s45).bin"
    
    echo "Testing $f..."
    if $AS "$f" -o "$bin_file"; then
        echo "SUCCESS: $f"
        passed=$((passed + 1))
    else
        echo "FAIL: Assembly failed for $f"
        failed=$((failed + 1))
    fi
}

# List of assembler feature tests
AS_TEST_FILES=(
    "src/test-resources/test_basic_upstart.s45"
    "src/test-resources/test_data_types.s45"
    "src/test-resources/test_expr_minus.s45"
    "src/test-resources/test_mul.s45"
    "src/test-resources/test_div.s45"
    "src/test-resources/test_expr.s45"
    "src/test-resources/test_expr_advanced.s45"
    "src/test-resources/hello_call.s45"
    "src/test-resources/test_var.s45"
    "src/test-resources/test_45gs02.s45"
    "src/test-resources/test_equates_advanced.s45"
    "src/test-resources/test_flat_z_all.s45"
    "src/test-resources/test_accumulator_labels.s45"
    "src/test-resources/test_multi_org.s45"
    "src/test-resources/test_peephole.s45"
    "src/test-resources/test_simulated_ops.s45"
    "src/test-resources/test_fill.s45"
    "src/test-resources/test_fill_advanced.s45"
    "src/test-resources/test_segments.s45"
    "src/test-resources/test_res.s45"
    "src/test-resources/test_pushpop.s45"
    "src/test-resources/test_addr_helpers.s45"
    "src/test-resources/test_shifts_16.s45"
    "src/test-resources/test_new_16bit_ops.s45"
    "src/test-resources/test_array.s45"
    "src/test-resources/test_expressions.s45"
)

for f in "${AS_TEST_FILES[@]}"; do
    test_file "$f"
done

# .macro / .endmacro: nested uses, parameters, \@ labels, a macro defined by a
# macro (pha phx phy lda #1 | lda #5 sta $d020 | lda #10 sta $d021 | ldx #3 |
# dex bne x2 | inc $d020 | "v" 65 | rts); a recursive macro, too many
# arguments and a .macro without .endmacro are errors
echo "Testing .macro..."
mac_ok=1
./bin/ca45 src/test-resources/test_ca45_macro.s45 -o build/test/test_ca45_macro.bin >/dev/null 2>&1 || mac_ok=0
ACTUAL=$(hexdump -v -e '1/1 "%02x "' build/test/test_ca45_macro.bin 2>/dev/null | xargs)
[ "$ACTUAL" = "48 da 5a a9 01 a9 05 8d 20 d0 a9 0a 8d 21 d0 a2 03 ca d0 fd ca d0 fd ee 20 d0 56 41 60" ] || mac_ok=0
for bad in '.macro r\n r\n.endmacro\n * = $2000\n r\n' '.macro a x\n lda #x\n.endmacro\n * = $2000\n a 1, 2\n' '.macro a\n inx\n'; do
    printf "$bad" > build/test/test_ca45_macro_bad.s45
    ./bin/ca45 build/test/test_ca45_macro_bad.s45 -o build/test/test_ca45_macro_bad.bin >/dev/null 2>&1 && mac_ok=0
done
if [ $mac_ok = 1 ]; then
    echo "SUCCESS: .macro"
else
    echo "FAIL: .macro (bytes: $ACTUAL)"
    failed=$((failed + 1))
fi

# .assert and bit() / bits() (#204): the values, a symbol defined after the
# assert, the PC; a false assert stops with its message (or the expression)
# and the line, also in -c mode
echo "Testing .assert, bit(), bits()..."
bits_ok=1
./bin/ca45 src/test-resources/test_ca45_bits.s45 -o build/test/test_ca45_bits.bin >/dev/null 2>&1 || bits_ok=0
ACTUAL=$(hexdump -v -e '1/1 "%02x "' build/test/test_ca45_bits.bin 2>/dev/null | xargs)
[ "$ACTUAL" = "a9 0b a2 01 a0 01 a3 ff 60" ] || bits_ok=0
./bin/ca45 -c src/test-resources/test_ca45_bits.s45 -o build/test/test_ca45_bits.o45 >/dev/null 2>&1 || bits_ok=0
printf ' * = $2000\nX = 5\n .assert X == 4\n rts\n' > build/test/test_ca45_assert1.s45
printf ' * = $2000\n inx\n .assert * > $3000, "code starts too low"\n rts\n' > build/test/test_ca45_assert2.s45
A1=$(./bin/ca45 build/test/test_ca45_assert1.s45 -o build/test/test_ca45_assert.bin 2>&1) && bits_ok=0
A2=$(./bin/ca45 -c build/test/test_ca45_assert2.s45 -o build/test/test_ca45_assert.o45 2>&1) && bits_ok=0
grep -q 'line 3: assertion failed: X == 4' <<< "$A1" || bits_ok=0
grep -q 'line 3: code starts too low' <<< "$A2" || bits_ok=0
if [ $bits_ok = 1 ]; then
    echo "SUCCESS: .assert, bit(), bits()"
else
    echo "FAIL: .assert, bit(), bits() (bytes: $ACTUAL; $A1; $A2)"
    failed=$((failed + 1))
fi

# A symbol both .extern and defined in the file is the definition (as in C):
# not an import (the jsr is relocated within the text)
echo "Testing .extern of a symbol the file defines..."
printf '    .segment "code"\n    .extern foo\n    jsr foo\n    rts\nfoo:\n    inx\n    rts\n' > build/test/test_ca45_extdef.s45
if ./bin/ca45 -c build/test/test_ca45_extdef.s45 -o build/test/test_ca45_extdef.o45 >/dev/null 2>&1 &&
   ! ./bin/nm45 build/test/test_ca45_extdef.o45 | grep -q ' U foo' &&
   ./bin/nm45 -r build/test/test_ca45_extdef.o45 | grep -q 'R_WORD *TEXT'; then
    echo "SUCCESS: .extern of a symbol the file defines"
else
    echo "FAIL: .extern of a symbol the file defines ($(./bin/nm45 build/test/test_ca45_extdef.o45 2>&1 | tr '\n' ' '))"
    failed=$((failed + 1))
fi

# An #include'd file's errors name that file and its line (they named the
# main source with the include's line), the excerpt from that file too
echo "Testing errors in an #include'd file..."
printf ' lda #inc_undefined\n' > build/test/inc_err_a.s45
printf ' lda #$12\n bogus_op 5\n' > build/test/inc_err_b.s45
printf ' * = $2000\n inx\n#include "inc_err_a.s45"\n rts\n' > build/test/inc_err_1.s45
printf ' * = $2000\n inx\n#include "inc_err_b.s45"\n rts\n' > build/test/inc_err_2.s45
E1=$(./bin/ca45 build/test/inc_err_1.s45 -o build/test/inc_err.bin 2>&1)
E2=$(./bin/ca45 build/test/inc_err_2.s45 -o build/test/inc_err.bin 2>&1)
if grep -q "inc_err_a.s45: line 1: Error: undefined symbol 'inc_undefined'" <<< "$E1" &&
   grep -q "inc_err_b.s45:2:1: error: Unknown instruction 'bogus_op'" <<< "$E2" && grep -q "bogus_op 5" <<< "$E2"; then
    echo "SUCCESS: errors in an #include'd file name it"
else
    echo "FAIL: errors in an #include'd file: $E1 / $E2"
    failed=$((failed + 1))
fi

# Specific check for basicUpstart output format
echo "Verifying .basicUpstart output bytes..."
# Expecting: 0b 08 0a 00 9e 32 30 36 31 00 00 00 (for START at $080D = 2061)
ACTUAL=$(hexdump -v -n 12 -e '1/1 "%02x "' build/test/test_basic_upstart.bin | xargs)
EXPECTED="0b 08 0a 00 9e 32 30 36 31 00 00 00"

if [ "$ACTUAL" == "$EXPECTED" ]; then
    echo "SUCCESS: .basicUpstart output matches expected format."
else
    echo "FAIL: .basicUpstart output mismatch."
    echo "  Expected start: $EXPECTED"
    echo "  Actual:         $ACTUAL"
    failed=$((failed + 1))
fi

# Expressions: subtraction, unary minus, 0x/0b, data directive expressions
echo "Verifying directive bytes (test_directives.s45)..."
$AS src/test-resources/test_directives.s45 -o build/test/test_directives.bin >/dev/null 2>&1
ACTUAL=$(hexdump -v -e '1/1 "%02x "' build/test/test_directives.bin | xargs)
EXPECTED="ea ea ea 55 55 11 11 02 09 ff ff ff 06 06 06 06 00 00 ad 12 00 bd 12 00 a5 12 1a 20"
if [ "$ACTUAL" == "$EXPECTED" ]; then
    echo "SUCCESS: directive bytes match."
else
    echo "FAIL: directive bytes mismatch."
    echo "  Expected: $EXPECTED"
    echo "  Actual:   $ACTUAL"
    failed=$((failed + 1))
fi
# .basicUpstart: 5-digit SYS for an address of 10000 or more
printf '.basicUpstart 10000\n* = 10000\n rts\n' > build/test/test_bu5.s45
$AS build/test/test_bu5.s45 -o build/test/test_bu5.prg >/dev/null 2>&1
ACTUAL=$(hexdump -v -n 15 -e '1/1 "%02x "' build/test/test_bu5.prg | xargs)
if [ "$ACTUAL" == "01 20 0c 20 0a 00 9e 31 30 30 30 30 00 00 00" ]; then
    echo "SUCCESS: .basicUpstart 10000 stub."
else
    echo "FAIL: .basicUpstart 10000 stub: $ACTUAL"
    failed=$((failed + 1))
fi

echo "Verifying expression bytes (test_expr_minus.s45)..."
ACTUAL=$(hexdump -v -e '1/1 "%02x "' build/test/test_expr_minus.bin | xargs)
EXPECTED="a9 04 a9 06 a9 04 a9 05 a9 01 a9 10 a9 05 a9 ff 03 fe 01 03 00 06 00 ff ff 3f 42 0f 00 81 80 00 00 00 c3 2d 78 eb c6"
if [ "$ACTUAL" == "$EXPECTED" ]; then
    echo "SUCCESS: expression bytes match."
else
    echo "FAIL: expression bytes mismatch."
    echo "  Expected: $EXPECTED"
    echo "  Actual:   $ACTUAL"
    failed=$((failed + 1))
fi
if $AS src/test-resources/test_expr_minus.s45 -o build/test/test_expr_minus.bin 2>&1 | grep -q "overflow"; then
    echo "FAIL: #-1 warns about an 8-bit overflow"
    failed=$((failed + 1))
fi

echo "Testing -Dcc45.zeroPageStart=\$10..."
# Use a dereference which is guaranteed to use ZP scratch $02/$03
echo -e ".var ptr = \$20\nexpr .A, *ptr" > build/test_zp_shift.s45
$AS "-Dcc45.zeroPageStart=\$10" -o build/test_zp_shift.bin build/test_zp_shift.s45
# 85 10 (STA $10) should be in there (saving eval'd ptr address to ZP scratch)
ACTUAL_ZP=$(hexdump -v -e '1/1 "%02x "' build/test_zp_shift.bin)
if [ -f build/test_zp_shift.bin ] && echo "$ACTUAL_ZP" | grep -q "85 10"; then
    echo "SUCCESS: -Dcc45.zeroPageStart correctly shifted ZP addresses."
else
    echo "FAIL: -Dcc45.zeroPageStart did not shift ZP addresses correctly."
    echo "Actual bytes: $ACTUAL_ZP"
    failed=$((failed + 1))
fi

echo "Testing .global / .extern in an object (test_global_extern.s45)..."
if $AS -c src/test-resources/test_global_extern.s45 -o build/test/test_global_extern.o45 >/dev/null 2>&1 &&
   ./bin/nm45 build/test/test_global_extern.o45 | grep -q " U _printf" &&
   ./bin/nm45 build/test/test_global_extern.o45 | grep -q " T _main" &&
   ./bin/nm45 build/test/test_global_extern.o45 | grep -q " D _count"; then
    echo "SUCCESS: .global exports and .extern imports in the object"
else
    echo "FAIL: test_global_extern.s45 as an object"
    failed=$((failed + 1))
fi

echo "Testing nm45 and ln45 with a directory as input..."
# a directory opens as a stream but throws on the first read (they aborted)
mkdir -p build/test/dirinput/c45.lib
nm_out=$(./bin/nm45 build/test/dirinput build/test/test_global_extern.o45 2>&1); nm_rc=$?
ln_out=$(./bin/ln45 -o build/test/dirinput.prg build/test/dirinput 2>&1); ln_rc=$?
lnl_out=$(./bin/ln45 -o build/test/dirinput.prg build/test/test_global_extern.o45 -l build/test/dirinput 2>&1); lnl_rc=$?
if [ $nm_rc -eq 1 ] && grep -q "dirinput: is a directory" <<< "$nm_out" && grep -q " T _main" <<< "$nm_out" &&
   [ $ln_rc -eq 1 ] && grep -q "dirinput: is a directory" <<< "$ln_out" &&
   [ $lnl_rc -eq 1 ] && grep -q "dirinput: is a directory" <<< "$lnl_out" &&
   (cd build/test/dirinput && ../../../bin/ln45 -o ../dirinput.prg ../test_global_extern.o45 -l c45.lib >/dev/null 2>&1); then
    echo "SUCCESS: a directory is reported, a library directory of the same name is skipped"
    passed=$((passed + 1))
else
    echo "FAIL: directory input (nm45 $nm_rc: $nm_out / ln45 $ln_rc: $ln_out / ln45 -l $lnl_rc: $lnl_out)"
    failed=$((failed + 1))
fi

echo "Testing ln45's end-of-RAM check (Issue #283)..."
# a C program reaching $D000 (the I/O; crt0 maps the ROM at $C000 out, #1090)
# fails to link with either stack and with a stack top above $CFFF;
# --ram-top moves the limit
printf 'static unsigned char big[45200];\nint main(void) { big[45199] = 1; return big[45199]; }\n' > build/test/big_bss.c
printf 'static unsigned char big[30000];\nint main(void) { big[29999] = 1; return big[29999]; }\n' > build/test/fit_bss.c
rt_ok=1
./bin/cc45 -O2 build/test/big_bss.c -o build/test/big_bss.prg >/dev/null 2>&1 && rt_ok=0
for fl in "-fno-stack16" "-fstack-top=0xFFF0"; do
    ./bin/cc45 -O2 $fl -c build/test/big_bss.c -o build/test/big_bss.o45 >/dev/null 2>&1 || rt_ok=0
    ./bin/ln45 -basic -o build/test/big_bss.prg build/test/big_bss.o45 lib/build/c45.lib >/dev/null 2>&1 && rt_ok=0
done
./bin/cc45 -O2 -fno-stack16 -c build/test/big_bss.c -o build/test/big_bss.o45 >/dev/null 2>&1
./bin/ln45 -basic --ram-top=0x10000 -o build/test/big_bss.prg build/test/big_bss.o45 lib/build/c45.lib >/dev/null 2>&1 || rt_ok=0
./bin/cc45 -O2 build/test/fit_bss.c -o build/test/fit_bss.prg >/dev/null 2>&1 || rt_ok=0
./bin/cc45 -O2 -fno-stack16 build/test/fit_bss.c -o build/test/fit_bss.prg >/dev/null 2>&1 || rt_ok=0
if [ $rt_ok -eq 1 ]; then
    echo "SUCCESS: a C program above \$D000 fails to link"
    passed=$((passed + 1))
else
    echo "FAIL: ln45 end-of-RAM check"
    failed=$((failed + 1))
fi

echo "Testing ln45 --stack-page..."
# a page of its own below the program (the heap then ends at $D000) or
# above it, or BASIC's page-1 stack (__stack_top 0); an overlap with the
# program, page 0/1 and a page in ROM are errors; no option: as before
printf '#include <stdlib.h>\nint main(void) { char *p = malloc(100); return p != 0; }\n' > build/test/sp_heap.c
sp_ok=1
./bin/cc45 -O2 -c build/test/sp_heap.c -o build/test/sp_heap.o45 >/dev/null 2>&1 || sp_ok=0
sp_link() { ./bin/ln45 -basic -M build/test/sp_heap.map -o build/test/sp_heap.prg build/test/sp_heap.o45 lib/build/c45.lib "$@" 2>&1; }
sp_sym() { grep -E "^ +\\\$[0-9A-F]+ +$1 " build/test/sp_heap.map | awk '{print $1}'; }
sp_link >/dev/null || sp_ok=0
[ "$(sp_sym __stack_top)" = '$CFFF' ] && [ "$(sp_sym __stack_size)" = '$1000' ] || sp_ok=0
sp_link '--stack-page=$17' >/dev/null || sp_ok=0
[ "$(sp_sym __stack_top)" = '$17FF' ] && [ "$(sp_sym __stack_size)" = '$0100' ] && [ "$(sp_sym __heap_end)" = '$D000' ] || sp_ok=0
sp_link '--stack-page=23' >/dev/null && [ "$(sp_sym __stack_top)" = '$17FF' ] || sp_ok=0
sp_link '--stack-page=0xBF' >/dev/null && [ "$(sp_sym __stack_top)" = '$BFFF' ] && [ "$(sp_sym __heap_end)" = '$0000' ] || sp_ok=0
sp_link '--stack-page=basic' >/dev/null && [ "$(sp_sym __stack_top)" = '$0000' ] || sp_ok=0
sp_link '--stack-page=$21' | grep -q "overlaps the program" || sp_ok=0
sp_link '--stack-page=$D0' | grep -q "above the end of bank 0's RAM" || sp_ok=0
for v in 0 1 '$100' x ''; do sp_link "--stack-page=$v" | grep -q "invalid --stack-page value" || sp_ok=0; done
if [ $sp_ok -eq 1 ]; then
    echo "SUCCESS: --stack-page places the stack, or BASIC's, and checks the page"
    passed=$((passed + 1))
else
    echo "FAIL: ln45 --stack-page"
    failed=$((failed + 1))
fi

echo "Testing ln45's overlap warning (Issue #316)..."
# on the final addresses only: twenty functions' 2 KB locals the SAC overlay
# shares reach past the code overlays' region before sharing, where a BSS
# block met an overlay function's address (pad[1517]); a real collision
# (text and BSS both at $2000) still warns, with the ln45: prefix
ov=build/test/overlap316; rm -rf $ov; mkdir -p $ov
{ for k in $(seq 0 19); do echo "void f$k(unsigned char p) { volatile unsigned char buf[2000]; buf[p] = p; buf[1999] = buf[p]; }"; done; } > $ov/big.c
{ for k in $(seq 0 19); do echo "void f$k(unsigned char);"; done
  echo "void g0(unsigned char a, unsigned char b); unsigned char pad[1517];"
  echo "int main(void) {"; for k in $(seq 0 19); do echo "  f$k($k);"; done; echo "  g0(1, 2); pad[0] = 1; return 0; }"; } > $ov/main.c
{ echo "#pragma cc45 overlay(o)"
  for k in 5 4 3 2 1 0; do
      echo "void g$k(unsigned char a, unsigned char b) { *(volatile unsigned char *)0xC000 = a + b; $([ $k -lt 5 ] && echo "g$((k+1))(b, a);") }"
  done; } > $ov/o.c
printf '.global _t, _b\n.segment "code"\n_t: rts\n.segment "bss"\n_b: .res 2\n' > $ov/c.s45
ov_ok=1
for f in main big o; do ./bin/cc45 -O2 -c $ov/$f.c -o $ov/$f.o45 >/dev/null 2>&1 || ov_ok=0; done
./bin/ln45 -basic -o $ov/t.prg $ov/main.o45 $ov/big.o45 $ov/o.o45 lib/build/c45.lib > $ov/t.log 2>&1 || ov_ok=0
grep -q "overlap at" $ov/t.log && ov_ok=0
$AS -c $ov/c.s45 -o $ov/c.o45 >/dev/null 2>&1 || ov_ok=0
./bin/ln45 -t 2000 -b 2000 -o $ov/c.bin $ov/c.o45 2>&1 | grep -q "ln45: warning: symbols '_b' and '_t' overlap at .2000 " || ov_ok=0
if [ $ov_ok -eq 1 ]; then
    echo "SUCCESS: overlapping symbols warn on the final addresses only"
    passed=$((passed + 1))
else
    echo "FAIL: ln45 overlap warning ($(head -2 $ov/t.log))"
    failed=$((failed + 1))
fi

echo "Testing TailDedup with .zar blocks (Issue #327)..."
# identical tails of two procs with .zar blocks read each proc's own
# base-page bytes after linking: not merged; without .zar they are
TD=$($AS -c -O2 -Roptimizer src/test-resources/test_taildedup_zar.s45 -o build/test/test_taildedup_zar.o45 2>&1)
if ! grep -q "asm:27: \[tail-dedup" <<< "$TD" && grep -q "asm:46: \[tail-dedup\]" <<< "$TD"; then
    echo "SUCCESS: tails reading a proc's own .zar bytes stay apart; others merge"
    passed=$((passed + 1))
else
    echo "FAIL: TailDedup with .zar ($(grep tail-dedup <<< "$TD" | tr '\n' ';'))"
    failed=$((failed + 1))
fi

echo "Testing .zar addresses in bbs / bbr / smb / rmb (#935)..."
# bbr7 $84, @x: the branch target no part of the byte's operand, the byte
# relocated like sta / smb / rmb's
$AS -c src/test-resources/test_zar_bitops.s45 -o build/test/test_zar_bitops.o45 >/dev/null 2>&1
ZR=$(./bin/nm45 -r build/test/test_zar_bitops.o45 2>&1)
if [ "$(grep -c 'R_LOWX *EXTERN *f__zar' <<< "$ZR")" = 5 ] && grep -q '^ *0005 ' <<< "$ZR" && grep -q '^ *000C ' <<< "$ZR"; then
    echo "SUCCESS: .zar bytes relocated in bbs / bbr / smb / rmb"
    passed=$((passed + 1))
else
    echo "FAIL: .zar in bbs / bbr ($(tr '\n' ';' <<< "$ZR"))"
    failed=$((failed + 1))
fi

echo "Testing bbs / bbr out of range (#948)..."
# a far target: the opposite test (bbs <-> bbr) skipping 3 bytes, then a
# 16-bit bra to it; a near one stays bbs; no wrapped 8-bit offset
$AS -c src/test-resources/test_bbs_range.s45 -o build/test/test_bbs_range.o45 >/dev/null 2>&1
BR=$(./bin/objdump45 -d build/test/test_bbs_range.o45 2>&1)
if grep -qE '0000:\s+7f 30 03\s+bbr7' <<< "$BR" && grep -qE '0003:\s+83 d2 00\s+bra\s+\$00d7' <<< "$BR" &&
   grep -qE 'af 31 03\s+bbs2' <<< "$BR" && grep -qE '83 2d ff\s+bra\s+\$0000' <<< "$BR" &&
   grep -qE '8f 32 fd\s+bbs0' <<< "$BR"; then
    echo "SUCCESS: bbs / bbr out of range: the opposite test over a 16-bit bra"
    passed=$((passed + 1))
else
    echo "FAIL: bbs / bbr out of range ($(grep -E 'bb[rs]|bra' <<< "$BR" | tr -s ' \t' ' ' | tr '\n' ';'))"
    failed=$((failed + 1))
fi

echo "Testing that jump threading keeps a label only a bbs / bbr names (Issue #972)..."
# test_tgi_bitplane_xemu.c (stack convention) has a far bbs7 to the label
# before its function's RTS: jump threading took the label for unused (it
# looked in operands, not a bbs's target), dropped it and the RTS, and the
# bbs went past the function's end. Every label a bbs / bbr names is kept.
BL=build/test/test_bbs_label
rm -rf "$BL" && mkdir -p "$BL"
if (cd "$BL" && ../../../bin/cc45 -O2 -c -fno-zpcall --save-temps ../../../src/test-resources/test_tgi_bitplane_xemu.c -o t.o45 >/dev/null 2>&1) &&
   $AS -O2 -c $(ls "$BL"/temp_*.s45 | grep -v '\.trial') -o "$BL/t2.o45" -L "$BL/t2.lst" >/dev/null 2>&1; then
    missing=""
    for l in $(grep -oE 'bb[rs][0-7] +\$[0-9A-Fa-f]+, *@[A-Za-z0-9_]+' $(ls "$BL"/temp_*.s45 | grep -v '\.trial') | grep -oE '@[A-Za-z0-9_]+$' | sort -u); do
        grep -qE "^[0-9a-f]+: +$l:" "$BL/t2.lst" || missing="$missing $l"
    done
    if [ -z "$missing" ]; then
        echo "SUCCESS: every label a bbs / bbr names is kept"
        passed=$((passed + 1))
    else
        echo "FAIL: labels a bbs / bbr names were dropped:$missing"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: test_tgi_bitplane_xemu.c did not compile / assemble for the bbs label check"
    failed=$((failed + 1))
fi

echo "Testing TailDedup with data after a jsr (Issue #796)..."
# two tails differing only in the .word after their jsr stay apart; tails
# without data merge
TD=$($AS -c -O2 -Roptimizer src/test-resources/test_taildedup_data.s45 -o build/test/test_taildedup_data.o45 2>&1)
if ! grep -q "asm:22: \[tail-dedup" <<< "$TD" && grep -q "asm:42: \[tail-dedup\]" <<< "$TD"; then
    echo "SUCCESS: tails with different data after a jsr stay apart; others merge"
    passed=$((passed + 1))
else
    echo "FAIL: TailDedup with data ($(grep tail-dedup <<< "$TD" | tr '\n' ';'))"
    failed=$((failed + 1))
fi

echo "Testing a BRA to an RTS that a conditional branch skips (#820)..."
# bmi @t / bra @e / @t: ... @e: rts is bpl @e (branch inversion, 2 bytes),
# not bmi @t / rts (jump-rts, 1 byte); a BRA to an RTS not skipped by a
# branch is still an RTS
cat > build/test/jump_rts_skip.s45 <<'EOF'
        * = $2000
f:      lda $02
        bmi t
        bra e
t:      lda #1
        sta $03
e:      rts
g:      lda $04
        beq q
        lda #2
        bra e2
q:      lda #3
        sta $05
e2:     rts
EOF
JR=$($AS -O2 -Roptimizer build/test/jump_rts_skip.s45 -o build/test/jump_rts_skip.bin 2>&1)
if grep -q "asm:3: \[branch-invert\]" <<< "$JR" && grep -q "asm:11: \[jump-rts\]" <<< "$JR" &&
   ! grep -q "asm:4: \[jump-rts\]" <<< "$JR" &&
   [ "$(xxd -p build/test/jump_rts_skip.bin | tr -d '\n')" = "a5021004a901850360a504f003a90260a903850560" ]; then
    echo "SUCCESS: a skipped BRA to an RTS is inverted into the branch; others become an RTS"
    passed=$((passed + 1))
else
    echo "FAIL: BRA to an RTS skipped by a branch ($(grep -E 'jump-rts|branch-invert' <<< "$JR" | tr '\n' ';'))"
    failed=$((failed + 1))
fi

echo "Testing a load that only re-sets N/Z (#821)..."
# dec $30 / lda $30 / bne: the lda goes when A is not read after and every
# path into it has N/Z from $30 (a label's entry path too: lda #8 / sta $30 /
# bra; dex / txa with ldx #8 / bra); kept with A read after, a path whose
# flags are another value's, inw (Z of the word), an I/O address
FR=$($AS -c -O2 -Roptimizer src/test-resources/test_flag_reload.s45 -o build/test/test_flag_reload.o45 2>&1 |
     grep -o 'asm:[0-9]*: \[flag-reload\]' | sort | tr '\n' ' ')
if [ "$FR" = "asm:57: [flag-reload] asm:67: [flag-reload] asm:8: [flag-reload] " ]; then
    echo "SUCCESS: N/Z reloads removed only where every path has the flags already and the register is dead"
    passed=$((passed + 1))
else
    echo "FAIL: N/Z reloads (#821): $FR"
    failed=$((failed + 1))
fi

echo "Testing stores not merged into stq while N/Z are read after them..."
# stq is neg / neg / sta: its prefix sets N and Z from A (xemu): sta / stx /
# sty / stz then bmi keep the four stores (line 10), merged when no flags are
# read (line 21)
SQ=$($AS -c -O2 -Roptimizer src/test-resources/test_stq_flags.s45 -o build/test/test_stq_flags.o45 2>&1 | grep -o 'asm:[0-9]*: \[quad\]' | tr '\n' ' ')
if [ "$SQ" = "asm:21: [quad] " ]; then
    echo "SUCCESS: stq only where the flags before it are not read"
    passed=$((passed + 1))
else
    echo "FAIL: stores merged into stq with N/Z read after ($SQ)"
    failed=$((failed + 1))
fi

echo "Testing a constant stored from the register that holds it, any register (#1138)..."
# test_const_store.s45 (from #1138): the load goes in _fires (line 11), _qafter
# (38) and _byRts (58); not in _readA, _flags, _qbefore, _quad, _retx, _label
CS=$($AS -c -O2 -Roptimizer src/test-resources/test_const_store.s45 -o build/test/test_const_store.o45 2>&1 |
     grep -o 'asm:[0-9]*: \[const-store\] LD[AXYZ] #[0-9]* eliminated' | sed 's/: .*//' | sort | tr '\n' ' ')
if [ "$CS" = "asm:11 asm:38 asm:58 " ]; then
    echo "SUCCESS: a constant's load goes when its stores can use a register that holds it (#1138)"
    passed=$((passed + 1))
else
    echo "FAIL: constant stores from another register (#1138): $CS"
    failed=$((failed + 1))
fi

echo "Testing relocatable operands beside a .zpsym range (Issue #660)..."
# an operand naming an extern or a label of a relocatable segment keeps its
# offset, whatever its value before linking: with .zpsym _zs, $90, 7,
# lda _area+149 ($95 before linking) was assembled as _area+5. A plain
# number in the range is still the variable's
mkdir -p build/test/zp660
printf '    .extern _area\n    .extern _zs\n    .zpsym _zs, $90, 7\n    .segment "bss"\nbuf: .res 200\n    .code\nf:  lda _area+149\n    lda _area+$92\n    lda buf+$94\n    lda $92\n    rts\n' > build/test/zp660/t.s45
if $AS -c build/test/zp660/t.s45 -o build/test/zp660/t.o45 >/dev/null 2>&1 &&
   D=$(./bin/objdump45 -d build/test/zp660/t.o45) &&
   grep -q 'ad 95 00 .*<_area+149>' <<< "$D" && grep -q 'ad 92 00 .*<_area+146>' <<< "$D" &&
   grep -q 'ad 94 00 .*<BSS+\$94>' <<< "$D" && grep -q 'a5 02 .*<_zs+2>' <<< "$D"; then
    echo "SUCCESS: an extern's or a label's operand keeps its offset next to a .zpsym range"
    passed=$((passed + 1))
else
    echo "FAIL: a relocatable operand taken for a .zpsym variable: $(./bin/objdump45 -d build/test/zp660/t.o45 2>&1 | grep lda | tr '\n' ';')"
    failed=$((failed + 1))
fi

echo "Testing what a minimal C program links (Issue #322)..."
# crt0 no longer carries __basic_call and __rom_call: library members of
# their own, linked only by programs that use them
printf 'int main(void) { return 0; }\n' > build/test/min322.c
if ./bin/cc45 -O2 -c build/test/min322.c -o build/test/min322.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -M build/test/min322.map -o build/test/min322.prg build/test/min322.o45 lib/build/c45.lib >/dev/null 2>&1 &&
   ! grep -qE "asm_(rom_call|basic_call)\.o45" build/test/min322.map; then
    echo "SUCCESS: a minimal program links neither __rom_call nor __basic_call"
    passed=$((passed + 1))
else
    echo "FAIL: a minimal program links __rom_call or __basic_call ($(grep -oE 'asm_(rom_call|basic_call)' build/test/min322.map | tr '\n' ' '))"
    failed=$((failed + 1))
fi

echo "Testing a used .extern in a flat program..."
# no linker resolves it: an error (it would be $0000); declared but unused is fine,
# and -c keeps it as an import
printf '.extern _used, _unused\n* = $2000\n    jsr _used\n    rts\n' > build/test_flat_extern.s45
if $AS build/test_flat_extern.s45 -o build/test_flat_extern.bin 2>&1 | grep -q "'_used' is .extern but no linker resolves it" &&
   ! $AS build/test_flat_extern.s45 -o build/test_flat_extern.bin >/dev/null 2>&1 &&
   ! $AS build/test_flat_extern.s45 -o build/test_flat_extern.bin 2>&1 | grep -q "_unused" &&
   $AS -c build/test_flat_extern.s45 -o build/test_flat_extern.o45 >/dev/null 2>&1; then
    echo "SUCCESS: a used .extern in a flat program is an error"
else
    echo "FAIL: a used .extern in a flat program should be an error (and only that one)"
    failed=$((failed + 1))
fi

# Unknown directives are ignored with a warning (once per line); a known one
# in upper case, #include, conditional assembly and .asciiz get a hint
cat > build/test_unknown_dir.s45 << 'EOF'
    .org $2000
    .bogus 1
    .BYTE 1
    .if 1
    .asciiz "x"
    .byte 2
EOF
OUT=$($AS build/test_unknown_dir.s45 -o build/test_unknown_dir.bin 2>&1)
if echo "$OUT" | grep -q "2:5: warning: unknown directive '.bogus' is ignored" &&
   echo "$OUT" | grep -q "directives are lower case: '.byte'" &&
   echo "$OUT" | grep -q "ca45 has no conditional assembly" &&
   echo "$OUT" | grep -q "use .ascii" &&
   [ "$(echo "$OUT" | grep -c 'unknown directive')" = "4" ] &&
   [ "$(xxd -p build/test_unknown_dir.bin)" = "02" ]; then
    echo "SUCCESS: unknown directives warn and are ignored"
    passed=$((passed + 1))
else
    echo "FAIL: unknown directive warnings ($OUT)"
    failed=$((failed + 1))
fi

# A simulated instruction that can't relocate an address in a relocatable
# segment is an error with -c, not a wrong address
cat > build/test_simop_reloc.s45 << 'EOF'
        .data
_w:     .word 5
        .code
proc _f
        neg.16 _w
endproc
EOF
OUT=$($AS -c build/test_simop_reloc.s45 -o build/test_simop_reloc.o45 2>&1)
if [ $? -ne 0 ] && echo "$OUT" | grep -q "'neg.16' can't relocate '_w'"; then
    echo "SUCCESS: a simulated instruction without a relocation for its operand is an error"
    passed=$((passed + 1))
else
    echo "FAIL: simulated instruction relocation check ($OUT)"
    failed=$((failed + 1))
fi

# Sections (.function_sections / -ffunction-sections): one per proc and
# .split; merged when tied without a relocation; references where a
# relocation's value does not say which section it targets
SD=build/test_sections
mkdir -p $SD
sec_check() {   # sec_check <name> <expected nm45 -S lines (grep -F patterns)>... ; reads $SD/<name>.s45
    local n=$1; shift
    local out
    if ! out=$($AS -c $SD/$n.s45 -o $SD/$n.o45 2>&1 && ./bin/nm45 -S $SD/$n.o45 2>&1); then
        echo "FAIL: sections $n ($out)"; failed=$((failed + 1)); return
    fi
    for p in "$@"; do
        if ! grep -qF -- "$p" <<< "$out"; then
            echo "FAIL: sections $n: missing '$p'"; echo "$out" | sed 's/^/    /'; failed=$((failed + 1)); return
        fi
    done
    echo "SUCCESS: sections $n"; passed=$((passed + 1))
}
printf '        .code\nproc _a\n        lda #1\nendproc\n' > $SD/none.s45
sec_check none "No sections"
cat > $SD/base.s45 << 'EOF'
        .function_sections
        .code
proc _a
        lda #1
endproc
proc _b
        lda #2
endproc
        .align 256
proc _c
        .keep
        lda #3
endproc
EOF
sec_check base "Sections (3)" "00000000         3      1  _a" "00000003         3      1  _b" "00000100         3    256  _c  [keep]"
cat > $SD/branch.s45 << 'EOF'
        .function_sections
        .code
proc _a
        lda #1
        beq _b
        bne *+3
endproc
proc _b
        lda #2
endproc
proc _c
        lda #3
endproc
EOF
sec_check branch "Sections (2)" "00000000        10      1  _a" "_c"
cat > $SD/fall.s45 << 'EOF'
        .function_sections
        .code
        .split "x"
_x:     lda #1
        .split "y"
_y:     lda #2
        rts
        .split "z"
_z:     rts
EOF
sec_check fall "Sections (2)" "00000000         5      1  x" "00000005         1      1  z"
# a hex number in an operand with a '-' (the label-difference scan once
# stopped at the '$' and never returned)
cat > $SD/hexminus.s45 << 'EOF'
        .function_sections
        .code
proc _a
        sbc #$41 - 10
        lda #$FF-$0F
endproc
EOF
if timeout 10 $AS -c $SD/hexminus.s45 -o $SD/hexminus.o45 > /dev/null 2>&1 &&
   ./bin/nm45 -S $SD/hexminus.o45 2>&1 | grep -qF "_a"; then
    echo "SUCCESS: sections hexminus"; passed=$((passed + 1))
else
    echo "FAIL: sections hexminus (a hex number in an operand with '-': ca45 hung or failed)"; failed=$((failed + 1))
fi
# #sym of an external symbol: a low-byte relocation, as #<sym (it
# assembled as #0 without one)
printf '    .extern ext\n    .code\nproc _f\n    lda #ext\n    rts\nendproc\n' > $SD/immext.s45
if $AS -c $SD/immext.s45 -o $SD/immext.o45 >/dev/null 2>&1 &&
   ./bin/nm45 -r $SD/immext.o45 2>&1 | grep -q "0001  R_LOWX      EXTERN  ext"; then
    echo "SUCCESS: #extern immediate relocated"; passed=$((passed + 1))
else
    echo "FAIL: #extern immediate relocated ($(./bin/nm45 -r $SD/immext.o45 2>&1 | head -3))"; failed=$((failed + 1))
fi
# A relocatable address's bytes loaded, stored in zero page and compared
# (cmp.16 reads them back as immediates): the high byte's relocation keeps
# the address's low byte ($1B), which the linker needs for the carry
cat > $SD/relochi.s45 << 'EOF'
        .code
proc _f
        lda #<buf
        sta $0a
        lda #>buf
        sta $0b
        lda #0
        ldx #0
        cmp.16 .AX, $0a
        rts
endproc
        .data
        .res $1b
buf:    .byte 0
EOF
if $AS -c $SD/relochi.s45 -o $SD/relochi.o45 >/dev/null 2>&1 &&
   ./bin/nm45 -r $SD/relochi.o45 2>&1 | grep -q "R_HIGH      DATA    extra=\$1B" &&
   ! ./bin/nm45 -r $SD/relochi.o45 2>&1 | grep -q "R_HIGH      DATA    extra=\$00"; then
    echo "SUCCESS: forwarded high-byte relocation keeps the low byte"; passed=$((passed + 1))
else
    echo "FAIL: forwarded high-byte relocation keeps the low byte ($(./bin/nm45 -r $SD/relochi.o45 2>&1 | tr '\n' ' '))"; failed=$((failed + 1))
fi
# A reference from the code segment into a later text sub-segment ("far":
# cc45 __far functions) holds the target's offset in the merged text, and a
# call into another segment stays a JSR (a relative BSR would break when the
# linker places the segments apart)
printf '        .code\nproc _f\n        jsr target\n        lda #<target\n        ldx #>target\n        rts\nendproc\n        .segment "far"\ntarget: rts\n' > $SD/segref.s45
if $AS -c $SD/segref.s45 -o $SD/segref.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d $SD/segref.o45 2>&1 | grep -q "jsr	\$0008" &&
   ./bin/objdump45 -d $SD/segref.o45 2>&1 | grep -q "lda	#\$08"; then
    echo "SUCCESS: references into a later text sub-segment"; passed=$((passed + 1))
else
    echo "FAIL: references into a later text sub-segment ($(./bin/objdump45 -d $SD/segref.o45 2>&1 | grep -E 'jsr|bsr|lda' | tr '\n' ' '))"; failed=$((failed + 1))
fi
# Link-time symbols: an .extern only in a form a relocation holds (sym,
# sym +/- n, <sym, >sym) and never where its value is needed while
# assembling; data after a return is emitted; a weak absolute symbol the code
# used cannot be given another value at link time (ln45 refuses it)
lterr=0
for body in '.res ext' '        lda #ext*3' '        .word ext/2' 'v = ext+1'; do
    printf '        .code\n.extern ext\n%s\n        rts\n' "$body" > $SD/lt.s45
    if $AS -c $SD/lt.s45 -o $SD/lt.o45 >/dev/null 2>&1; then lterr=1; echo "  (accepted: $body)"; fi
done
printf '        .code\n.global _start\n.extern ext\n_start:\n        ldx #>ext+1\n        lda #<ext\n        lda ext,x\n        rts\n        .word ext+4\n' > $SD/lt1.s45
printf '        .code\n.global ext\next = $1234\n' > $SD/lt2.s45
printf '        .code\n.global _start\n.weak wv\nwv = $12\n_start: lda #<wv\n        rts\n' > $SD/lt3.s45
printf '        .code\n.global _main2\n.weak wv\nwv = 7\n_main2: rts\n' > $SD/lt4.s45
printf '        .code\n.global wv\nwv = $3456\n' > $SD/lt5.s45
if [ $lterr = 0 ] &&
   $AS -c $SD/lt1.s45 -o $SD/lt1.o45 >/dev/null 2>&1 && $AS -c $SD/lt2.s45 -o $SD/lt2.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/lt12.prg $SD/lt1.o45 $SD/lt2.o45 >/dev/null 2>&1 &&
   [ "$(xxd -s 2 -p $SD/lt12.prg)" = "a212a934bd3412603812" ] &&
   $AS -c $SD/lt3.s45 -o $SD/lt3.o45 >/dev/null 2>&1 && $AS -c $SD/lt4.s45 -o $SD/lt4.o45 >/dev/null 2>&1 &&
   $AS -c $SD/lt5.s45 -o $SD/lt5.o45 >/dev/null 2>&1 &&
   ! ./bin/ln45 -prg -t 2000 -o $SD/lt35.prg $SD/lt3.o45 $SD/lt5.o45 2>&1 | grep -q "^Linked" &&
   ./bin/ln45 -prg -t 2000 -o $SD/lt35.prg $SD/lt3.o45 $SD/lt5.o45 2>&1 | grep -q "is weak in .*assembled with its value there (\$12)" &&
   ./bin/ln45 -prg -t 2000 -o $SD/lt45.prg $SD/lt4.o45 $SD/lt5.o45 >/dev/null 2>&1; then
    echo "SUCCESS: link-time symbols: relocatable forms only, data after rts, weak values kept"; passed=$((passed + 1))
else
    echo "FAIL: link-time symbols: relocatable forms only, data after rts, weak values kept ($(xxd -s 2 -p $SD/lt12.prg 2>/dev/null))"; failed=$((failed + 1))
fi
cat > $SD/diff.s45 << 'EOF'
        .function_sections
        .code
        .split "a"
_a:     lda #1
_a_end: rts
        .split "b"
_b:     rts
        .split "c"
_c:     rts
        .data
len:    .word _a_end - _b
EOF
sec_check diff "Sections (2)" "00000000         4      1  a" "00000004         1      1  c"
cat > $SD/ref.s45 << 'EOF'
        .function_sections
        .global _main
        .code
proc _main
        lda _t1+3
        lda _t2
endproc
        .data
        .split "t1"
_t1:    .byte 1, 2, 3
        .split "t2"
_t2:    .byte 4
EOF
sec_check ref "Sections (3)" "DATA  00000000         3      1  t1" "DATA  00000003         1      1  t2" "text reloc at 00000001 -> section 1 t1"
cat > $SD/resid.s45 << 'EOF'
        .function_sections
        .code
helper: inx
        rts
proc _a
        bra helper
endproc
proc _b
        rts
endproc
EOF
sec_check resid "Sections (1)" "00000004         1      1  _b"
cat > $SD/into.s45 << 'EOF'
        .function_sections
        .code
        lda #1
proc _a
        rts
endproc
proc _b
        rts
endproc
EOF
sec_check into "Sections (1)" "00000003         1      1  _b"
cat > $SD/dalign.s45 << 'EOF'
        .function_sections
        .data
        .byte 0
        .split "a"
_a:     .byte 1
        .align 16
        .split "v"
_v:     .word 2
        .bss
        .split "b"
_b:     .res 3
EOF
sec_check dalign "Sections (3)" "DATA  00000001        15      1  a" "DATA  00000010         2     16  v" "BSS   00000000         3      1  b"
# .ref: a section needs a symbol without a relocation; ln45 links the
# symbol's definition only when the section is kept
cat > $SD/refuser.s45 << 'EOF'
        .function_sections
        .global _a, _b
        .code
proc _a
        .ref _needed
        rts
endproc
proc _b
        rts
endproc
EOF
sec_check refuser "Sections (2)" "section 0 _a needs _needed"
printf '        .global _needed\n        .code\n_needed: rts\n' > $SD/needed.s45
printf '        .global _main\n        .extern %s\n        .code\n_main:  jsr %s\n        rts\n' _a _a > $SD/usea.s45
printf '        .global _main\n        .extern %s\n        .code\n_main:  jsr %s\n        rts\n' _b _b > $SD/useb.s45
rm -f $SD/ref.lib
if $AS -c $SD/needed.s45 -o $SD/needed.o45 >/dev/null 2>&1 &&
   $AS -c $SD/usea.s45 -o $SD/usea.o45 >/dev/null 2>&1 && $AS -c $SD/useb.s45 -o $SD/useb.o45 >/dev/null 2>&1 &&
   ./bin/ar45 c $SD/ref.lib $SD/refuser.o45 $SD/needed.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -m -o $SD/usea.prg $SD/usea.o45 $SD/ref.lib 2>&1 | grep -q '_needed' &&
   ! ./bin/ln45 -prg -t 2000 -m -o $SD/useb.prg $SD/useb.o45 $SD/ref.lib 2>&1 | grep -q '_needed'; then
    echo "SUCCESS: .ref links its symbol only with the section that needs it"
    passed=$((passed + 1))
else
    echo "FAIL: .ref"
    failed=$((failed + 1))
fi
# .linkif name ... .endlinkif (#1264): a section ln45 keeps only when another
# object defines name; dropped, the code after it moves up, and a label at
# its start (here _out, jumped to) is the code after it
cat > $SD/li.s45 << 'EOF'
        .global __start
        .weak _hook
        .extern _main
        .segment "init"
__start:
.linkif _hook
        jsr _hook
.endlinkif
        jsr _main
_out:
.linkif _hook
        jsr _hook
.endlinkif
        rts
_hook:  rts
_back:  jmp _out
EOF
sec_check li "Sections (2)" "00000000         3      1  linkif._hook  [linkif _hook]" "00000006         3      1  linkif._hook  [linkif _hook]"
printf '        .global _main\n        .code\n_main:  rts\n' > $SD/li_m.s45
printf '        .global _hook\n        .code\n_hook:  rts\n' > $SD/li_h.s45
if $AS -c $SD/li_m.s45 -o $SD/li_m.o45 >/dev/null 2>&1 && $AS -c $SD/li_h.s45 -o $SD/li_h.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/li_a.prg $SD/li.o45 $SD/li_m.o45 >/dev/null 2>&1 &&
   [ "$(xxd -s 2 -p $SD/li_a.prg)" = "20082060604c032060" ] &&
   ./bin/ln45 -prg -t 2000 -o $SD/li_b.prg $SD/li.o45 $SD/li_m.o45 $SD/li_h.o45 >/dev/null 2>&1 &&
   [ "$(xxd -s 2 -p $SD/li_b.prg)" = "200f20200e20200f2060604c06206060" ]; then
    echo "SUCCESS: .linkif: its section dropped without the name (the code after it moved up), kept with it"; passed=$((passed + 1))
else
    echo "FAIL: .linkif: $(xxd -s 2 -p $SD/li_a.prg 2>/dev/null) / $(xxd -s 2 -p $SD/li_b.prg 2>/dev/null)"; failed=$((failed + 1))
fi
# no relative branch over a .linkif section (dropping it would change the
# distance); .endlinkif needs a .linkif; a label's low byte (#<_t: R_LOWX,
# its address whole) follows the code's move, residual on both sides
printf '        .weak _hook\n        .segment "init"\n_s:     bne _e\n.linkif _hook\n        jsr _hook\n.endlinkif\n_e:     rts\n_hook:  rts\n' > $SD/li_br.s45
printf '        .segment "init"\n.endlinkif\n        rts\n' > $SD/li_end.s45
printf '        .weak _hook\n        .segment "init"\n_s:     inx\n.linkif _hook\n        jsr _hook\n.endlinkif\n        lda #<_t\n        ldx #>_t\n        rts\n_hook:  rts\n_t:     .byte 0\n' > $SD/li_lo.s45
if $AS -c $SD/li_br.s45 -o $SD/li_br.o45 2>&1 | grep -q "a relative branch over or into the .linkif section '_hook'" &&
   $AS -c $SD/li_end.s45 -o $SD/li_end.o45 2>&1 | grep -q ".endlinkif without .linkif" &&
   $AS -c $SD/li_lo.s45 -o $SD/li_lo.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/li_lo.prg $SD/li_lo.o45 >/dev/null 2>&1 && [ "$(xxd -s 2 -p $SD/li_lo.prg)" = "e8a907a220606000" ]; then
    echo "SUCCESS: .linkif: no branch over it, .endlinkif alone, a label's bytes after a dropped one"; passed=$((passed + 1))
else
    echo "FAIL: .linkif errors / bytes ($(xxd -s 2 -p $SD/li_lo.prg 2>/dev/null))"; failed=$((failed + 1))
fi
# .linkif inside a proc, the weak default in a library member of its own
# (as <net.h>'s hooks): the call goes when only the weak default is linked
# (its member and the unused _g with it), stays with a strong definition;
# the proc's two parts around it are kept together
cat > $SD/lip.s45 << 'EOF'
        .extern _hook
        .global _f, _g
        .code
proc _f
        lda #1
.linkif _hook
        jsr _hook
.endlinkif
        sta $c0c0
endproc
proc _g
        rts
endproc
EOF
printf '        .weak _hook\n        .global _hook\n        .code\n_hook:  rts\n' > $SD/lip_w.s45
printf '        .global _hook\n        .code\n_hook:  inx\n        rts\n' > $SD/lip_h.s45
printf '        .global _main\n        .extern _f\n        .code\n_main:  jsr _f\n        rts\n' > $SD/lip_m.s45
rm -f $SD/lip.lib
if $AS -c -ffunction-sections $SD/lip.s45 -o $SD/lip.o45 >/dev/null 2>&1 &&
   ./bin/nm45 -S $SD/lip.o45 | grep -qF "00000002         3      1  linkif._hook  [linkif _hook]" &&
   $AS -c $SD/lip_w.s45 -o $SD/lip_w.o45 >/dev/null 2>&1 && $AS -c $SD/lip_h.s45 -o $SD/lip_h.o45 >/dev/null 2>&1 &&
   $AS -c $SD/lip_m.s45 -o $SD/lip_m.o45 >/dev/null 2>&1 &&
   ./bin/ar45 c $SD/lip.lib $SD/lip.o45 $SD/lip_w.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/lip_a.prg $SD/lip_m.o45 $SD/lip.lib >/dev/null 2>&1 &&
   [ "$(xxd -s 2 -p $SD/lip_a.prg)" = "4c0320a9018dc0c060" ] &&
   ./bin/ln45 -prg -t 2000 -o $SD/lip_b.prg $SD/lip_m.o45 $SD/lip_h.o45 $SD/lip.lib >/dev/null 2>&1 &&
   [ "$(xxd -s 2 -p $SD/lip_b.prg)" = "4c0520e860a9012003208dc0c060" ]; then
    echo "SUCCESS: .linkif in a proc: dropped with only a weak default linked, kept with a strong one"; passed=$((passed + 1))
else
    echo "FAIL: .linkif in a proc: $(xxd -s 2 -p $SD/lip_a.prg 2>/dev/null) / $(xxd -s 2 -p $SD/lip_b.prg 2>/dev/null)"; failed=$((failed + 1))
fi
# -ffunction-sections does the same as the directive; a sectioned object
# links to the same program as without sections (ln45 does not drop yet)
grep -v function_sections $SD/ref.s45 > $SD/ref_plain.s45
if $AS -c -ffunction-sections $SD/ref_plain.s45 -o $SD/ref_flag.o45 >/dev/null 2>&1 &&
   cmp -s $SD/ref.o45 $SD/ref_flag.o45 &&
   $AS -c $SD/ref_plain.s45 -o $SD/ref_plain.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/ref.prg $SD/ref.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 2000 -o $SD/ref_plain.prg $SD/ref_plain.o45 >/dev/null 2>&1 &&
   cmp -s $SD/ref.prg $SD/ref_plain.prg; then
    echo "SUCCESS: -ffunction-sections as the directive; sectioned objects link unchanged"
    passed=$((passed + 1))
else
    echo "FAIL: -ffunction-sections / linking a sectioned object"
    failed=$((failed + 1))
fi
# Code before any .segment and after .segment "code" is one text
# sub-segment (#468): ln45 drops an unused .split piece of either part
cat > $SD/defcode.s45 << 'EOF2'
    .split "_a1"
.global _a1
_a1: rts
.segment "bss"
v1: .res 1
.segment "code"
    .split "b1"
.global b1
b1: lda v1
    rts
EOF2
printf 'extern void a1(void); int main(void){a1();return 0;}\n' > $SD/defcode_main.c
rm -f $SD/defcode.lib
if $AS -c -ffunction-sections $SD/defcode.s45 -o $SD/defcode.o45 >/dev/null 2>&1 &&
   ./bin/ar45 c $SD/defcode.lib $SD/defcode.o45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -c $SD/defcode_main.c -o $SD/defcode_main.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -M $SD/defcode.map -o $SD/defcode.prg $SD/defcode_main.o45 $SD/defcode.lib lib/build/c45.lib >/dev/null 2>&1 &&
   grep -q "defcode.o45): b1 (4 bytes)" $SD/defcode.map && grep -qE '^\s+\$[0-9A-F]+\s+_a1\b' $SD/defcode.map; then
    echo "SUCCESS: an unused .split piece after .segment \"code\" is dropped"
    passed=$((passed + 1))
else
    echo "FAIL: .split pieces in the default segment and \"code\" (#468)"
    failed=$((failed + 1))
fi
# A jmp to a near label in another section stays a jmp, a branch to a jmp
# is not retargeted into another section: a relative branch between two
# sections would tie every section between them together (b1 kept unused)
cat > $SD/secjmp.s45 << 'EOF2'
    .split "_a1"
.global _a1
_a1: lda $10
    beq x1
    jmp b2
x1: lda $11
    beq x2
    rts
x2: jmp b2
    .split "b1"
.global b1
b1: lda #1
    rts
    .split "b2"
.global b2
b2: lda #2
    rts
EOF2
rm -f $SD/secjmp.lib
if $AS -c -ffunction-sections $SD/secjmp.s45 -o $SD/secjmp.o45 >/dev/null 2>&1 &&
   ./bin/ar45 c $SD/secjmp.lib $SD/secjmp.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -M $SD/secjmp.map -o $SD/secjmp.prg $SD/defcode_main.o45 $SD/secjmp.lib lib/build/c45.lib >/dev/null 2>&1 &&
   grep -q "secjmp.o45): b1 (3 bytes)" $SD/secjmp.map && grep -qE '^\s+\$[0-9A-F]+\s+b2\b' $SD/secjmp.map; then
    echo "SUCCESS: no branch into another section (an unused section between is dropped)"
    passed=$((passed + 1))
else
    echo "FAIL: a jmp / branch into another section tied the sections between together"
    failed=$((failed + 1))
fi

# A compare with a character literal ('0' is $30) after a load is not the
# "cmp #0" the optimiser drops
printf '    .org $2000\n    lda $10\n    cmp #'"'"'0'"'"'\n    beq done\n    lda #1\ndone:\n    rts\n' > build/test_cmp_char.s45
$AS build/test_cmp_char.s45 -o build/test_cmp_char.bin >/dev/null 2>&1
if [ "$(xxd -p build/test_cmp_char.bin | head -c 12)" = "a510c930f002" ]; then
    echo "SUCCESS: cmp #'0' after a load is kept"
    passed=$((passed + 1))
else
    echo "FAIL: cmp #'0' after a load ($(xxd -p build/test_cmp_char.bin))"
    failed=$((failed + 1))
fi

# A forced direct mode with an indirect operand (lda.zp ($10),y) is an error,
# not a silently different instruction
printf '    .org $2000\n    lda.zp ($10),y\n    rts\n' > build/test_zp_indirect.s45
if out=$($AS build/test_zp_indirect.s45 -o build/test_zp_indirect.bin 2>&1); then
    echo "FAIL: lda.zp (\$10),y assembled"
    failed=$((failed + 1))
elif grep -q "can't take an indirect operand" <<< "$out"; then
    echo "SUCCESS: lda.zp (\$10),y is an error"
    passed=$((passed + 1))
else
    echo "FAIL: lda.zp (\$10),y: unexpected error: $(head -1 <<< "$out")"
    failed=$((failed + 1))
fi

# An address written with its leading zeros ($00D0) is absolute, $D0 base
# page (the relocated base page moves only the latter); a symbol (sta (ptr,x)
# with ptr = $fb) takes the base-page indirect form
printf '.org $2000\nptr = $fb\n sta $00D0\n sta $D0\n lda $00D0,x\n ldx $00D0,y\n sta (ptr,x)\n jmp (ptr)\n' > build/test_abs00.s45
if $AS build/test_abs00.s45 -o build/test_abs00.bin >/dev/null 2>&1 &&
   [ "$(xxd -p build/test_abs00.bin)" = "8dd00085d0bdd000bed00081fb6cfb00" ]; then
    echo "SUCCESS: \$00D0 is absolute, (sym,x) base page"
    passed=$((passed + 1))
else
    echo "FAIL: \$00D0 / (sym,x) ($(xxd -p build/test_abs00.bin 2>/dev/null))"
    failed=$((failed + 1))
fi

# A local label nothing refers to (left by branch inversion) is reached
# only by falling through: the reload after it goes; a label a branch
# reaches is a merge point: the load after it stays. cmp.16 keeps A/X. (The
# lda #0 sets the flags again: the reload's own N/Z must not reach the rts)
printf '.org $2000\n lda $32\n ldx $33\n cmp.16 .AX, #8192\n bcc @b\n bra @e\n@b:\n lda $32\n ldx $33\n sta $40\n stx $41\n sta $42\n stx $43\n@e:\n lda #0\n rts\n' > build/test_unref_label.s45
printf '.org $2000\n lda #1\n beq @x\n lda #2\n@x:\n lda #2\n sta $40\n rts\n' > build/test_merge_label.s45
$AS build/test_unref_label.s45 -o build/test_unref_label.bin >/dev/null 2>&1
$AS build/test_merge_label.s45 -o build/test_merge_label.bin >/dev/null 2>&1
U=$(xxd -p build/test_unref_label.bin | tr -d '\n'); M=$(xxd -p build/test_merge_label.bin | tr -d '\n')
if [ "$U" = "a532a633e020d002c900b0088540864185428643a90060" ] && [ "$M" = "a901f002a902a902854060" ]; then
    echo "SUCCESS: unreferenced labels keep register knowledge, merge points reset it"
    passed=$((passed + 1))
else
    echo "FAIL: label knowledge (unref $U, merge $M)"
    failed=$((failed + 1))
fi

# #<(sym+2) / #>(sym+2) in an object: relocated like #<sym+2 / #>sym+2
printf '    .segment "bss"\nbuf: .res 300\n    .segment "code"\n    lda #<(buf+2)\n    adc #>(buf+2)\n' > build/test_paren_reloc.s45
R=$($AS -c build/test_paren_reloc.s45 -o build/test_paren_reloc.o45 >/dev/null 2>&1 && ./bin/nm45 -r build/test_paren_reloc.o45)
if grep -q '0001  R_LOWX      BSS' <<< "$R" && grep -q '0003  R_HIGH      BSS     extra=\$02' <<< "$R"; then
    echo "SUCCESS: #<(sym+n) / #>(sym+n) are relocated"
    passed=$((passed + 1))
else
    echo "FAIL: parenthesized lo/hi relocations ($R)"
    failed=$((failed + 1))
fi

# -ffunction-sections: a proc with a SeqExtract routine (BSRs inserted by the
# optimizer) is a section of its own, so ln45 can drop it
cat > build/test_seqx_sec.s45 <<'END'
    .segment "code"
    proc f1
    lda #$11
    sta $3000
    lda #$22
    sta $3001
    lda #$11
    sta $3000
    lda #$22
    sta $3001
    lda #$11
    sta $3000
    lda #$22
    sta $3001
    endproc
    proc f2
    rts
    endproc
END
S=$($AS -c -ffunction-sections build/test_seqx_sec.s45 -o build/test_seqx_sec.o45 >/dev/null 2>&1 && ./bin/nm45 -S build/test_seqx_sec.o45)
if grep -q ' f1$' <<< "$S" && grep -q ' f2$' <<< "$S"; then
    echo "SUCCESS: a proc with a SeqExtract routine is its own section"
    passed=$((passed + 1))
else
    echo "FAIL: SeqExtract proc sections ($S)"
    failed=$((failed + 1))
fi

# The dead LDX #imm pass: Q instructions read X (Q is A:X:Y:Z): ldx #252 /
# stq $10 / ldx #0 keeps the 252 (it was removed: -1000 passed as $FFFF0018)
cat > build/test_deadldx.s45 << 'END'
    proc f
    lda #24
    ldx #252
    ldy #255
    ldz #255
    stq $10
    lda #70
    ldx #0
    sta $14
    rts
    endproc
END
D=$($AS -c build/test_deadldx.s45 -o build/test_deadldx.o45 >/dev/null 2>&1 && ./bin/objdump45 -d build/test_deadldx.o45)
if grep -q 'ldx.*#\$fc' <<< "$D"; then
    echo "SUCCESS: dead LDX: a Q store reads X"
    passed=$((passed + 1))
else
    echo "FAIL: dead LDX removed the ldx before stq ($D)"
    failed=$((failed + 1))
fi

# ... over branches and labels (#321): removed when every path writes X (and
# the N/Z flags) before reading it ($11: both arms load X; $12: ldax #v;
# $13: a loop's exit and its back edge both write X); kept when one path
# reads X ($21), when a branch reads the flags it set ($22), at a call or
# return ($23, $24), at a jump to a label not in the file ($25), at a
# label with an offset ($26), across a .segment ($27), at an X-indexed
# operand ($28)
cat > build/test_deadldx2.s45 << 'END'
    .extern far_label
    .global x1, x2, x3, k1, k2, k3, k4, k5, k6, k7, k8, tbl
    .segment "code"
    proc x1
    ldx #$11
    lda $10
    beq @a
    ldx #2
    bra @b
@a: ldx #3
@b: stx $20
    rts
    endproc
    proc x2
    ldx #$12
    sta $14
    ldax #tbl
    rts
    endproc
    proc x3
    ldx #$13
@l: lda $10
    ldx #4
    stx $21
    dec $10
    bne @l
    ldx #5
    rts
    endproc
    proc k1
    ldx #$21
    lda $10
    beq @a
    ldx #2
@a: stx $20
    rts
    endproc
    proc k2
    ldx #$22
    beq @a
    lda #1
@a: ldx #2
    rts
    endproc
    proc k3
    ldx #$23
    jsr x1
    ldx #0
    rts
    endproc
    proc k4
    lda #1
    ldx #$24
    rts
    endproc
    proc k5
    ldx #$25
    lda $10
    beq @n
    jmp far_label
@n: ldx #2
    rts
    endproc
    proc k6
    ldx #$26
    lda $10
    beq k6+2
    ldx #2
    rts
    endproc
    proc k7
    ldx #$27
    .segment "data"
    .byte 1
    .segment "code"
    ldx #2
    rts
    endproc
    proc k8
    ldx #$28
    lda tbl,x
    ldx #2
    rts
    endproc
tbl: .byte 0, 0
END
D=$($AS -c build/test_deadldx2.s45 -o build/test_deadldx2.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_deadldx2.o45)
dl_ok=1
for v in 11 12 13; do grep -q "ldx.*#\$$v\b" <<< "$D" && dl_ok=0; done
for v in 21 22 23 24 25 26 27 28; do grep -q "ldx.*#\$$v\b" <<< "$D" || dl_ok=0; done
if [ $dl_ok -eq 1 ]; then
    echo "SUCCESS: dead LDX over branches and labels: removed when dead on every path, kept otherwise"
    passed=$((passed + 1))
else
    echo "FAIL: dead LDX over branches and labels ($(grep 'ldx' <<< "$D" | tr -s ' \t' ' ' | tr '\n' ';'))"
    failed=$((failed + 1))
fi

# inq / deq on memory change it (#350): the lexer names them incq / decq,
# which the optimizer did not know, so a load of the byte after an in-place
# inq was taken as A's earlier value and dropped
cat > build/test_inq_mem.s45 << 'END'
    .segment "code"
proc _t
    ldz #0
    ldq [$30],z
    sta $38
    stx $39
    sty $3A
    stz $3B
    inq $38
    lda $38
    sta $40
    ldx $38
    deq $38
    ldx $38
    stx $41
    rts
endproc
END
D=$($AS -c build/test_inq_mem.s45 -o build/test_inq_mem.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_inq_mem.o45)
# (the ldx $38 right after lda $38: tax, the slot unchanged between, #1256)
if grep -q 'lda.*\$38' <<< "$D" && [ $(grep -cE 'ldx.*\$38|\btax\b' <<< "$D") -eq 2 ] &&
   grep -A1 'deq' <<< "$D" | grep -q 'ldx.*\$38'; then
    echo "SUCCESS: inq / deq on memory: the loads after them stay"
    passed=$((passed + 1))
else
    echo "FAIL: inq / deq on memory ($(grep -E 'inq|deq|lda|ldx' <<< "$D" | tr -s ' \t' ' ' | tr '\n' ';'))"
    failed=$((failed + 1))
fi

# Pass 1h (#350): base-page liveness in cc45 procs. Kept: a store a shared
# SeqExtract-style routine makes for its caller in another proc, stores
# reaching a merge label from two paths, a store before a computed goto
# (jmp $0000 with its operand modified). Changed: a byte reloaded after A
# was used is kept in Y (ldy / tya); a store overwritten on every path
# before any read goes.
cat > build/test_live.s45 << 'END'
    .segment "code"
    .global __rt
proc _a
    .var cc45.fp = 0
    lda $10
    bsr __rt
    ldy #0
    lda ($32),y
    sta $0400
    rts
endproc
proc _b
    .var cc45.fp = 0
    lda $11
    bne @x
    sta $3E
    bra @m
@x:
    lda #0
    sta $3E
@m:
    lda #7
    sta $0401
    lda $3E
    sta $0402
    lda $12
    sta $30
    lda #<@t
    sta @site+1
    lda #>@t
    sta @site+2
@site:
    jmp $0000
@t:
    lda $30
    sta $0403
    rts
__rt:
    ora #$30
    sta $32
    lda #$c0
    sta $33
    rts
endproc
proc _c
    .var cc45.fp = 0
    lda $13
    sta $36
    lda #9
    sta $0404
    lda $36
    sta $0405
    ldy #0
    lda $14
    sta $37
    beq @y
    lda #1
    sta $37
    bra @z
@y:
    lda #2
    sta $37
@z:
    lda $37
    sta $0406
    rts
endproc
END
D=$($AS -c build/test_live.s45 -o build/test_live.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_live.o45 | awk -F'\t' '{print $3, $4}')
lv_ok=1
grep -q 'sta \$32' <<< "$D" || lv_ok=0                      # the routine's store, read by _a
[ $(grep -c 'sta \$3e' <<< "$D") -eq 2 ] || lv_ok=0          # both paths' stores
grep -q 'lda \$3e' <<< "$D" || lv_ok=0                       # the load at the merge
grep -q 'sta \$30' <<< "$D" || lv_ok=0                       # before the computed goto
grep -q '^ldy \$13' <<< "$D" && grep -q '^tya' <<< "$D" || lv_ok=0 # $36 kept in Y (loaded there, #586)
grep -q 'sta \$36' <<< "$D" && lv_ok=0
[ $(grep -c 'sta \$37' <<< "$D") -le 2 ] || lv_ok=0          # the first store to $37 is dead (the
grep -q 'sta \$0406' <<< "$D" || lv_ok=0                     # others too once the merge holds A)
if [ $lv_ok -eq 1 ]; then
    echo "SUCCESS: base-page liveness: shared routines, merges, computed gotos kept; Y keeps a byte; dead stores go"
    passed=$((passed + 1))
else
    echo "FAIL: base-page liveness (#350): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# Loop registers (#827): cc45's .loop / .loop_vars name a loop's byte values;
# ca45 keeps each in a register the loop's code leaves alone. _p1: a counter
# in X (entered by a branch, read after the loop: stored there, which the
# register tracking then drops); _p2: X used by the loop, the counter in Y; a
# value only written there gets no register (#1272: no taz; A holds it after
# the loop, where its store and load go); _p3: X read after
# the loop, the counter in Y; _p4: a byte read by adc stays in memory, another
# goes to X; _p5: a loop with a call left as it is; _p6: an index loaded with
# ldy and read by lda tab,y kept in Y (the ldy goes; the store after the loop
# once, at the place both exits reach); _p7: the same index changed between
# its ldy and the lda tab,y: left in memory; _p8: Z, A dead where the loop
# is entered (lda b / taz, no pha / pla); _p9: a rotated loop's counter in Y
# set from a constant (ldy #0, the store dead), A holding Y already at the
# body (one tya); _p10: a constant start past an ldax (ldx #5), the ldax
# dead once its stores are (no lda #$34 / ldx #$12); _p8 again: no tza / taz
# pair and no dead tza before the bra, its test tza / cmp #10 a cpz #10 (A
# not read after it, #776); _p11: a rotated count down (dex / bne:
# no txa, its flags dex's)
cat > build/test_loopregs.s45 << 'END'
    .segment "code"
    .global _p1, _p2, _p3, _p4, _p5, _p6, _p7, _p8, _p9, _p10, _p11
proc _p1
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda #8
    sta $36
    bra @t
    .loop 1
@b:
    lda #1
    sta $0400
    dec $36
@t:
    lda $36
    bne @b
    .loop 0
    lda $36
    sta $0401
    rts
endproc
proc _p2
    .var cc45.fp = 0
    .loop_vars 1, $36, $37
    .loop 0
    lda #0
    sta $36
    sta $37
    .loop 1
@b:
    ldx #3
    lda $0500,x
    sta $37
    inc $36
    lda $36
    cmp #10
    bne @b
    .loop 0
    lda $37
    sta $0402
    rts
endproc
proc _p3
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda #0
    sta $36
    ldx #5
    .loop 1
@b:
    lda $36
    clc
    adc #1
    sta $36
    cmp #10
    bne @b
    .loop 0
    stx $0403
    rts
endproc
proc _p4
    .var cc45.fp = 0
    .loop_vars 1, $36, $38
    .loop 0
    lda #0
    sta $36
    sta $38
    .loop 1
@b:
    lda $38
    adc $36
    sta $38
    inc $36
    lda $36
    sta $36
    bne @b
    .loop 0
    lda $38
    sta $0404
    rts
endproc
proc _p5
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda #0
    sta $36
    .loop 1
@b:
    jsr _p1
    inc $36
    lda $36
    bne @b
    .loop 0
    rts
endproc
proc _p6
    .var cc45.fp = 0
    .loop_vars 1, $30
    .loop 0
    lda #0
    sta $30
    bra @t
    .loop 1
@b:
    ldy $30
    lda $0600,y
    cmp $10
    beq @x
    inc $30
@t:
    lda $30
    cmp #64
    bcc @b
    .loop 0
@x:
    lda $30
    sta $0405
    rts
endproc
proc _p7
    .var cc45.fp = 0
    .loop_vars 1, $30
    .loop 0
    lda #0
    sta $30
    .loop 1
@b:
    ldy $30
    inc $30
    lda $0600,y
    sta $0700,y
    lda $30
    cmp #64
    bcc @b
    .loop 0
    rts
endproc
proc _p8
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda $20
    sta $36
    lda $21
    sta $0410
    bra @t
    .loop 1
@b:
    ldx #1
    ldy #2
    stx $0411
    sty $0412
    inc $36
@t:
    lda $36
    cmp #10
    bcc @b
    .loop 0
    rts
endproc
proc _p9
    .var cc45.fp = 0
    .loop_vars 1, $30
    .loop 0
    lda #0
    sta $30
    bra @t
    .loop 1
@b:
    ldy $30
    lda $30
    sta $0600,y
    inc $30
@t:
    lda $30
    cmp $10
    bcc @b
    .loop 0
    rts
endproc
proc _p10
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda #5
    sta $36
    ldax #$1234
    sta $34
    stx $35
    bra @t
    .loop 1
@b:
    lda #1
    sta $0420
    dec $36
@t:
    lda $36
    bne @b
    .loop 0
    rts
endproc
proc _p11
    .var cc45.fp = 0
    .loop_vars 1, $36
    .loop 0
    lda #8
    sta $36
    .loop 1
@b:
    lda #1
    sta $0421
    dec $36
    lda $36
    bne @b
    .loop 0
    rts
endproc
END
D=$($AS -c build/test_loopregs.s45 -o build/test_loopregs.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_loopregs.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
proc_of() { awk -v p="<_$1>:" 'index($0, p){on=1;next} /^[0-9a-f]+ </{on=0} on' <<< "$D"; }
lr_ok=1; lr_why=""
P=$(proc_of p1); grep -q '^ldx #\$08' <<< "$P" && grep -q '^dex' <<< "$P" && ! grep -q '\$36' <<< "$P" || { lr_ok=0; lr_why+=" p1"; }
P=$(proc_of p2); grep -q '^iny' <<< "$P" && ! grep -q '^taz' <<< "$P" && ! grep -q 'lda \$37' <<< "$P" && ! grep -q 'pha' <<< "$P" || { lr_ok=0; lr_why+=" p2"; }
P=$(proc_of p3); grep -q '^tya' <<< "$P" && grep -q '^tay' <<< "$P" && grep -q 'stx \$0403' <<< "$P" || { lr_ok=0; lr_why+=" p3"; }
P=$(proc_of p4); grep -q 'adc \$36' <<< "$P" && grep -q 'inc \$36' <<< "$P" && ! grep -q 'lda \$38' <<< "$P" || { lr_ok=0; lr_why+=" p4"; }
P=$(proc_of p5); grep -q 'inc \$36' <<< "$P" || { lr_ok=0; lr_why+=" p5"; }
P=$(proc_of p6); ! grep -q 'ldy \$30' <<< "$P" && grep -q '^iny' <<< "$P" && grep -q 'lda \$0600,y' <<< "$P" && [ "$(grep -c '^sty' <<< "$P")" -le 1 ] || { lr_ok=0; lr_why+=" p6"; }
P=$(proc_of p7); grep -q 'ldy \$30' <<< "$P" && grep -q 'inc \$30' <<< "$P" || { lr_ok=0; lr_why+=" p7"; }
P=$(proc_of p8); grep -q '^inz' <<< "$P" && grep -q '^taz' <<< "$P" && ! grep -q 'pha' <<< "$P" && ! grep -q '\$36' <<< "$P" && [ "$(grep -c '^tza' <<< "$P")" -eq 0 ] && grep -q '^cpz #' <<< "$P" && [ "$(grep -c '^taz' <<< "$P")" -eq 1 ] || { lr_ok=0; lr_why+=" p8"; }
P=$(proc_of p9); grep -q '^ldy #\$00' <<< "$P" && [ "$(grep -c '^tya' <<< "$P")" -eq 1 ] && ! grep -q '\$30' <<< "$P" || { lr_ok=0; lr_why+=" p9"; }
P=$(proc_of p10); grep -q '^ldx #\$05' <<< "$P" && grep -q '^dex' <<< "$P" && ! grep -q '\$36' <<< "$P" && ! grep -q '#\$34\|#\$12' <<< "$P" || { lr_ok=0; lr_why+=" p10"; }
P=$(proc_of p11); grep -q '^ldx #\$08' <<< "$P" && grep -q '^dex' <<< "$P" && ! grep -q '^txa' <<< "$P" && ! grep -q '\$36' <<< "$P" || { lr_ok=0; lr_why+=" p11"; }
if [ $lr_ok -eq 1 ]; then
    echo "SUCCESS: loop registers: counters and values in X / Y / Z, index registers, calls and other uses left in memory (#827)"
    passed=$((passed + 1))
else
    echo "FAIL: loop registers (#827):$lr_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# Constants stored from a register (#1130): _c1 X, Y and Z all read later:
# no register taken (lda #0 kept); _c2 X holds 0: stx; _c3 0 stored twice,
# Z free: ldz #0 / stz; _c4 A read after the store: the lda kept; _c5 a ?:
# diamond's temporary, reloaded and passed on: lda #k on each path, no stx;
# _c6 a word constant, lda #0 / ldx #8 / sta / stx, X 0 before: stx first;
# _c7 orq (ORAQ to the lexer) writes A, X, Y and Z: Y's 0 before it is gone,
# the lda #0 kept (#1242: the optimizer knew it as ORQ only)
cat > build/test_cstore.s45 << 'END'
    .segment "code"
    .global _c1, _c2, _c3, _c4, _c5, _c6, _c7
    .extern _sink
proc _c1
    .var cc45.fp = 0
    ldx #9
    ldy #5
    ldz #7
    lda #0
    sta $0400
    lda #1
    sta $0401
    lda #0
    sta $0402
    stx $0403
    sty $0404
    stz $0405
    rts
endproc
proc _c2
    .var cc45.fp = 0
    ldx #0
    stx $0420
    lda #0
    sta $0421
    lda #3
    sta $0422
    rts
endproc
proc _c3
    .var cc45.fp = 0
    lda #0
    sta $0430
    lda #2
    sta $0431
    lda #0
    sta $0432
    lda #4
    sta $0433
    rts
endproc
proc _c4
    .var cc45.fp = 0
    ldx #0
    stx $0440
    lda #0
    sta $0441
    clc
    adc #1
    sta $0442
    rts
endproc
proc _c5
    .var cc45.fp = 0
    ldx #0
    lda $40
    cmp #3
    bne @f
    lda #1
    sta $32
    bra @d
@f:
    lda #0
    sta $32
@d:
    lda $32
    sta $14
    stx $15
    jmp _sink
endproc
proc _c6
    .var cc45.fp = 0
    ldx #0
    stx $13
    lda #0
    ldx #8
    sta $10
    stx $11
    lda #1
    sta $12
    jmp _sink
endproc
proc _c7
    .var cc45.fp = 0
    ldy #0
    ldz #0
    orq $36
    stq $0480
    lda #0
    sta $0470
    lda $40
    rts
endproc
END
D=$($AS -c build/test_cstore.s45 -o build/test_cstore.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_cstore.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
cs_ok=1; cs_why=""
P=$(proc_of c1); grep -q '^lda #\$00' <<< "$P" && grep -q '^stx \$0403' <<< "$P" && grep -q '^sty \$0404' <<< "$P" && grep -q '^stz \$0405' <<< "$P" && [ "$(grep -c '^st[xyz]' <<< "$P")" -eq 3 ] || { cs_ok=0; cs_why+=" c1"; }
P=$(proc_of c2); grep -q '^stx \$0421' <<< "$P" && ! grep -q '^lda #\$00' <<< "$P" || { cs_ok=0; cs_why+=" c2"; }
P=$(proc_of c3); grep -q '^ldz #\$00' <<< "$P" && grep -q '^stz \$0430' <<< "$P" && grep -q '^stz \$0432' <<< "$P" && ! grep -q '^lda #\$00' <<< "$P" || { cs_ok=0; cs_why+=" c3"; }
P=$(proc_of c4); grep -q '^lda #\$00' <<< "$P" && grep -q '^sta \$0441' <<< "$P" || { cs_ok=0; cs_why+=" c4"; }
P=$(proc_of c5); grep -q '^lda #\$00' <<< "$P" && ! grep -q '^stx \$32' <<< "$P" || { cs_ok=0; cs_why+=" c5"; }
P=$(proc_of c6); grep -q '^stx \$10' <<< "$P" && grep -q '^stx \$11' <<< "$P" && ! grep -q '^lda #\$00' <<< "$P" || { cs_ok=0; cs_why+=" c6"; }
P=$(proc_of c7); grep -q '^lda #\$00' <<< "$P" && grep -q '^sta \$0470' <<< "$P" || { cs_ok=0; cs_why+=" c7"; }
if [ $cs_ok -eq 1 ]; then
    echo "SUCCESS: constants stored from a register holding them, or loaded once into a free one (#1130)"
    passed=$((passed + 1))
else
    echo "FAIL: constant stores (#1130):$cs_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# A write to the hypervisor's trap registers is a call (#1245): _h1 the
# issue's ldx #$c1 / lda #$4a / sta $d640 / clv / ldx #0: the first ldx kept
# (the trap reads X); _h2 lda #$38 / sta $d640 / clv / lda #$38: the second
# lda kept (the trap returns in A); _h3 an indexed trap register ($d640,x)
# and the clv after it kept
cat > build/test_hyper.s45 << 'END'
    .segment "code"
    .global _h1, _h2, _h3
proc _h1
    ldx #$c1
    lda #$4a
    sta $d640
    clv
    ldx #0
    rts
endproc
proc _h2
    lda #$38
    sta $d640
    clv
    lda #$38
    sta $0400
    rts
endproc
proc _h3
    ldx #3
    lda #$41
    sta $d640,x
    clv
    ldx #3
    stx $0401
    rts
endproc
END
D=$($AS -c build/test_hyper.s45 -o build/test_hyper.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_hyper.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
hy_ok=1; hy_why=""
P=$(proc_of h1); grep -q '^ldx #\$c1' <<< "$P" && grep -q '^clv' <<< "$P" || { hy_ok=0; hy_why+=" h1"; }
P=$(proc_of h2); [ "$(grep -c '^lda #\$38' <<< "$P")" -eq 2 ] || { hy_ok=0; hy_why+=" h2"; }
P=$(proc_of h3); [ "$(grep -c '^ldx #\$03' <<< "$P")" -eq 2 ] && grep -q '^clv' <<< "$P" || { hy_ok=0; hy_why+=" h3"; }
if [ $hy_ok -eq 1 ]; then
    echo "SUCCESS: a hypervisor trap reads and returns the registers: loads around it kept (#1245)"
    passed=$((passed + 1))
else
    echo "FAIL: hypervisor trap (#1245):$hy_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# cmp #0 after a load sets C too (#1244): lda hi / cmp #0 / bne t / lda lo
# / cmp #255 / t: bcc: the branch's path reads C, the cmp kept
cat > build/test_cmp0_branch.s45 << 'END'
    .segment "code"
    .global _c0
proc _c0
    lda $11
    cmp #0
    bne @t
    lda $10
    cmp #255
@t:
    bcc @lt
    lda #1
    rts
@lt:
    lda #0
    rts
endproc
END
if $AS -c build/test_cmp0_branch.s45 -o build/test_cmp0_branch.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d build/test_cmp0_branch.o45 | grep -qP '\tcmp\t#\$00'; then
    echo "SUCCESS: cmp #0 kept where a branch's target reads C (#1244)"
    passed=$((passed + 1))
else
    echo "FAIL: cmp #0 eliminated though the branch's target reads C (#1244)"
    failed=$((failed + 1))
fi

# #1256: _h1 a loop's lda #<_tab / sta __zp_scratch (nothing else in the
# loop writes it) moves to the loop's way in, in X (A read there); _h2 a
# loop that also writes __zp_scratch elsewhere: left; _h3 sta $00 / sta $01
# (its block, $80-$81) before jsr _h3__sac (a call of the proc itself): kept; _h4 ldy $34 /
# lda #0 / sta ($08),y / lda $34 is tya ($34 is cc45's own: no pointer
# names it)
cat > build/test_li1253.s45 << 'END'
    .segment "code"
    .global _h1, _h2, _h3, _h4
    .segment "bss"
_tab: .res 512
    .segment "code"
__zp_scratch = $08
proc _h1
    .var cc45.fp = 0
    .loop 0
    lda #0
    sta $34
    lda #2
    bra @c
    .loop 1
@b:
    lda #<_tab
    sta __zp_scratch
    lda $35
    sta __zp_scratch+1
    ldy $34
    lda #0
    sta (__zp_scratch),y
    inc $34
    lda $34
@c:
    cmp #200
    bcc @b
    .loop 0
    rts
endproc
proc _h2
    .var cc45.fp = 0
    .loop 0
    lda #0
    sta $34
    bra @c
    .loop 1
@b:
    lda #<_tab
    sta __zp_scratch
    ldy $34
    lda #0
    sta (__zp_scratch),y
    sty __zp_scratch
    inc $34
@c:
    lda $34
    cmp #200
    bcc @b
    .loop 0
    rts
endproc
    .global cc45.zarsize._h3
    cc45.zarsize._h3 = 2
proc _h3
    .var cc45.fp = 0
    .zar $80, 2
    lda $10
    beq @out
    sec
    sbc #1
    sta $10
    lda $80
    pha
    lda $10
    sta $80
    lda #0
    sta $81
    jsr _h3__sac
    pla
    sta $80
@out:
    rts
_h3__sac:
    lda $80
    sta $c000
    lda $81
    sta $c001
    rts
endproc
proc _h4
    .var cc45.fp = 0
    ldy $34
    lda #0
    sta ($08),y
    lda $34
    clc
    adc #3
    sta $c000
    rts
endproc
END
D=$($AS -O2 -c build/test_li1253.s45 -o build/test_li1253.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_li1253.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
li_ok=1; li_why=""
P=$(proc_of h1); { grep -q '^stx \$08' <<< "$P" && ! grep -q '^sta \$08' <<< "$P"; } || { li_ok=0; li_why+=" h1"; }
P=$(proc_of h2); grep -q '^sta \$08' <<< "$P" || { li_ok=0; li_why+=" h2"; }
P=$(proc_of h3); [ "$(awk '/^jsr/{exit} 1' <<< "$P" | grep -c '^sta \$0[01]')" -eq 2 ] || { li_ok=0; li_why+=" h3"; }
P=$(proc_of h4); { grep -q '^tya' <<< "$P" && ! grep -q '^lda \$34' <<< "$P"; } || { li_ok=0; li_why+=" h4"; }
if [ $li_ok -eq 1 ]; then
    echo "SUCCESS: loop-invariant scratch store moved out; self-call's stores kept; ldy / lda as tya (#1256)"
    passed=$((passed + 1))
else
    echo "FAIL: #1256 ca45 cases:$li_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# dispatch's size: sta $30 / ... / jsr / sta $30 / adc $30, an indexed load
# between (a call reads none of the pool, so only the liveness pass sees the
# first store dead): _v1 lda _tab,y (a bss label: no base-page byte read): the first
# store dead, gone; _v2 _ext,y (imported: maybe a base-page symbol) and _v3
# lda $2F,x (the base page): kept
cat > build/test_dsabs.s45 << 'END'
    .segment "code"
    .global _v1, _v2, _v3
    .extern _ext, _f
    .segment "bss"
_tab: .res 16
    .segment "code"
proc _v1
    .var cc45.fp = 0
    lda $11
    sta $30
    ldy $10
    lda _tab,y
    sta $c001
    jsr _f
    lda $12
    sta $30
    lda #5
    clc
    adc $30
    sta $c000
    rts
endproc
proc _v2
    .var cc45.fp = 0
    lda $11
    sta $30
    ldy $10
    lda _ext,y
    sta $c001
    jsr _f
    lda $12
    sta $30
    lda #5
    clc
    adc $30
    sta $c000
    rts
endproc
proc _v3
    .var cc45.fp = 0
    lda $11
    sta $30
    ldx $10
    lda $2F,x
    sta $c001
    jsr _f
    lda $12
    sta $30
    lda #5
    clc
    adc $30
    sta $c000
    rts
endproc
END
D=$($AS -O2 -c build/test_dsabs.s45 -o build/test_dsabs.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_dsabs.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
ds_ok=1; ds_why=""
P=$(proc_of v1); ! grep -q '^lda \$11' <<< "$P" || { ds_ok=0; ds_why+=" v1"; }
P=$(proc_of v2); grep -q '^lda \$11' <<< "$P" || { ds_ok=0; ds_why+=" v2"; }
P=$(proc_of v3); grep -q '^lda \$11' <<< "$P" || { ds_ok=0; ds_why+=" v3"; }
if [ $ds_ok -eq 1 ]; then
    echo "SUCCESS: abs,y of a label of the file reads no base-page byte (dispatch)"
    passed=$((passed + 1))
else
    echo "FAIL: abs,y base-page liveness:$ds_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# #1251: _b1 bbr0 $30 / lsr $30 / eor / bra / L: lsr $30 / M: is lsr /
# bcc M (no bbr0, one lsr); _b2 the same with L also branched to from
# elsewhere: left as written; _b3 dec $40 / lda $40 / bne, A not read: the
# lda out; _b4 sta $32 before cmp.16 .AX, $34 / bne *+5 ..., $32 never read
# after: the store out
cat > build/test_cd1251.s45 << 'END'
    .segment "code"
    .global _b1, _b2, _b3, _b4
proc _b1
    .var cc45.fp = 0
    bbr0 $30, @l
    lsr $30
    lda $30
    eor #$8c
    sta $30
    bra @m
@l:
    lsr $30
@m:
    lda $30
    sta $c000
    rts
endproc
proc _b2
    .var cc45.fp = 0
    lda $31
    beq @l
    bbr0 $30, @l
    lsr $30
    lda #1
    sta $31
    bra @m
@l:
    lsr $30
@m:
    rts
endproc
proc _b3
    .var cc45.fp = 0
@top:
    inc $41
    dec $40
    lda $40
    bne @top
    lda #0
    rts
endproc
proc _b4
    .var cc45.fp = 0
    lda $36
    ldx $37
    sta $32
    stx $33
    cmp.16 .AX, $34
    beq @out
    lda #1
@out:
    rts
endproc
END
D=$($AS -O2 -c build/test_cd1251.s45 -o build/test_cd1251.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_cd1251.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
cd_ok=1; cd_why=""
P=$(proc_of b1); { [ "$(grep -c '^lsr ' <<< "$P")" -eq 1 ] && grep -q '^bcc' <<< "$P" && ! grep -q '^bbr0' <<< "$P"; } || { cd_ok=0; cd_why+=" b1"; }
P=$(proc_of b2); { grep -q '^bbr0' <<< "$P" && [ "$(grep -c '^lsr ' <<< "$P")" -eq 2 ]; } || { cd_ok=0; cd_why+=" b2"; }
P=$(proc_of b3); ! grep -q '^lda \$40' <<< "$P" || { cd_ok=0; cd_why+=" b3"; }
P=$(proc_of b4); ! grep -q '^sta \$32' <<< "$P" || { cd_ok=0; cd_why+=" b4"; }
if [ $cd_ok -eq 1 ]; then
    echo "SUCCESS: bit test then shift as the carry; lda after dec left out; dead store before cmp.16 left out (#1251)"
    passed=$((passed + 1))
else
    echo "FAIL: #1251 ca45 cases:$cd_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# #1345: the 32-bit ops' operands in the liveness: _c1 sta $32 before
# cmp.32 .AXYZ, $50, $32 never read: out; _c2 sta $52 before cmp.32 .AXYZ,
# $50 (its bytes $50-$53): kept; _c3 sta $52 before asr.32 .AXYZ (the
# registers alone): out; _c4 sta $34 before cmp.16 .AX, $34: kept; _c5 sta
# $36 before cmp.32 .AXYZ, #$12345678: out. (_c0 reads the bytes, so the
# whole-file pass for bytes never read leaves them)
cat > build/test_lv1345.s45 << 'END'
    .segment "code"
    .global _c0, _c1, _c2, _c3, _c4, _c5
proc _c0
    .var cc45.fp = 0
    lda $32
    ora $36
    ora $52
    rts
endproc
proc _c1
    .var cc45.fp = 0
    sta $32
    cmp.32 .AXYZ, $50
    beq @out
    lda #1
@out:
    rts
endproc
proc _c2
    .var cc45.fp = 0
    sta $52
    cmp.32 .AXYZ, $50
    beq @out
    lda #1
@out:
    rts
endproc
proc _c3
    .var cc45.fp = 0
    sta $52
    asr.32 .AXYZ
    rts
endproc
proc _c4
    .var cc45.fp = 0
    sta $34
    stx $35
    lda #0
    tax
    cmp.16 .AX, $34
    beq @out
    lda #1
@out:
    rts
endproc
proc _c5
    .var cc45.fp = 0
    sta $36
    cmp.32 .AXYZ, #$12345678
    beq @out
    lda #1
@out:
    rts
endproc
END
D=$($AS -O2 -c build/test_lv1345.s45 -o build/test_lv1345.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_lv1345.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
lv_ok=1; lv_why=""
P=$(proc_of c1); ! grep -q '^sta \$32' <<< "$P" || { lv_ok=0; lv_why+=" c1"; }
P=$(proc_of c2); grep -q '^sta \$52' <<< "$P" || { lv_ok=0; lv_why+=" c2"; }
P=$(proc_of c3); ! grep -q '^sta \$52' <<< "$P" || { lv_ok=0; lv_why+=" c3"; }
P=$(proc_of c4); grep -q '^sta \$34' <<< "$P" && grep -q '^stx \$35' <<< "$P" || { lv_ok=0; lv_why+=" c4"; }
P=$(proc_of c5); ! grep -q '^sta \$36' <<< "$P" || { lv_ok=0; lv_why+=" c5"; }
if [ $lv_ok -eq 1 ]; then
    echo "SUCCESS: dead stores across cmp.32 / asr.32 left out, those their operand reads kept (#1345)"
    passed=$((passed + 1))
else
    echo "FAIL: #1345 ca45 liveness cases:$lv_why: $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# Dead base-page stores in an object (#827): a table of the file's own
# segment indexed (sta _tab,y: its value the offset in DATA until linked) and
# an ldax of an address read no base-page byte
cat > build/test_ds_obj.s45 << 'END'
    .segment "code"
    .global _d1, _d2
proc _d1
    .var cc45.fp = 0
    lda $10
    sta $30
    ldy $11
    sta _tab,y
    rts
endproc
proc _d2
    .var cc45.fp = 0
    lda $10
    sta $31
    ldax #_tab
    sta $0400
    stx $0401
    rts
endproc
    .segment "data"
_tab:
    .byte 0, 0, 0, 0
END
D=$($AS -c build/test_ds_obj.s45 -o build/test_ds_obj.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_ds_obj.o45 | awk -F'\t' 'NF>=3{print $3, $4}')
if [ -n "$D" ] && ! grep -q 'sta \$3[01]' <<< "$D"; then
    echo "SUCCESS: dead stores past an indexed table of the object's own and an ldax (#827)"
    passed=$((passed + 1))
else
    echo "FAIL: dead stores in an object (#827): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# Tails naming local labels (#827): two procs ending dex / bne @l / rts,
# each @l its own proc's: not one tail (the second's loop would run the
# first's body); the same tail with a global label still shared
cat > build/test_tail_local.s45 << 'END'
    .segment "code"
    .global _t1, _t2, _t3, _t4
proc _t1
    ldx #4
@l: sta $0400,x
    lda #1
    dex
    bne @l
    rts
endproc
proc _t2
    ldx #4
@l: sta $0500,x
    lda #1
    dex
    bne @l
    rts
endproc
proc _t3
    lda #3
    sta $0600
    lda $41
    adc #9
    bne _shared
    sta $33
    rts
endproc
proc _t4
    lda $41
    adc #9
    bne _shared
    sta $33
    rts
endproc
_shared:
    rts
END
D=$($AS -c -O2 build/test_tail_local.s45 -o build/test_tail_local.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_tail_local.o45 | awk -F'\t' '/^[0-9a-f]+ </{print} NF>=3{print $3, $4}')
T2=$(awk 'index($0,"<_t2>:"){on=1;next} /^[0-9a-f]+ </{on=0} on' <<< "$D")
if [ -n "$D" ] && grep -q '^bne' <<< "$T2" && grep -q '^jmp' <<< "$D"; then
    echo "SUCCESS: tails naming a proc's local labels kept apart, a global one's shared (#827)"
    passed=$((passed + 1))
else
    echo "FAIL: tails with local labels (#827): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# Register knowledge at a merge (#350): a ?: result stored on both paths is
# in A / X at the label (no reload); a byte stored from a register holding a
# constant, loaded into another register holding the same one, is a
# transfer; a call to a C function does not read N / Z
cat > build/test_merge.s45 << 'END'
    .segment "code"
proc _m
    lda $10
    beq @e
    lda #1
    ldx #2
    sta $32
    stx $33
    bra @d
@e:
    lda #3
    ldx #4
    sta $32
    stx $33
@d:
    lda $32
    ldx $33
    sta $0400
    stx $0401
    ldy #0
    sty $34
    lda $34
    sta $0402
    rts
endproc
END
D=$($AS -c build/test_merge.s45 -o build/test_merge.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_merge.o45 | awk -F'\t' '{print $3, $4}')
if ! grep -q 'lda \$32' <<< "$D" && ! grep -q 'ldx \$33' <<< "$D" && ! grep -q 'lda \$34' <<< "$D"; then
    echo "SUCCESS: register knowledge at a merge; a transfer from a register holding the same constant"
    passed=$((passed + 1))
else
    echo "FAIL: merge knowledge / constant transfer (#350): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# A label a bit branch (bbs / bbr) reaches is a merge point (#350: the
# target is kept apart from the operand, so the label looked unreferenced
# and A = 0 from the fall-through was kept, then merged on: lda #0 dropped)
cat > build/test_bbs_label.s45 << 'END'
    .segment "code"
proc _k
    lda $10
    bbs7 $30, @e
    lda #0
    sta $34
@e:
    bbs6 $30, @t
    bra @d
@t:
    lda #0
    sta $34
@d:
    lda #0
    sta $0400
    rts
endproc
END
D=$($AS -c build/test_bbs_label.s45 -o build/test_bbs_label.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_bbs_label.o45 | awk -F'\t' '{print $3, $4}')
if [ $(grep -c 'lda #\$00' <<< "$D") -ge 3 ]; then
    echo "SUCCESS: a label a bit branch reaches is a merge point"
    passed=$((passed + 1))
else
    echo "FAIL: bit-branch label knowledge (#350): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# What a return carries (#351): a cc45 proc's rts reads X / N Z only as
# .var cc45.retx / retnz say; a routine a bsr calls (SeqExtract's) returns
# into code, so its rts reads them all (its ldx #0 stays). A transfer back
# to a store is not made over an inw of the byte before (inw $30 changes $31)
cat > build/test_retinfo.s45 << 'END'
    .segment "code"
proc _v
    .var cc45.fp = 0
    lda $10
    sta $0400
    ldx #0
    rts
endproc
proc _w
    .var cc45.fp = 0
    .var cc45.retx = 1
    lda $10
    clc
    adc $12
    sta $30
    lda $11
    adc $13
    sta $31
    inw $30
    lda $30
    ldx $31
    rts
endproc
proc _r
    .var cc45.fp = 0
    bsr @k
    sta $0401
    stx $0402
    rts
@k:
    lda #60
    ldx #0
    rts
endproc
END
D=$($AS -c build/test_retinfo.s45 -o build/test_retinfo.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_retinfo.o45 | awk -F'\t' '{print $3, $4}')
ri_ok=1
[ $(grep -c 'ldx #\$00' <<< "$D") -eq 1 ] || ri_ok=0     # _v's dead, the routine's kept
grep -q 'ldx \$31' <<< "$D" || ri_ok=0                    # not tax before the inw
if [ $ri_ok -eq 1 ]; then
    echo "SUCCESS: what a return carries; a routine's rts reads all; no transfer over an inw"
    passed=$((passed + 1))
else
    echo "FAIL: return information / inw transfer (#351): $(tr '\n' ';' <<< "$D")"
    failed=$((failed + 1))
fi

# A register loaded only to be transferred (#586): ldx $zp ... txa with X not
# read after is lda $zp, and so for ldy / tya, lda / tax, lda / tay; ldz # /
# tza and lda # / taz with a constant only (ldz has no base-page form: lda
# $19 / taz stays). Kept when the loaded register is read after, or the byte
# is stored between. Z's liveness: a dead ldz # goes; one an operand indexed
# by Z or a long's return reads stays.
cat > build/test_load_transfer.s45 << 'END'
    .segment "code"
proc _xa
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldx $11
    lda $10
    sta $90
    txa
    ldx #0
    rts
endproc
proc _ya
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldy $13
    tya
    ldx #0
    rts
endproc
proc _ax
    .var cc45.fp = 0
    .var cc45.retx = 1
    lda $15
    tax
    lda #0
    rts
endproc
proc _ay
    .var cc45.fp = 0
    .var cc45.retx = 1
    .var cc45.rety = 1
    lda $17
    tay
    lda #0
    ldx #0
    ldz #0
    rts
endproc
proc _za
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldz #5
    tza
    ldx #0
    rts
endproc
proc _azi
    .var cc45.fp = 0
    .var cc45.retx = 1
    .var cc45.rety = 1
    lda #7
    taz
    lda #0
    ldx #0
    ldy #0
    rts
endproc
proc _azb
    .var cc45.fp = 0
    .var cc45.retx = 1
    .var cc45.rety = 1
    lda $19
    taz
    lda #0
    ldx #0
    ldy #0
    rts
endproc
proc _keepx
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldx $1b
    txa
    rts
endproc
proc _stored
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldx $1d
    lda #1
    sta $1d
    txa
    ldx #0
    rts
endproc
proc _deadz
    .var cc45.fp = 0
    .var cc45.retx = 1
    lda $10
    ldz #9
    ldx #0
    rts
endproc
proc _livez
    .var cc45.fp = 0
    .var cc45.retx = 1
    ldz #3
    lda ($10),z
    ldx #0
    rts
endproc
proc _retz
    .var cc45.fp = 0
    .var cc45.retx = 1
    .var cc45.rety = 1
    lda $10
    ldx #0
    ldy #0
    ldz #4
    rts
endproc
END
D=$($AS -c build/test_load_transfer.s45 -o build/test_load_transfer.o45 2>&1 >/dev/null && ./bin/objdump45 -d build/test_load_transfer.o45 | awk -F'\t' '/^ +[0-9a-f]+:/ {printf "%s %s; ", $3, $4}' | sed 's/ *;/;/g; s/rts; /rts\n/g')
lt_ok=1
W=$(cat <<'T'
lda $10; sta $90; lda $11; ldx #$00; rts
lda $13; ldx #$00; rts
ldx $15; lda #$00; rts
ldy $17; lda #$00; ldx #$00; ldz #$00; rts
lda #$05; ldx #$00; rts
ldz #$07; lda #$00; ldx #$00; ldy #$00; rts
lda $19; taz; lda #$00; ldx #$00; ldy #$00; rts
ldx $1b; txa; rts
ldx $1d; lda #$01; sta $1d; txa; ldx #$00; rts
lda $10; ldx #$00; rts
ldz #$03; lda ($10),z; ldx #$00; rts
lda $10; ldx #$00; ldy #$00; ldz #$04; rts
T
)
[ "$D" = "$W" ] || lt_ok=0
if [ $lt_ok -eq 1 ]; then
    echo "SUCCESS: a load only transferred is a load of the other register; Z's liveness (#586)"
    passed=$((passed + 1))
else
    echo "FAIL: load / transfer, Z liveness (#586): $D"
    failed=$((failed + 1))
fi

# #360: .zp_uses / .zp_clobbers / .zp_release record the addresses
# themselves (no base: cc45.zeroPageStart does not change them; the whole
# base page), nm45 shows them, an address over $FF is an error, and ln45's
# stack-to-ZP bridge copies only the parameter bytes .zp_uses names
cat > build/test_zpmask.s45 <<'END'
    cc45.zeroPageStart = $08
.global _two
proc _two
    lda $10
    ldx $11
    rts
    .func_flags zp_call
    .zp_uses $10, $11
    .zp_clobbers $30, $31, $7F, $F2, $F3, $F4, $F5, $08
    .zp_release $FC
endproc
END
printf '.global _b\nproc _b\n    rts\n    .zp_uses $100\nendproc\n' > build/test_zpmask_bad.s45
printf 'unsigned int two(unsigned int v);\nint main(void) { *(volatile unsigned int *)0xC0C0 = two(0x1234); return 0; }\n' > build/test_zpmask_c.c
zm_ok=1
$AS -c build/test_zpmask.s45 -o build/test_zpmask.o45 >/dev/null 2>&1 || zm_ok=0
NM=$(./bin/nm45 -f build/test_zpmask.o45 2>&1 | grep _two)
grep -q 'uses:10-11 clobbers:08,30-31,7F,F2-F5 releases:FC' <<< "$NM" || zm_ok=0
$AS -c build/test_zpmask_bad.s45 -o build/test_zpmask_bad.o45 2>&1 | grep -q 'not a base-page address' || zm_ok=0
TH=""
# (-fno-lto: the bridge of the machine code's call; with LTO the call is
# made in the callee's convention, #1055)
if ./bin/cc45 -O2 -fno-lto -fno-zpcall -c build/test_zpmask_c.c -o build/test_zpmask_c.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -M build/test_zpmask.map -o build/test_zpmask.prg build/test_zpmask_c.o45 build/test_zpmask.o45 lib/build/c45_stack.lib >/dev/null 2>&1; then
    TA=$(grep '__thunk_s2z__two' build/test_zpmask.map | grep -o '\$[0-9A-F]\{4\}' | head -1 | tr -d '$' | tr A-F a-f)
    TH=$(./bin/objdump45 -d build/test_zpmask.prg 2>/dev/null | awk -v a="$TA" '$1 == a":" {p=1} p && /jmp/ {exit} p' | grep -c 'lda	(\$08),y')
else
    zm_ok=0
fi
[ "$TH" = 2 ] || zm_ok=0
if [ $zm_ok -eq 1 ]; then
    echo "SUCCESS: base-page masks as addresses (whatever the base); the bridge copies the 2 parameter bytes"
    passed=$((passed + 1))
else
    echo "FAIL: base-page masks (#360): nm45 '$NM', bridge copies '$TH' bytes"
    failed=$((failed + 1))
fi

# #363: a number running into letters or '_' is an error; #364: * (the PC)
# before & | ^ >> ...; #365: code after a return kept at -O0 (left out and
# reported when optimizing); #366: ln45 -t $2000
mkdir -p build/test_numexpr
nx_ok=1; nx_why=""
for l in 'lda #$12junk' 'lda #10xyz' 'lda #%1010_0101' '.byte $1_2'; do
    printf '  .org $1000\n  %s\n' "$l" > build/test_numexpr/bad.s45
    CA45_OPTIMIZE=0 $AS build/test_numexpr/bad.s45 -o build/test_numexpr/bad.bin 2>&1 | grep -q "error: unexpected '" || { nx_ok=0; nx_why+=" [$l]"; }
done
printf '  .cpu 45gs02\n  .org $1000\n  lda #1\n' > build/test_numexpr/cpu.s45
CA45_OPTIMIZE=0 $AS build/test_numexpr/cpu.s45 -o build/test_numexpr/cpu.bin >/dev/null 2>&1 || { nx_ok=0; nx_why+=" [.cpu 45gs02]"; }
printf '  .org $200b\n  .byte * & 3, * | 3, (*) & 3, 3 & *, * >> 8, * ^ 1\n  .fill (4-(*&3))&3, $ff\n  .byte $ee\n' > build/test_numexpr/pc.s45
CA45_OPTIMIZE=0 $AS build/test_numexpr/pc.s45 -o build/test_numexpr/pc.bin >/dev/null 2>&1
[ "$(xxd -p build/test_numexpr/pc.bin 2>/dev/null)" = "030b0303200affffffee" ] || { nx_ok=0; nx_why+=" [pc: $(xxd -p build/test_numexpr/pc.bin 2>/dev/null)]"; }
printf '  .org $2000\nstart: rts\n  lda #1\n  .byte 7\n  lda #2\n  rts\n  lda #3\nmsg: .byte 7\n  .word msg\n' > build/test_numexpr/dead.s45
CA45_OPTIMIZE=0 $AS build/test_numexpr/dead.s45 -o build/test_numexpr/d0.bin >/dev/null 2>&1
[ "$(xxd -p build/test_numexpr/d0.bin 2>/dev/null)" = "60a90107a90260a903070920" ] || { nx_ok=0; nx_why+=" [O0: $(xxd -p build/test_numexpr/d0.bin 2>/dev/null)]"; }
dr=$(CA45_OPTIMIZE=2 $AS -Roptimizer build/test_numexpr/dead.s45 -o build/test_numexpr/d2.bin 2>&1 | grep -c 'unreachable after a return')
[ "$(xxd -p build/test_numexpr/d2.bin 2>/dev/null)" = "6007a90260070520" ] && [ "$dr" = 2 ] || { nx_ok=0; nx_why+=" [O2: $(xxd -p build/test_numexpr/d2.bin 2>/dev/null), $dr reported]"; }
printf '  .org $2000\n  proc f\n  rts\n  lda #1\n  endproc\n' > build/test_numexpr/proc.s45
CA45_OPTIMIZE=0 $AS build/test_numexpr/proc.s45 -o build/test_numexpr/p0.bin >/dev/null 2>&1
[ "$(xxd -p build/test_numexpr/p0.bin 2>/dev/null)" = "60a90160" ] || { nx_ok=0; nx_why+=" [proc O0: $(xxd -p build/test_numexpr/p0.bin 2>/dev/null)]"; }
printf 'start: lda #1\n  rts\n' > build/test_numexpr/t.s45
$AS -c build/test_numexpr/t.s45 -o build/test_numexpr/t.o45 >/dev/null 2>&1
for a in '$2000' '0x2000' '2000'; do
    rm -f build/test_numexpr/t.prg
    ./bin/ln45 -prg -t "$a" -o build/test_numexpr/t.prg build/test_numexpr/t.o45 >/dev/null 2>&1
    [ "$(xxd -p build/test_numexpr/t.prg 2>/dev/null)" = "0020a90160" ] || { nx_ok=0; nx_why+=" [ln45 -t $a]"; }
done
ln_err=$(./bin/ln45 -prg -t 'zz' -o build/test_numexpr/t.prg build/test_numexpr/t.o45 2>&1); ln_rc=$?
[ $ln_rc = 1 ] && grep -q "invalid address 'zz'" <<< "$ln_err" || { nx_ok=0; nx_why+=" [ln45 -t zz: $ln_rc $ln_err]"; }
if [ $nx_ok -eq 1 ]; then
    echo "SUCCESS: malformed numbers rejected, * before & | ^ >>, code after rts kept at -O0, ln45 -t \$2000"
    passed=$((passed + 1))
else
    echo "FAIL: numbers / * / code after rts / ln45 -t (#363-#366):$nx_why"
    failed=$((failed + 1))
fi

# #372: .extern after a label's definition keeps the label where it is; #373:
# .align in an object's bss / data / text is kept at link time (ca45 exports
# cc45.align.<segment>, as cc45 does for _Alignas)
mkdir -p build/test_extalign
xa_ok=1; xa_why=""
printf '.global _d\n.segment "data"\n    .byte 1, 2\n_d:\n    .byte 3\n.extern _d\n.segment "code"\nproc _f\n    lda _d\n    rts\nendproc\n' > build/test_extalign/ext.s45
$AS -c build/test_extalign/ext.s45 -o build/test_extalign/ext.o45 >/dev/null 2>&1
./bin/nm45 build/test_extalign/ext.o45 | grep -q '^00000002 D _d$' || { xa_ok=0; xa_why+=" [.extern after _d: $(./bin/nm45 build/test_extalign/ext.o45 | grep _d)]"; }
./bin/nm45 -r build/test_extalign/ext.o45 | grep -q 'R_WORD *DATA' || { xa_ok=0; xa_why+=" [relocation not against DATA]"; }
printf '.segment "bss"\n    .res 3\n    .align 16\n_t: .res 16\n.global _t\n.segment "data"\n    .byte 1, 2, 3\n    .align 32\n_u: .byte 9\n.global _u\n.segment "code"\n    rts\n    .align 64\nproc _h\n    rts\nendproc\n.global _h\n' > build/test_extalign/al.s45
printf 'extern unsigned char t[16], u; extern void h(void);\nunsigned char b[5], c[3] = {1, 2, 3};\nint main(void) { b[0] = 1; h(); return ((unsigned int)t & 15) | ((unsigned int)&u & 31) | ((unsigned int)h & 63); }\n' > build/test_extalign/m.c
if $AS -c build/test_extalign/al.s45 -o build/test_extalign/al.o45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -c build/test_extalign/m.c -o build/test_extalign/m.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -M build/test_extalign/m.map -o build/test_extalign/m.prg lib/build/crt0_zp.o45 build/test_extalign/m.o45 build/test_extalign/al.o45 lib/build/c45.lib >/dev/null 2>&1; then
    for sa in _t:16 _u:32 _h:64; do
        a=$(awk -v n="${sa%%:*}" '$2 == n && $1 ~ /^\$/ {print substr($1, 2); exit}' build/test_extalign/m.map)
        [ -n "$a" ] && [ $(( 0x$a % ${sa##*:} )) = 0 ] || { xa_ok=0; xa_why+=" [${sa%%:*} at \$$a]"; }
    done
else
    xa_ok=0; xa_why+=" [the .align program did not build]"
fi
if [ $xa_ok -eq 1 ]; then
    echo "SUCCESS: .extern after a label keeps its segment; .align in an object's bss/data/text survives linking"
    passed=$((passed + 1))
else
    echo "FAIL: .extern after a label / .align at link time (#372, #373):$xa_why"
    failed=$((failed + 1))
fi

# a bare rtn is rtn #0, one byte (RTS): it was sized as two, the following
# code a byte late after a stray $00 (found by asmCvt45's BSA round trip, #371)
printf '  .org $2000\n  rtn\nend:\n  .byte $ee\n' > build/test/rtn_bare.s45
CA45_OPTIMIZE=0 $AS build/test/rtn_bare.s45 -o build/test/rtn_bare.bin >/dev/null 2>&1
if [ "$(xxd -p build/test/rtn_bare.bin 2>/dev/null)" = "60ee" ]; then
    echo "SUCCESS: a bare rtn is one byte"
    passed=$((passed + 1))
else
    echo "FAIL: bare rtn: $(xxd -p build/test/rtn_bare.bin 2>/dev/null)"
    failed=$((failed + 1))
fi

# .include "file" is #include "file" (#382: it was an unknown directive,
# ignored with a warning, so the file's code was left out); a missing file is
# an error at the line naming it, a .include ca45 cannot take is an error
mkdir -p build/test/include382/lib
printf '        * = $2000\nstart:  lda #$01\n        jsr sub\n        rts\n.include "sub.s"\n' > build/test/include382/main.s
printf 'sub:    ldx #$05\n        jsr deep\n        rts\n.include "lib/deep.s"\n' > build/test/include382/sub.s
printf 'deep:   inc $d020\n        rts\n' > build/test/include382/lib/deep.s
sed 's/^\.include/#include/' build/test/include382/main.s > build/test/include382/main_hash.s
printf '        * = $2000\n        inx\n.include "nofile.s"\n' > build/test/include382/missing.s
printf '        * = $2000\nx: .include "sub.s"\n' > build/test/include382/label.s
printf '        * = $2000\n.INCLUDE "sub.s"\n' > build/test/include382/upper.s
I=build/test/include382
if $AS -O0 $I/main.s -o $I/main.bin >/dev/null 2>&1 && $AS -O0 $I/main_hash.s -o $I/main_hash.bin >/dev/null 2>&1 &&
   [ "$(xxd -p $I/main.bin)" = "a90120062060a205200c2060ee20d060" ] && cmp -s $I/main.bin $I/main_hash.bin &&
   OUT=$($AS $I/missing.s -o $I/x.bin 2>&1); [ $? -ne 0 ] && echo "$OUT" | grep -q "missing.s:3:1: error: Could not find include file: nofile.s" &&
   OUT=$($AS $I/label.s -o $I/x.bin 2>&1); [ $? -ne 0 ] && echo "$OUT" | grep -q "label.s:2:4: error: '.include \"file\"' must start its line" &&
   OUT=$($AS $I/upper.s -o $I/x.bin 2>&1); [ $? -ne 0 ] && echo "$OUT" | grep -q "upper.s:2:1: error: directives are lower case: '.include'"; then
    echo "SUCCESS: .include assembles the file in place; its errors name the line"
    passed=$((passed + 1))
else
    echo "FAIL: .include ($(xxd -p $I/main.bin 2>/dev/null)) $OUT"
    failed=$((failed + 1))
fi

# --source-map rows are <address>  <file>:<line>  <text>: an included file's
# lines with its name (relative to the main source's directory) and its own
# text (#381: "Line N" and the main file's text at that number); -L too
if (cd build && ../$AS -O0 test/include382/main.s -o test/include382/map.bin \
        --source-map test/include382/main.map -L test/include382/main.lst >/dev/null 2>&1) &&
   grep -q '^00002000  main.s:2  start:  lda #\$01$' $I/main.map &&
   grep -q '^00002005  main.s:4  rts$' $I/main.map &&
   grep -q '^00002006  sub.s:1  sub:    ldx #\$05$' $I/main.map &&
   grep -q '^0000200b  sub.s:3  rts$' $I/main.map &&
   grep -q '^0000200c  lib/deep.s:1  deep:   inc \$d020$' $I/main.map &&
   ! grep -q '  Line [0-9]' $I/main.map &&
   grep -q '^File: lib/deep.s$' $I/main.lst &&
   grep -q '^00002006: a2 05         sub:    ldx #\$05$' $I/main.lst; then
    echo "SUCCESS: source map and listing name each line's file"
    passed=$((passed + 1))
else
    echo "FAIL: source map / listing of included files:"; cat $I/main.map $I/main.lst 2>/dev/null | head -30
    failed=$((failed + 1))
fi

# --cpu 6502 / .cpu 6502 (#384): JSR and JMP stay (no BSR / BRA), nop is
# allowed, 45GS02 instructions, simulated ones and far branches are errors
C=build/test/cpu384
mkdir -p $C
printf '        * = $2000\nstart:  jsr flash\n        jmp start\nflash:  inc $d020\n        rts\n' > $C/j.s
printf '        .cpu 6502\n        * = $2000\nstart:  jsr flash\n        jmp start\nflash:  inc $d020\n        nop\n        rts\n' > $C/d.s
printf '        * = $2000\n        ldz #1\n        lda ($12),z\n        bra x\n        add.16 $10, $12\nx:      rts\n' > $C/bad.s
printf '        * = $2000\nl:      bne far\n        .fill 200, 0\nfar:    rts\n' > $C/far.s
$AS -O2 -o $C/j45.bin $C/j.s >/dev/null 2>&1
$AS -O2 --cpu 6502 -o $C/j65.bin $C/j.s >/dev/null 2>&1
$AS -O2 -o $C/d.bin $C/d.s >/dev/null 2>&1
BAD=$($AS --cpu 6502 -o $C/x.bin $C/bad.s 2>&1); BADRC=$?
FAR=$($AS --cpu=6510 -o $C/x.bin $C/far.s 2>&1); FARRC=$?
if [ "$(xxd -p $C/j45.bin)" = "63030080fbee20d060" ] &&
   [ "$(xxd -p $C/j65.bin)" = "2006204c0020ee20d060" ] &&
   [ "$(xxd -p $C/d.bin)" = "2006204c0020ee20d0ea60" ] &&
   [ $BADRC -ne 0 ] && echo "$BAD" | grep -q "bad.s:2:1: error: 'ldz' is not a 6502 instruction" &&
   echo "$BAD" | grep -q "bad.s:3:1: error: the 6502 has no 'lda' with this addressing mode" &&
   echo "$BAD" | grep -q "bad.s:4:1: error: 'bra' is not a 6502 instruction" &&
   echo "$BAD" | grep -q "bad.s:5:1: error: a simulated instruction is 45GS02 code" &&
   [ $FARRC -ne 0 ] && echo "$FAR" | grep -q "far.s:2:1: error: 'bne' is out of range: the 6502 has no 16-bit branch" &&
   ! $AS --cpu z80 -o $C/x.bin $C/j.s >/dev/null 2>&1; then
    echo "SUCCESS: --cpu 6502 / .cpu 6502 keep to the 6502"
    passed=$((passed + 1))
else
    echo "FAIL: --cpu 6502: 45gs02 $(xxd -p $C/j45.bin) 6502 $(xxd -p $C/j65.bin) .cpu $(xxd -p $C/d.bin)"
    echo "$BAD" | grep error; echo "$FAR" | grep error
    failed=$((failed + 1))
fi

# Instructions written as data: .byte $42,$42,$ea,$b2,$20 is ldq [$20],z,
# which loads X and Z, so the ldx #0 / ldz #0 after it stay (-O2 dropped
# them: mmsim's tests/45gs02/quad.s stored X=$BB)
C=build/test/databytes
mkdir -p $C
printf '        * = $2000\n        ldx #0\n        ldz #0\n        .byte $42,$42,$ea,$b2,$20\n        ldx #0\n        ldz #0\n        stq $10\n        rts\n' > $C/b.s
printf '        * = $2000\n        ldx #0\n        ldz #0\n        .word $4242\n        .byte $ea,$b2,$20\n        ldx #0\n        ldz #0\n        stq $10\n        rts\n' > $C/w.s
$AS -O2 -o $C/b.bin $C/b.s >/dev/null 2>&1
$AS -O2 -o $C/w.bin $C/w.s >/dev/null 2>&1
WANT=a200a3004242eab220a200a3004242851060
if [ "$(xxd -p $C/b.bin | tr -d '\n')" = "$WANT" ] && [ "$(xxd -p $C/w.bin | tr -d '\n')" = "$WANT" ]; then
    echo "SUCCESS: loads after instructions written as .byte / .word are kept"
    passed=$((passed + 1))
else
    echo "FAIL: data in code: .byte $(xxd -p $C/b.bin | tr -d '\n') .word $(xxd -p $C/w.bin | tr -d '\n')"
    failed=$((failed + 1))
fi

# SeqExtract (#394): runs in a loop stay inline, .opt NoSeqExtract keeps a
# region inline, a self-modified instruction is neither moved nor trusted,
# and what the code knows ends at a .noopt region; the listing names the
# extracted routine and its call sites
C=build/test/seqx394
mkdir -p $C
BLK='        lda $40\n        sta $d020\n        lda $41\n        sta $d021\n'
printf "        * = \$2000\n        proc f\n$BLK$BLK$BLK        ldx #10\n@loop:\n$BLK$BLK$BLK        dex\n        bne @loop\n        rts\n        endproc\n" > $C/loop.s
printf "        * = \$2000\n        proc f\n$BLK$BLK$BLK        .opt NoSeqExtract\n$BLK$BLK        .opt SeqExtract\n        rts\n        endproc\n" > $C/opt.s
B2='        lda #$00\n        sta $d020\n        ldz #1\n        sta ($20),z\n'
printf "        * = \$2000\n        proc f\n        lda #5\n        sta smc+1\nsmc:\n$B2$B2$B2        rts\n        endproc\n" > $C/smc.s
printf '        * = $2000\n        ldx #0\n        stx $d020\n        .noopt_start\n        ldx #5\n        .noopt_end\n        ldx #0\n        stx $d021\n        rts\n' > $C/noopt.s
$AS -O2 -L $C/loop.lst -o $C/loop.bin $C/loop.s >/dev/null 2>&1
$AS -O2 -o $C/opt.bin $C/opt.s >/dev/null 2>&1
$AS -O2 -PNoRedundantLoad -o $C/smc.bin $C/smc.s >/dev/null 2>&1
$AS -O2 -o $C/smc2.bin $C/smc.s >/dev/null 2>&1
$AS -O2 -o $C/noopt.bin $C/noopt.s >/dev/null 2>&1
hexof() { xxd -p "$1" | tr -d '\n'; }
INL=a5408d20d0a5418d21d0
ok=1
# loop: the runs before it extracted (BSR), its body inline up to dex
hexof $C/loop.bin | grep -q "^63" || ok=0
hexof $C/loop.bin | grep -q "a20a${INL}${INL}${INL}ca" || ok=0
grep -q '__seqx_0:   ; repeated code moved here by SeqExtract' $C/loop.lst || ok=0
grep -q 'bsr __seqx_0: this instruction and the 3 after it' $C/loop.lst || ok=0
# .opt: the two runs in the region inline
hexof $C/opt.bin | grep -q "$INL$INL" || ok=0
# self-modified: sta smc+1 still lands on the lda's operand ($2006), not a BSR
# (the runs after it, sta / ldz / sta, may be one); with RedundantLoad the
# next lda #$00 stays (A holds what was patched in), the one after it goes
# (A is 0 then)
hexof $C/smc.bin | grep -q '^a9058d0620a900' || ok=0
[ "$(hexof $C/smc2.bin)" = "a9058d0620a9008d20d0a3019220a9008d20d092208d20d0a301922060" ] || ok=0
# noopt: the ldx #0 after the region stays
[ "$(hexof $C/noopt.bin)" = "a2008e20d0a205a2008e21d060" ] || ok=0
if [ $ok = 1 ]; then
    echo "SUCCESS: SeqExtract leaves loops, .opt NoSeqExtract regions and self-modified code inline (#394)"
    passed=$((passed + 1))
else
    echo "FAIL: #394: loop $(hexof $C/loop.bin) opt $(hexof $C/opt.bin) smc $(hexof $C/smc.bin) smc2 $(hexof $C/smc2.bin) noopt $(hexof $C/noopt.bin)"
    failed=$((failed + 1))
fi

# Equates follow the labels they name: lbl - 1 after forward branches (sized
# 16-bit at first) is the final lbl - 1, a redefined name holds from where it
# stands, *-1 defined after its use is its own address - 1; --cpu 6502 takes
# sty zp,x / stx zp,y (an absolute address there is refused: the 6502 has none)
C=build/test/equ
mkdir -p $C
printf '        * = $2000\n        bne fwd\n        bne fwd\nlbl:    rts\nzz = lbl-1\n        lda #<zz\nfwd:    rts\n' > $C/fwd.s
printf '        * = $2000\nV = 1\n        lda #V\nV = 2\n        lda #V\n        rts\n' > $C/redef.s
printf '        * = $2000\n        lda #<here\n        nop\n        nop\nhere = *-1\n        rts\n' > $C/star.s
printf '        * = $2000\n        sty $d9,x\n        stx $d9,y\n        rts\n' > $C/zp.s
printf '        * = $2000\n        sty $1234,x\n' > $C/abs.s
$AS -O0 -o $C/fwd.bin $C/fwd.s >/dev/null 2>&1
$AS -O0 -o $C/redef.bin $C/redef.s >/dev/null 2>&1
$AS --cpu 6502 -O0 -o $C/star.bin $C/star.s >/dev/null 2>&1
$AS --cpu 6502 -O0 -o $C/zp.bin $C/zp.s >/dev/null 2>&1
ABS=$($AS --cpu 6502 -O0 -o $C/abs.bin $C/abs.s 2>&1)
if [ "$(xxd -p $C/fwd.bin)" = "d005d00360a90360" ] && [ "$(xxd -p $C/redef.bin)" = "a901a90260" ] &&
   [ "$(xxd -p $C/star.bin)" = "a903eaea60" ] && [ "$(xxd -p $C/zp.bin)" = "94d996d960" ] &&
   echo "$ABS" | grep -q "the 6502 has no 'sty' with this addressing mode"; then
    echo "SUCCESS: equates follow labels and redefinitions; --cpu 6502 sty zp,x / stx zp,y"
    passed=$((passed + 1))
else
    echo "FAIL: equates: fwd $(xxd -p $C/fwd.bin) redef $(xxd -p $C/redef.bin) star $(xxd -p $C/star.bin) zp $(xxd -p $C/zp.bin) abs: $ABS"
    failed=$((failed + 1))
fi

# A forward branch of +127 stays 8-bit (it was kept 16-bit, measured while
# long: with --cpu 6502 an error); +128 is 16-bit on the 45GS02
C=build/test/br127
mkdir -p $C
python3 - $C <<'PYEOF'
import sys
d = sys.argv[1]
open(d + "/b.s", "w").write("        * = $2000\n        bvs far\n" + "        inx\n" * 127 + "far:    rts\n")
open(d + "/g.s", "w").write("        * = $2000\n        bra far\n" + "        inx\n" * 128 + "far:    rts\n")
PYEOF
$AS --cpu 6502 -O0 -o $C/b.bin $C/b.s >/dev/null 2>&1
$AS -O0 -o $C/g.bin $C/g.s >/dev/null 2>&1
if [ "$(head -c 2 $C/b.bin | xxd -p)" = "707f" ] && [ "$(head -c 3 $C/g.bin | xxd -p)" = "838100" ]; then
    echo "SUCCESS: a +127 branch stays 8-bit, +128 is 16-bit"
    passed=$((passed + 1))
else
    echo "FAIL: branch at +127: $(head -c 2 $C/b.bin 2>/dev/null | xxd -p) +128: $(head -c 3 $C/g.bin | xxd -p)"
    failed=$((failed + 1))
fi

# QuadMove leaves .noopt code as written (lda/ldx/ldy/ldz of 4 bytes there
# became ldq)
C=build/test/qmnoopt
mkdir -p $C
printf '        * = $2000\n        .noopt_start\n        lda $30fc\n        ldx $30fd\n        ldy $30fe\n        ldz $30ff\n        .noopt_end\n        rts\n' > $C/q.s
$AS -O2 -o $C/q.bin $C/q.s >/dev/null 2>&1
if [ "$(xxd -p $C/q.bin)" = "adfc30aefd30acfe30abff3060" ]; then
    echo "SUCCESS: QuadMove leaves .noopt code as written"
    passed=$((passed + 1))
else
    echo "FAIL: QuadMove in .noopt: $(xxd -p $C/q.bin)"
    failed=$((failed + 1))
fi

# The quad instructions: the MEGA65 Book's names (orq, bitq, asrq, inq, deq)
# and operand forms (ldq ($nn), [$nn]); only its modes: another
# (ldq $36,x, adcq #5) is an error, not the 8-bit instruction with NEG NEG
C=build/test/quad
mkdir -p $C
qhex() { printf '        * = $2000\n        %s\n' "$1" > $C/q.s; rm -f $C/q.bin; $AS -O0 -o $C/q.bin $C/q.s >/dev/null 2>&1 && xxd -p $C/q.bin | tr -d '\n'; }
ok=1
for t in 'ldq $10=4242a510' 'ldq ($10)=4242b210' 'ldq ($10),z=4242b210' 'stq [$10]=4242ea9210' 'stq [$10],z=4242ea9210' \
         'orq $1234=42420d3412' 'oraq $10=42420510' 'cmpq [$10]=4242ead210' 'bitq $10=42422410' 'bitq $1234=42422c3412' \
         'asrq a=424243' 'asrq=424243' 'asrq $10,x=42425410' 'aslq a=42420a' 'inq=42421a' 'deq $1234,x=4242de3412' \
         'rorq $10,x=42427610'; do
    got=$(qhex "${t%%=*}")
    [ "$got" = "${t#*=}" ] || { echo "  quad: ${t%%=*} gave '$got', expected ${t#*=}"; ok=0; }
done
for t in 'ldq $36,x' 'adcq #5' 'andq $1234,y' 'eorq ($10),y' 'sbcq ($10,x)' 'cmpq $10,x' 'asrq $1234' 'bitq $10,x' \
         'ldq a' 'lda [$10]' 'lda [$10],y' 'aslq [$10]'; do
    got=$(qhex "$t")
    [ -z "$got" ] || { echo "  quad: '$t' assembled ($got), expected an error"; ok=0; }
done
if [ $ok -eq 1 ]; then
    echo "SUCCESS: quad instructions take the book's names and modes only"
    passed=$((passed + 1))
else
    echo "FAIL: quad instruction names / modes"
    failed=$((failed + 1))
fi

# bbr / bbs: the target an expression (label+3, *+5)
C=build/test/bbrexpr
mkdir -p $C
printf '        * = $2000\nl:      bbr0 $10, l+3\n        bbs1 $10, *+5\n        bbr2 $10, fwd\n        bbs3 $10, fwd-1\n        rts\nfwd:    rts\n' > $C/b.s
if $AS -O0 -o $C/b.bin $C/b.s >/dev/null 2>&1 && [ "$(xxd -p $C/b.bin)" = "0f10009f10022f1004bf10006060" ]; then
    echo "SUCCESS: bbr/bbs targets are expressions"
    passed=$((passed + 1))
else
    echo "FAIL: bbr/bbs target expressions: $(xxd -p $C/b.bin 2>&1)"
    failed=$((failed + 1))
fi

# an @label after a plain label (outside a proc) below 256 in a relocatable
# object: absolute and relocated, not a base-page operand (sta @ld+1 was sta $0A)
C=build/test/autolocal
mkdir -p $C
printf 'f:\n    sta @ld+1\n    sta @ld\n    sta xx+1\n@ld:\n    lda $FFFF,y\nxx: rts\n' > $C/a.s45
if $AS -c -o $C/a.o45 $C/a.s45 >/dev/null 2>&1 &&
   [ "$(./bin/nm45 -r $C/a.o45 | grep -c 'R_WORD *TEXT')" = 3 ] &&
   ./bin/objdump45 -d $C/a.o45 | grep -q '8d 0a 00'; then
    echo "SUCCESS: @labels after a plain label are relocated addresses"
    passed=$((passed + 1))
else
    echo "FAIL: @label after a plain label: $(./bin/objdump45 -d $C/a.o45 2>&1 | grep sta | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# a label on a line of its own runs on into the label after it: there Y is
# what the branches to the first label left too, not only what the one branch
# to the second held (the ldy #0 after @sc_done went: an && whose false path
# stored through a stale Y; #1097, Csmith seed 2122)
C=build/test/label_fallin
mkdir -p $C
printf '    proc _f, W#@_p_x\n    bra @sc_false\n    ldy #0\n    bra @sc_done\n@sc_false:\n    .loop 0\n@sc_done:\n    ldy #0\n    lda #0\n    sta $1234,y\n    rts\n    endproc\n' > $C/a.s45
if $AS -O2 -c -o $C/a.o45 $C/a.s45 >/dev/null 2>&1 &&
   [ "$(./bin/objdump45 -d $C/a.o45 | grep -c 'ldy.*#\$00')" = 2 ]; then
    echo "SUCCESS: a label after a label-only line is fallen into (its ldy stays)"
    passed=$((passed + 1))
else
    echo "FAIL: label after a label-only line: $(./bin/objdump45 -d $C/a.o45 2>&1 | grep -E '^ +[0-9a-f]+:' | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# INW/DEW write both bytes of their word: the optimizer keeps the store
# before them and the loads after them (the store-load pair and the
# redundant-load passes once removed both, fixed in 0ba52be0 / 75238d48)
W=build/test/inw_dew_mem
mkdir -p $W
wd_ok=1; wd_why=""
for op in inw dew; do
    printf '.org $2000\n    lda #$FF\n    sta $10\n    lda #$00\n    sta $11\n    %s $10\n    lda $10\n    cmp #$00\n    bne fail\n    lda $11\n    cmp #$01\n    bne fail\n    lda #$01\n    sta $0400\n    rts\nfail:\n    lda #$FF\n    sta $0400\n    rts\n' $op > $W/$op.s45
    if $AS -O2 $W/$op.s45 -o $W/$op.bin >/dev/null 2>&1; then
        h=$(xxd -p $W/$op.bin | tr -d '\n')
        case $op in inw) o=e310 ;; dew) o=c310 ;; esac
        # sta $10 ... sta $11; op $10; lda $10 ... lda $11
        echo "$h" | grep -q "8510a9008511${o}a510" && echo "$h" | grep -q "a511c901" || { wd_ok=0; wd_why+=" [$op: $h]"; }
    else
        wd_ok=0; wd_why+=" [$op: assembly failed]"
    fi
done
if [ $wd_ok = 1 ]; then
    echo "SUCCESS: -O2 keeps the store before and the loads after INW/DEW"
    passed=$((passed + 1))
else
    echo "FAIL: -O2 around INW/DEW:$wd_why"
    failed=$((failed + 1))
fi

# An index other than X / Y / SP on an instruction that is not BBR / BBS
# (abs,z does not exist: Z indexes only (zp),z and [zp],z) is an error; it
# was taken for BBR's "zp, target" and assembled into the wrong bytes
echo "Testing a Z index outside (zp),z / [zp],z..."
printf '    sbc $1234,z\n' > build/test/asm_absz.s45
printf '    bbr3 $12,lab\n    lda ($10),z\nlab:\n    lda [$10],z\n' > build/test/asm_absz2.s45
if ! ./bin/ca45 build/test/asm_absz.s45 -o build/test/asm_absz.bin 2>build/test/asm_absz.err &&
   grep -q "'sbc \$1234,z': no such addressing mode" build/test/asm_absz.err &&
   ./bin/ca45 build/test/asm_absz2.s45 -o build/test/asm_absz2.bin >/dev/null 2>&1 &&
   [ "$(xxd -p build/test/asm_absz2.bin)" = "3f1202b210eab210" ]; then
    echo "SUCCESS: sbc abs,z is an error; bbr, (zp),z and [zp],z assemble"
else
    echo "FAIL: abs,z: $(cat build/test/asm_absz.err) $(xxd -p build/test/asm_absz2.bin)"
    failed=$((failed + 1))
fi

# #635: what the documentation audit found ca45 doing silently
W635=build/test/asm635
mkdir -p $W635
ok635() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
bad635() { echo "FAIL: $1"; failed=$((failed + 1)); }
# no %, ** or ?: operator, '$' alone: errors naming them; %0101 still a binary literal
for c in '5 % 3|no .%. operator' '5 %11|no .%. operator' '2 ** 3|no .\*\*. operator' '5 ? 1 : 2|no .?:. operator'; do
    e=${c%%|*}; m=${c#*|}
    printf '  .org $1000\n  lda #%s\n' "$e" > $W635/op.s45
    if ! ./bin/ca45 $W635/op.s45 -o $W635/op.bin 2>$W635/op.err && grep -q "ca45 has $m" $W635/op.err; then
        ok635 "'$e' is an error"
    else bad635 "'$e': $(cat $W635/op.err)"; fi
done
printf '  .org $1000\n  lda #%%0101\n  lda #5 + %%0101\n  .byte %%11\n' > $W635/bin.s45
if ./bin/ca45 $W635/bin.s45 -o $W635/bin.bin >/dev/null 2>&1 && [ "$(xxd -p $W635/bin.bin)" = "a905a90a03" ]; then
    ok635 "%0101 is a binary literal (alone and after +)"
else bad635 "binary literals: $(xxd -p $W635/bin.bin)"; fi
printf '  lda $\n' > $W635/dollar.s45
if ! ./bin/ca45 $W635/dollar.s45 -o $W635/dollar.bin 2>$W635/dollar.err && grep -q "hex digits expected after '\$'" $W635/dollar.err &&
   ! grep -q stoul $W635/dollar.err; then
    ok635 "'lda \$' says hex digits are expected"
else bad635 "lda \$: $(cat $W635/dollar.err)"; fi
# a relocatable label times anything (in any position) is an error in -c; 3+lbl is relocated
for e in '2*lbl' '#2*lbl' '-lbl' '2*lbl,x' '#<(2*lbl)' 'lbl&$ff00'; do
    printf '.code\n  lda %s\n  rts\nlbl: rts\n' "$e" > $W635/rel.s45
    if ! ./bin/ca45 -c $W635/rel.s45 -o $W635/rel.o45 2>$W635/rel.err && grep -q "can't be relocated" $W635/rel.err; then
        ok635 "-c: 'lda $e' is an error"
    else bad635 "-c: lda $e: $(cat $W635/rel.err)"; fi
done
printf '.code\n  lda 3+lbl\n  rts\nlbl: rts\n' > $W635/rel3.s45
if ./bin/ca45 -c $W635/rel3.s45 -o $W635/rel3.o45 >/dev/null 2>&1 && ./bin/nm45 -r $W635/rel3.o45 | grep -q "0001  R_WORD      TEXT"; then
    ok635 "-c: 'lda 3+lbl' is relocated"
else bad635 "-c: lda 3+lbl: $(./bin/nm45 -r $W635/rel3.o45 2>&1)"; fi
# push / pop take one register set
printf '  push .a, .x\n' > $W635/push.s45
if ! ./bin/ca45 $W635/push.s45 -o $W635/push.bin 2>$W635/push.err && grep -q "'push' takes one register set" $W635/push.err; then
    ok635 "'push .a, .x' is an error"
else bad635 "push .a, .x: $(cat $W635/push.err)"; fi
# call f, $20: base page (as lda $20); $0020 and $1234 absolute
printf '  .org $2000\n  call f, $20, $0030\n  rts\nf: rts\n' > $W635/call.s45
if ./bin/ca45 -O0 $W635/call.s45 -o $W635/call.bin >/dev/null 2>&1 &&
   [ "$(xxd -p $W635/call.bin)" = "ad310048ad300048a52148a520482012206060" ]; then
    ok635 "call f, \$20 reads base page; \$0030 absolute"
else bad635 "call f, \$20: $(xxd -p $W635/call.bin)"; fi
# a relocation at a segment's first byte (.byte <d1 before anything) is kept
printf '  .byte <d1, >d1\nd1: .byte 1\n' > $W635/b0.s45
if ./bin/ca45 -c $W635/b0.s45 -o $W635/b0.o45 >/dev/null 2>&1 && ./bin/nm45 -r $W635/b0.o45 | grep -q "0000  R_LOWX      TEXT" &&
   ./bin/nm45 -r $W635/b0.o45 | grep -q "0001  R_HIGH      TEXT"; then
    ok635 ".byte <d1 at offset 0 keeps its R_LOWX"
else bad635 ".byte <d1 at offset 0: $(./bin/nm45 -r $W635/b0.o45 2>&1)"; fi
# move.fp: its bytes are emitted (they were zeros), listed, and a file of it alone is written
printf '  move.fp 2, 6, 2\n' > $W635/mfp.s45
rm -f $W635/mfp.bin
if ./bin/ca45 $W635/mfp.s45 -o $W635/mfp.bin -L $W635/mfp.lst >/dev/null 2>&1 &&
   [ "$(xxd -p $W635/mfp.bin)" = "a006b1fda00291fda007b1fda00391fd" ] && grep -q "a0 06 b1 fd     move.fp" $W635/mfp.lst; then
    ok635 "move.fp is assembled and listed"
else bad635 "move.fp: $(xxd -p $W635/mfp.bin 2>&1) $(cat $W635/mfp.lst 2>&1 | head -5)"; fi
# -PNoOpBra names the pass NoOpBra; -PNoNoOpBra turns it off
printf '  .org $2000\n  lda #1\n  bra nx\nnx: sta $d020\n  rts\n' > $W635/nob.s45
./bin/ca45 -O0 -PNoOpBra $W635/nob.s45 -o $W635/nob1.bin >/dev/null 2>&1
./bin/ca45 -O2 -PNoNoOpBra $W635/nob.s45 -o $W635/nob2.bin >/dev/null 2>&1
if [ "$(xxd -p $W635/nob1.bin)" = "a9018d20d060" ] && [ "$(xxd -p $W635/nob2.bin)" = "a90180008d20d060" ]; then
    ok635 "-PNoOpBra enables NoOpBra, -PNoNoOpBra disables it"
else bad635 "-PNoOpBra: $(xxd -p $W635/nob1.bin) / $(xxd -p $W635/nob2.bin)"; fi
# -l: only 1 and 2
if ! ./bin/ca45 -l 3 $W635/nob.s45 -o $W635/l3.bin 2>$W635/l3.err && grep -q "(1 or 2)" $W635/l3.err; then
    ok635 "-l 3 is refused"
else bad635 "-l 3: $(cat $W635/l3.err)"; fi
# the two .const redefinitions say which they are
printf '.const K = 1\n.const K = 2\n' > $W635/rd1.s45
printf 'K = 1\n.const K = 2\n' > $W635/rd2.s45
if ./bin/ca45 $W635/rd1.s45 -o $W635/rd.bin 2>&1 | grep -q "Redefinition of constant symbol 'K' (.const defined twice)" &&
   ./bin/ca45 $W635/rd2.s45 -o $W635/rd.bin 2>&1 | grep -q "Redefinition of symbol 'K' (.const of a name already defined)"; then
    ok635 ".const redefinition messages match their cases"
else bad635 ".const redefinition messages"; fi
# directives with no effect warn
printf '.zp\n.init\n.array_dims 3 4\n.var_field_array a\n.field_count 1\n.field_class f POINTER\n.fixed_prefix_size 2\n  rts\n' > $W635/dir.s45
if ./bin/ca45 $W635/dir.s45 -o $W635/dir.bin 2>$W635/dir.err >/dev/null && [ "$(grep -c "is accepted and ignored" $W635/dir.err)" = 7 ]; then
    ok635 ".zp, .init and the striped-array metadata directives warn"
else bad635 "ignored directives: $(cat $W635/dir.err)"; fi

# #715: a flat binary's segments at their own addresses whatever the segment order; overlapping ones an error;
# a segment with no .org of its own still goes after the others
T715=build/test/seg715; mkdir -p $T715; ok715=1
for ord in "code, data" "data, code"; do
    printf "        .segmentOrder $ord\n        .segment \"code\"\n        .org \$1000\nstart:  lda msg\n        rts\n        .segment \"data\"\n        .org \$1100\nmsg:    .byte 1, 2\n" > $T715/two.s45
    ./bin/ca45 $T715/two.s45 -o $T715/two.prg >/dev/null 2>&1 || ok715=0
    [ "$(stat -c %s $T715/two.prg 2>/dev/null)" = 260 ] && [ "$(xxd -p -l 6 $T715/two.prg)" = 0010ad001160 ] &&
        [ "$(xxd -p -s 258 $T715/two.prg)" = 0102 ] || ok715=0
done
printf '        .segmentOrder data, code\n        .segment "code"\n        .org $1000\n        lda #1\n        rts\n        .segment "data"\n        .org $1002\n        .byte 9\n' > $T715/ov.s45
./bin/ca45 $T715/ov.s45 -o $T715/ov.prg > $T715/ov.txt 2>&1 && ok715=0
grep -qF "flat binary: segment 'data' at \$1002-\$1002 overlaps segment 'code' at \$1000-\$1002" $T715/ov.txt || ok715=0
printf '        .segmentOrder code, data\n        .segment "code"\n        .org $1000\n        lda msg\n        rts\n        .segment "data"\nmsg:    .byte 1, 2\n' > $T715/noorg.s45
./bin/ca45 $T715/noorg.s45 -o $T715/noorg.bin >/dev/null 2>&1 && [ "$(xxd -p $T715/noorg.bin)" = ad0000600102 ] || ok715=0
if [ $ok715 = 1 ]; then
    echo "SUCCESS: flat binary: segments at their addresses in either order, an overlap an error, one without .org after (#715)"
    passed=$((passed + 1))
else
    echo "FAIL: flat binary segment placement (#715): $(cat $T715/ov.txt; xxd -p $T715/noorg.bin)"
    failed=$((failed + 1))
fi

# #716: .zar declares <proc>__zar itself (its operands relocated without .extern); a block without its
# cc45.zarsize.<proc> export: ca45 -c and ln45 warn
T716=build/test/zar716; mkdir -p $T716; ok716=1
printf '        .global _fill\nproc _fill\n        .func_flags zp_call\n        .zar $80, 2\n        lda $10\n        sta $80\n        lda $11\n        sta $81\n        ldy #0\n        lda #$5A\n        sta ($80),y\nendproc\n' > $T716/zar.s45
./bin/ca45 -c $T716/zar.s45 -o $T716/zar.o45 > $T716/ca.txt 2>&1 || ok716=0
[ "$(./bin/nm45 -r $T716/zar.o45 | grep -c 'R_LOWX *EXTERN *_fill__zar')" = 3 ] || ok716=0
grep -q "zar.s45:4: warning: the .zar block of '_fill' has no size" $T716/ca.txt || ok716=0
printf 'unsigned char buf[2];\nextern void fill(unsigned char *p);\nint main(void) { fill(buf); return buf[0] == 0x5A ? 0 : 1; }\n' > $T716/zmain.c
./bin/cc45 -O2 -c $T716/zmain.c -o $T716/zmain.o45 >/dev/null 2>&1 &&
    ./bin/ln45 -basic -o $T716/zar.prg $T716/zmain.o45 $T716/zar.o45 lib/build/c45.lib > $T716/ln.txt 2>&1 || ok716=0
grep -q "ln45: warning: '_fill__zar' (in .*zar.o45): no cc45.zarsize._fill" $T716/ln.txt || ok716=0
# with the size exported: neither warns
printf '        .global cc45.zarsize._fill\ncc45.zarsize._fill = 2\n' | cat - $T716/zar.s45 > $T716/zar2.s45
./bin/ca45 -c $T716/zar2.s45 -o $T716/zar2.o45 > $T716/ca2.txt 2>&1 && ! grep -q warning $T716/ca2.txt || ok716=0
./bin/ln45 -basic -o $T716/zar2.prg $T716/zmain.o45 $T716/zar2.o45 lib/build/c45.lib > $T716/ln2.txt 2>&1 && ! grep -q 'zarsize' $T716/ln2.txt || ok716=0
if [ $ok716 = 1 ]; then
    echo "SUCCESS: .zar declares <proc>__zar itself; a block without cc45.zarsize: ca45 -c and ln45 warn (#716)"
    passed=$((passed + 1))
else
    echo "FAIL: .zar import / size (#716): $(cat $T716/ca.txt $T716/ln.txt $T716/ca2.txt $T716/ln2.txt; ./bin/nm45 -r $T716/zar.o45)"
    failed=$((failed + 1))
fi

# #730: error messages said once: a located message not wrapped again, the file not named twice, a directive
# outside a proc one error (its arguments not "Unknown instruction")
T730=build/test/msg730; mkdir -p $T730; ok730=1
printf ' nop\n' > $T730/n.s45
./bin/ca45 $T730/n.s45 -o $T730/n.bin > $T730/n.txt 2>&1
[ "$(grep -c 'error:' $T730/n.txt)" = 1 ] && ! grep -q 'Error parsing instruction' $T730/n.txt || ok730=0
printf '.extern x\n    lda x*3\n' > $T730/t.s45
./bin/ca45 -c $T730/t.s45 -o $T730/t.o45 > $T730/t.txt 2>&1
grep -q "^$T730/t.s45:2:1: error: 'x' is resolved at link time" $T730/t.txt || ok730=0
printf '.zp_uses $10\n.reg_clobbers A\n' > $T730/z.s45
./bin/ca45 -c $T730/z.s45 -o $T730/z.o45 > $T730/z.txt 2>&1
grep -q 'outside proc/endproc block' $T730/z.txt && ! grep -q 'Unknown instruction' $T730/z.txt || ok730=0
if [ $ok730 = 1 ]; then echo "SUCCESS: ca45 messages: said once, the file named once, no 'Unknown instruction' after a misplaced directive (#730)"
else echo "FAIL: ca45 message text (#730): $(cat $T730/n.txt $T730/t.txt $T730/z.txt)"; failed=$((failed + 1)); fi

# #732: ln45 -v gives each 'unused global symbol' once (resolveSymbols runs again with base-page blocks)
printf 'int g(int);\nint f(int a){ int i,s=0; for(i=0;i<a;i++) s+=g(i)+i; return s+a; }\n' > $T730/z.c
printf 'int f(int);\nint g(int x){return x+1;}\nint unused2(void){return 2;}\nint main(void){ return f(4) == 24 ? 0 : 1; }\n' > $T730/zm.c
./bin/cc45 -O2 -c $T730/z.c -o $T730/z.o45 >/dev/null 2>&1 && ./bin/cc45 -O2 -c $T730/zm.c -o $T730/zm.o45 >/dev/null 2>&1
U=$(./bin/ln45 -v -basic -o $T730/zz.prg $T730/z.o45 $T730/zm.o45 lib/build/c45.lib 2>&1 | grep 'unused global symbol')
if [ -n "$U" ] && [ "$(sort <<< "$U" | uniq -d | wc -l)" = 0 ] && grep -q "'_unused2'" <<< "$U"; then
    echo "SUCCESS: ln45 -v: each unused global symbol reported once (#732)"
else echo "FAIL: ln45 -v duplicate warnings (#732): $(sort <<< "$U" | uniq -c | head -3)"; failed=$((failed + 1)); fi

# #861: an equate of a relocatable label (AL = buf) is that label's kind in -c:
# its uses relocated, absolute (it was buf's segment offset as a constant:
# lda $0c, a base-page read); before or after the label, an equate of an
# equate; one holding the label other than plus or minus constants an error;
# end - buf still a constant
T861=build/test/asm861
mkdir -p $T861
r861=1
for pos in before after; do
    { echo '.global _f'
      [ $pos = before ] && echo 'AL = buf'
      echo 'CFG = buf'; echo 'C_MAC = CFG+16'
      echo '.segment "bss"'; echo 'buf: .res 40'; echo 'bend:'
      [ $pos = after ] && echo 'AL = buf'
      echo 'N = bend - buf'
      printf '.segment "code"\nproc _f\n    lda buf+12\n    lda AL+12\n    lda buf+3,x\n    lda AL+3,x\n    lda C_MAC\n    lda #N\n    lda #<AL\n    rts\nendproc\n'
    } > $T861/eq.s45
    ./bin/ca45 -c $T861/eq.s45 -o $T861/eq.o45 2>$T861/eq.err >/dev/null || { r861=0; echo "  $pos: $(cat $T861/eq.err)"; continue; }
    D=$(./bin/objdump45 -d $T861/eq.o45 | grep -oE '^ *[0-9a-f]{4}:\s+([0-9a-f]{2} ?)+' | sed -E 's/^ *[0-9a-f]{4}:\s+//; s/ +$//' | tr '\n' '|')
    [ "$D" = "ad 0c 00|ad 0c 00|bd 03 00|bd 03 00|ad 10 00|a9 28|a9 00|60|" ] || { r861=0; echo "  $pos: $D"; }
    [ "$(./bin/nm45 -r $T861/eq.o45 | grep -c 'R_WORD *BSS')" = 5 ] || { r861=0; echo "  $pos: $(./bin/nm45 -r $T861/eq.o45)"; }
done
# linked: AL+12 is buf+12
printf '.segment "code"\n    lda buf+12\n    lda AL+12\n    rts\nAL = buf\n.segment "bss"\n    .res 3\nbuf: .res 40\n' > $T861/ln.s45
if ./bin/ca45 -c $T861/ln.s45 -o $T861/ln.o45 >/dev/null 2>&1 && ./bin/ln45 -t 0x2000 -o $T861/ln.bin $T861/ln.o45 >/dev/null 2>&1; then
    B=$(xxd -p -l 6 $T861/ln.bin)
    [ "${B:0:6}" = "${B:6:6}" ] && [ "${B:0:2}" = ad ] && [ "${B:2:4}" != 0f00 ] || { r861=0; echo "  linked: $B"; }
else r861=0; echo "  link failed"; fi
for e in 'buf*2' 'buf>>1' '-buf' 'buf+buf'; do
    printf '.segment "bss"\nbuf: .res 4\n.segment "code"\nX = %s\n    lda X\n    rts\n' "$e" > $T861/bad.s45
    if ./bin/ca45 -c $T861/bad.s45 -o $T861/bad.o45 2>$T861/bad.err >/dev/null || ! grep -q "'X = ...' can't be relocated" $T861/bad.err; then
        r861=0; echo "  X = $e: $(cat $T861/bad.err)"
    fi
done
if [ $r861 = 1 ]; then
    echo "SUCCESS: an equate of a relocatable label is relocated (#861)"
else echo "FAIL: an equate of a relocatable label is relocated (#861)"; failed=$((failed + 1)); fi
# #<expr / #>expr with two names (#>(buf + DN - 6)) was refused ("in part":
# the check moved the byte, not expr) and with the label after a constant
# (#>(DN + buf)) got no relocation; linked they are the bytes of buf + 294.
# 2*buf and buf + buf stay errors
i861=1
for e in 'lda #>(buf + DN - 6)|a921' 'lda #<(buf + DN - 6)|a92b' 'lda #>(DN + buf - 6)|a921' 'lda #>(buf + (DN - 6))|a921' \
         'lda #>(bend - buf + DN)|a902' '.byte <(DN + buf - 6), >(DN + buf - 6)|2b21'; do
    printf 'DN = 300\n.segment "bss"\n    .res 2\nbuf: .res 400\nbend:\n.segment "code"\n    %s\n    rts\n' "${e%%|*}" > $T861/imm.s45
    rm -f $T861/imm.bin
    ./bin/ca45 -c $T861/imm.s45 -o $T861/imm.o45 >/dev/null 2>&1 && ./bin/ln45 -t 0x2000 -o $T861/imm.bin $T861/imm.o45 >/dev/null 2>&1
    [ -f $T861/imm.bin ] && [ "$(xxd -p -l 2 $T861/imm.bin)" = "${e#*|}" ] || { i861=0; echo "  ${e%%|*}: $(xxd -p -l 2 $T861/imm.bin 2>&1)"; }
done
for e in 'lda #>(2*buf + DN)' 'lda #<(buf + buf + DN)'; do
    printf 'DN = 300\n.segment "bss"\nbuf: .res 4\n.segment "code"\n    %s\n    rts\n' "$e" > $T861/imm.s45
    ./bin/ca45 -c $T861/imm.s45 -o $T861/imm.o45 >/dev/null 2>$T861/imm.err && { i861=0; echo "  $e: accepted"; }
    grep -q "can't be relocated" $T861/imm.err || { i861=0; echo "  $e: $(cat $T861/imm.err)"; }
done
if [ $i861 = 1 ]; then
    echo "SUCCESS: #<(lbl + a + b) and #>(a + lbl) are relocated"
else echo "FAIL: #<(lbl + a + b) and #>(a + lbl) are relocated"; failed=$((failed + 1)); fi

# #864: a proc may not take the name of a label, equate, .const, .var or proc,
# nor a label / equate / .var a proc's, in either order (uses of the name all
# took the proc's address: lda of a BSS variable read the proc's code, no
# message). .global / .extern before the proc and a label of that name inside
# another proc are not definitions of it
T864=build/test/asm864
mkdir -p $T864
r864=1
for src in '.global _f\n.segment "bss"\ntwice: .res 4\n.segment "code"\nproc _f\n    lda twice\n    jsr twice\n    rts\nendproc\nproc twice\n    rts\nendproc\n' \
           'proc twice\n    rts\nendproc\n.segment "bss"\ntwice: .res 4\n' \
           'twice = $1234\nproc twice\n    rts\nendproc\n' 'proc twice\n    rts\nendproc\ntwice = $1234\n' \
           '.const twice = 3\nproc twice\n    rts\nendproc\n' '.var twice = 3\nproc twice\n    rts\nendproc\n' \
           'proc twice\n    rts\nendproc\n.var twice = 3\n' 'proc twice\n    rts\nendproc\nproc twice\n    rts\nendproc\n'; do
    printf "$src" > $T864/dup.s45
    ./bin/ca45 -c $T864/dup.s45 -o $T864/dup.o45 >/dev/null 2>$T864/dup.err && { r864=0; echo "  accepted: $src"; }
    grep -qiE "duplicate (symbol|label) 'twice'" $T864/dup.err || { r864=0; echo "  $src: $(cat $T864/dup.err)"; }
done
printf '.global _f\n.segment "bss"\ntwice: .res 4\n.segment "code"\nproc _f\n    lda twice\n    rts\nendproc\nproc twice\n    rts\nendproc\n' > $T864/msg.s45
./bin/ca45 -c $T864/msg.s45 -o $T864/msg.o45 >/dev/null 2>$T864/msg.err
grep -q "msg.s45:9:1: error: duplicate symbol 'twice': proc 'twice' and a label of that name (line 3)" $T864/msg.err ||
    { r864=0; echo "  the message: $(cat $T864/msg.err)"; }
for src in '.global f\n.global g\nproc f\n    jsr g\n    rts\nendproc\nproc g\n    rts\nendproc\n' \
           '.extern g\nproc f\n    jsr g\n    rts\nendproc\nproc g\n    rts\nendproc\n' \
           'proc f\ntwice:\n    rts\nendproc\nproc twice\n    rts\nendproc\n'; do
    printf "$src" > $T864/ok.s45
    ./bin/ca45 -c $T864/ok.s45 -o $T864/ok.o45 >/dev/null 2>&1 || { r864=0; echo "  rejected: $src"; }
done
if [ $r864 = 1 ]; then
    echo "SUCCESS: a proc and a label, equate or .var of one name are an error (#864)"
else echo "FAIL: a proc and a label, equate or .var of one name are an error (#864)"; failed=$((failed + 1)); fi

# A symbol named as a mnemonic (zero, plx, pop: ca45's simulated ops and the
# 45GS02's instructions) is a symbol in an operand: an absolute address with a
# relocation, as any other. It was the base page's (adcq ZERO: adcq $00), so
# Poly1305 added base-page bytes and basic_gfxa's plx lived at $C0.
T912=build/test/mnemsym; mkdir -p $T912
printf '.segment "data"\nZERO:   .dword 0\n.segment "bss"\nplx:    .res 2\n.segment "code"\nproc f\n    ldq ZERO\n    adcq ZERO\n    sta plx\n    lda plx+1\n    jsr pop\n    plx\nl:  pha\n    rts\nendproc\npop:\n    pla\n    rts\n.segment "data"\n    .word ZERO, pop\n' > $T912/m.s45
if ./bin/ca45 -c $T912/m.s45 -o $T912/m.o45 >/dev/null 2>$T912/m.err &&
   D=$(./bin/objdump45 -d $T912/m.o45) &&
   echo "$D" | grep -q 'ldq	\$0000	; <DATA+\$0>' && echo "$D" | grep -q 'adcq	\$0000	; <DATA+\$0>' &&
   echo "$D" | grep -q 'sta	\$0000	; <BSS+\$0>' && echo "$D" | grep -q 'lda	\$0001	; <BSS+\$1>' &&
   echo "$D" | grep -q '20 .. 00    	jsr' && echo "$D" | grep -qE '^ *[0-9a-f]+:	fa +	plx' &&
   echo "$D" | grep -qE '^ *[0-9a-f]+:	48 +	pha' &&
   [ "$(./bin/nm45 -r $T912/m.o45 | grep -c 'R_WORD')" -ge 6 ]; then
    echo "SUCCESS: a symbol named as a mnemonic is a symbol in an operand (#912)"
else
    echo "FAIL: a symbol named as a mnemonic is a symbol in an operand (#912): $(cat $T912/m.err) $(./bin/objdump45 -d $T912/m.o45 2>&1 | grep -E 'ldq|adcq|sta|lda|jsr|plx|pha' | tr '\n' ';')"
    failed=$((failed + 1))
fi

echo "Testing pha / pla as tay / tya (#1272)..."
# the doubling of A:X (asl / pha / txa / rol / tax / pla), Y not read after:
# tay / tya; kept with Y read after, or written and read between
PT=$($AS -c -O2 -Roptimizer src/test-resources/test_pha_tay.s45 -o build/test/test_pha_tay.o45 2>&1 |
     grep -o 'asm:[0-9]*: \[pha-to-tay\]' | tr '\n' ' ')
PTB=$(./bin/objdump45 -d build/test/test_pha_tay.o45 2>/dev/null | tail -n +2 | awk -F'\t' '{print $2}' | tr -d ' \n')
# (_dbl: asl / tay / txa / rol / tax / tya; _keep_y and _keep_mid: pha, pla)
if [ "$PT" = "asm:13: [pha-to-tay] " ] &&
   [ "$PTB" = "a530a6310aa88a2aaa988d00048e0104600a488a2a68990004600a48a0018c0204688d000460" ]; then
    echo "SUCCESS: pha / pla as tay / tya only where Y is free"
    passed=$((passed + 1))
else
    echo "FAIL: pha / pla as tay / tya (#1272): $PT / $PTB"
    failed=$((failed + 1))
fi

# Pass 2 settles (#946): a name defined twice (E = 8 ... E = 4: each part of
# the file its own value), a loop whose label is its only reset point
# (hw_raster.s45) and the library's two that ran to the 100-iteration limit
# (silently, until it warned): no warning, the right bytes
T946=build/test/settle946
rm -rf $T946; mkdir -p $T946
printf '.segment "code"\nE = 8\n    lda $10\n    sta $1000+E\nE = 4\n    sta $1000+E\n    rts\n' > $T946/eq.s45
s946_ok=1
./bin/ca45 -c $T946/eq.s45 -o $T946/eq.o45 > $T946/eq.err 2>&1 || s946_ok=0
grep -q "did not settle" $T946/eq.err && s946_ok=0
./bin/objdump45 -d $T946/eq.o45 2>/dev/null | grep -q "8d 08 10" || s946_ok=0
./bin/objdump45 -d $T946/eq.o45 2>/dev/null | grep -q "8d 04 10" || s946_ok=0
for f in hw_raster basic_gfxa; do
    ./bin/ca45 -c -ffunction-sections lib/stdlib_asm/$f.s45 -o $T946/$f.o45 > $T946/$f.err 2>&1 || s946_ok=0
    grep -q "did not settle" $T946/$f.err && s946_ok=0
done
if [ $s946_ok = 1 ]; then
    echo "SUCCESS: pass 2 settles: a name defined twice, a loop label its own reset point (#946)"
else
    echo "FAIL: pass 2 settles (#946): $(cat $T946/*.err | grep -v '^Object' | head -3)"
    failed=$((failed + 1))
fi

if [ $failed -eq 0 ]; then
    echo "All assembler feature tests passed!"
    exit 0
else
    echo "$failed tests failed."
    exit 1
fi
