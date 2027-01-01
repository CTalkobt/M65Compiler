#!/bin/bash
# test_target.sh — --target (C64 target, phase 0; include/Target.hpp): the
# names the tools take, cc45's predefines, ca45's CPU, ln45's BASIC stub,
# -prg address and its check of the objects' target. A C64 program linked from
# a hand-written 6502 object is run on mmemu's C64 when mmemu-cli is installed.
cd "$(dirname "$0")/../.." || exit 1
T=build/test/target
mkdir -p $T
passed=0
failed=0
pass() { passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }

echo 'int main(void) { return 0; }' > $T/m.c
cat > $T/p.c <<'EOF'
#ifdef __MEGA65__
mega65
#endif
#ifdef __45GS02__
gs02
#endif
#ifdef __C64__
c64
#endif
#ifdef __C64U__
c64u
#endif
#ifdef __6502__
fam6502
#endif
EOF

# unknown names
./bin/cc45 --target=vic20 -E $T/p.c -o - > /dev/null 2> $T/e1 && fail "cc45 --target=vic20 accepted" ||
    { grep -q "unknown target 'vic20'" $T/e1 && pass || fail "cc45 --target=vic20: $(cat $T/e1)"; }
./bin/ca45 --target=vic20 $T/none.s > /dev/null 2> $T/e2 && fail "ca45 --target=vic20 accepted" ||
    { grep -q "unknown target 'vic20'" $T/e2 && pass || fail "ca45 --target=vic20: $(cat $T/e2)"; }
./bin/ln45 --target=vic20 -o $T/x.prg 2> $T/e3 && fail "ln45 --target=vic20 accepted" ||
    { grep -q "unknown target 'vic20'" $T/e3 && pass || fail "ln45 --target=vic20: $(cat $T/e3)"; }

# predefines: the MEGA65's by default; __C64__ (not __MEGA65__ / __45GS02__)
# with --target=c64 or CC45_TARGET=c64; __C64U__ with -DC64U as well
D=$(./bin/cc45 -E $T/p.c -o - 2>/dev/null | grep -E '^[a-z0-9]+$' | tr '\n' ' ')
[ "$D" = "mega65 gs02 fam6502 " ] && pass || fail "default predefines: '$D'"
D=$(./bin/cc45 --target=c64 -E $T/p.c -o - 2>/dev/null | grep -E '^[a-z0-9]+$' | tr '\n' ' ')
[ "$D" = "c64 fam6502 " ] && pass || fail "--target=c64 predefines: '$D'"
D=$(./bin/cc45 --target=c64 -DC64U -E $T/p.c -o - 2>/dev/null | grep -E '^[a-z0-9]+$' | tr '\n' ' ')
[ "$D" = "c64 c64u fam6502 " ] && pass || fail "--target=c64 -DC64U predefines: '$D'"
D=$(CC45_TARGET=c64 ./bin/cc45 -E $T/p.c -o - 2>/dev/null | grep -E '^[a-z0-9]+$' | tr '\n' ' ')
[ "$D" = "c64 fam6502 " ] && pass || fail "CC45_TARGET=c64 predefines: '$D'"
D=$(./bin/cc45 -DC64U -E $T/p.c -o - 2>/dev/null | grep -E '^[a-z0-9]+$' | tr '\n' ' ')
[ "$D" = "mega65 gs02 fam6502 " ] && pass || fail "-DC64U alone (mega65): '$D'"

# ca45 --cpu 6502: the 6502's instructions only (ldz an error); --target=c64:
# 45GS02 code lowered (ldz #5: through a free register into __zr, $02);
# __C64__ for #ifdef
printf '    ldz #5\n    rts\n' > $T/z.s
./bin/ca45 --cpu 6502 -c $T/z.s -o $T/z.o45 > /dev/null 2>&1 && fail "ca45 --cpu 6502 took ldz" || pass
if ./bin/ca45 --target=c64 -c $T/z.s -o $T/z.o45 > /dev/null 2>&1; then
    Z=$(./bin/objdump45 -d --cpu 6502 $T/z.o45 | grep -E '^ +[0-9a-f]+:' | awk -F'\t' '{print $2}' | tr -d ' ' | tr -d '\n')
    # (ld? #5 / st? $02, the register saved in $03 around it when it may be read)
    echo "$Z" | grep -qE '(a9|a2|a0)05(85|86|84)02' && pass || fail "ca45 --target=c64: ldz #5 lowered as '$Z'"
else
    fail "ca45 --target=c64 did not lower ldz"
fi
# bit abs,x (the 65C02's): A to $03, the byte to $04, A back, bit $04
printf '    bit $1234,x\n    rts\n' > $T/b.s
if ./bin/ca45 --target=c64 -c $T/b.s -o $T/b.o45 > /dev/null 2>&1; then
    Z=$(./bin/objdump45 -d --cpu 6502 $T/b.o45 | grep -E '^ +[0-9a-f]+:' | awk -F'\t' '{print $2}' | tr -d ' ' | tr -d '\n')
    [ "$Z" = "8503bd34128504a5032404" ] || [ "$Z" = "8503bd34128504a503240460" ] && pass ||
        fail "ca45 --target=c64: bit abs,x lowered as '$Z'"
else
    fail "ca45 --target=c64 did not lower bit abs,x"
fi
cat > $T/c.s <<'EOF'
#ifdef __C64__
    lda #$AA
#else
    lda #$55
#endif
    sta $C0C0
    lda #$01
    sta $C0C1
    rts
EOF
./bin/ca45 --target=c64 -c $T/c.s -o $T/c.o45 > $T/e4 2>&1 && pass || fail "ca45 --target=c64 on 6502 code: $(cat $T/e4)"

# ln45 --target=c64 -basic: 10 SYS2061 at $0801, the code at $080D
./bin/ln45 --target=c64 -basic -o $T/c.prg $T/c.o45 > $T/e5 2>&1 || fail "ln45 --target=c64 -basic: $(cat $T/e5)"
H=$(xxd -p -l 16 $T/c.prg 2>/dev/null)
[ "${H:0:28}" = "01080b080a009e32303631000000" ] && [ "${H:28:4}" = "a9aa" ] && pass ||
    fail "ln45 --target=c64 -basic: the stub is $H"
CC45_TARGET=c64 ./bin/ln45 -basic -o $T/c2.prg $T/c.o45 > /dev/null 2>&1
cmp -s $T/c.prg $T/c2.prg && pass || fail "CC45_TARGET=c64 ln45: not the --target=c64 PRG"
./bin/ln45 --target=c64 -prg -o $T/c3.prg $T/c.o45 > /dev/null 2>&1
[ "$(xxd -p -l 2 $T/c3.prg 2>/dev/null)" = "0108" ] && pass || fail "ln45 --target=c64 -prg: not at \$0801"
# (the MEGA65's unchanged)
./bin/ca45 -c $T/c.s -o $T/m.o45 > /dev/null 2>&1
./bin/ln45 -basic -o $T/m.prg $T/m.o45 > /dev/null 2>&1
[ "$(xxd -p -l 14 $T/m.prg 2>/dev/null)" = "01200b200a009e38323035000000" ] && pass ||
    fail "ln45 -basic (mega65): $(xxd -p -l 14 $T/m.prg)"

# an object of the c64 target (cc45 --target=c64 exports cc45.target.c64)
# refused in a MEGA65 link, taken in a c64 one
cat > $T/k.s <<'EOF'
    .global cc45.target.c64
    cc45.target.c64 = 1
    rts
EOF
./bin/ca45 --target=c64 -c $T/k.s -o $T/k.o45 > /dev/null 2>&1
./bin/ln45 -basic -o $T/k.prg $T/k.o45 > /dev/null 2> $T/e6 && fail "ln45 (mega65) linked a c64 object" ||
    { grep -q 'compiled for --target=c64' $T/e6 && pass || fail "ln45 (mega65) on a c64 object: $(cat $T/e6)"; }
./bin/ln45 --target=c64 -basic -o $T/k.prg $T/k.o45 > $T/e7 2>&1 && pass || fail "ln45 --target=c64 on a c64 object: $(cat $T/e7)"

# the PRG on a C64 (mmemu): $AA, $01 at $C0C0
MMEMU=$(command -v mmemu-cli || ls ~/.local/bin/mmemu-cli 2>/dev/null)
if [ -n "$MMEMU" ]; then
    rm -f $T/c.dump
    timeout 60 "$MMEMU" -m c64 -i $T/c.prg --run --speed max --steps 20000000 --dumpmem $T/c.dump < /dev/null > /dev/null 2>&1
    [ "$(xxd -s $((16#C0C0)) -l 2 -p $T/c.dump 2>/dev/null)" = "aa01" ] && pass ||
        fail "the C64 PRG on mmemu: $(xxd -s $((16#C0C0)) -l 2 -p $T/c.dump 2>/dev/null)"
else
    echo "SKIP: the C64 PRG on mmemu (mmemu-cli not installed)"
fi

# C64 float multiply in RAM = the BASIC ROM's FMULT, bit for bit (#1403)
if [ -n "$MMEMU" ]; then
    rm -f $T/fm.dump
    if ./bin/cc45 --target=c64 -O2 -c src/test-resources/test_c64_fmul.c -o $T/fm.o45 > $T/fm.log 2>&1 &&
       ./bin/ln45 --target=c64 -basic -o $T/fm.prg $T/fm.o45 lib/build/c64/c64.lib >> $T/fm.log 2>&1; then
        timeout 300 "$MMEMU" -m c64 -i $T/fm.prg --run --speed max --steps 400000000 --dumpmem $T/fm.dump < /dev/null > /dev/null 2>&1
        [ "$(xxd -s $((16#C0D4)) -l 3 -p $T/fm.dump 2>/dev/null)" = "0000aa" ] && pass ||
            fail "C64 __float_mul vs the ROM's FMULT: $(xxd -s $((16#C0C0)) -l 23 -p $T/fm.dump 2>/dev/null)"
    else
        fail "test_c64_fmul.c: $(head -3 $T/fm.log)"
    fi
else
    echo "SKIP: C64 __float_mul vs the ROM (mmemu-cli not installed)"
fi

# the 6502's stable undocumented instructions (#1241): .cpu 6510x / --cpu 6502x
cat > $T/u.s <<'EOF2'
    .cpu 6510x
    * = $1000
    lax $12
    lax $12,y
    lax $1234
    lax $1234,y
    lax ($12,x)
    lax ($12),y
    sax $12
    sax $12,y
    sax $1234
    sax ($12,x)
    dcp $12
    dcp $1234,x
    dcp ($12),y
    isc $12,x
    isc $1234,y
    slo $12
    rla $1234
    sre ($12,x)
    rra $12,x
    anc #$0f
    alr #$fe
    arr #$80
    sbx #3
    nop #1
    nop $12
    nop $12,x
    nop $1234
    nop $1234,x
    nop
EOF2
want="a712b712af3412bf3412a312b312871297128f34128312c712df3412d312f712fb341207122f341243127712"
want="${want}0b0f4bfe6b80cb03800104121412"
want="${want}0c34121c3412ea"
./bin/ca45 -O2 $T/u.s -o $T/u.bin > $T/u.log 2>&1 && [ "$(xxd -p $T/u.bin | tr -d '\n')" = "$want" ] && pass ||
    fail ".cpu 6510x: $(xxd -p $T/u.bin | tr -d '\n') (want $want) $(head -3 $T/u.log)"
# objdump45 --source --cpu 6510 writes them by name (.cpu 6510x): assembled back the same
./bin/objdump45 --source --cpu 6510 $T/u.bin > $T/u_src.s 2>&1 && ./bin/ca45 $T/u_src.s -o $T/u_rt.bin > /dev/null 2>&1 &&
    cmp -s $T/u.bin $T/u_rt.bin && grep -q '^ *lax \$12$' $T/u_src.s && pass || fail "objdump45 --source of 6510x code ($T/u_src.s)"
# under --target=c64 too (the lowering leaves them alone)
printf '    .cpu 6510x\n    * = $1000\n    lax $12\n    ldx #0\n    rts\n' > $T/u6.s
./bin/ca45 --target=c64 $T/u6.s -o $T/u6.bin > $T/u6.log 2>&1 && [ "$(xxd -p $T/u6.bin)" = "a712a20060" ] && pass ||
    fail "--target=c64 with .cpu 6510x: $(xxd -p $T/u6.bin) $(head -3 $T/u6.log)"
# --cpu 6502x without the directive; the optimizer leaves the file as written
printf '    * = $1000\n    lda #1\n    lda #2\n    sax $10\n    rts\n' > $T/u2.s
./bin/ca45 -O2 --cpu 6502x $T/u2.s -o $T/u2.bin > $T/u2.log 2>&1 && [ "$(xxd -p $T/u2.bin)" = "a901a902871060" ] && pass ||
    fail "--cpu 6502x: $(xxd -p $T/u2.bin) $(head -3 $T/u2.log)"
# without 6510x the names are plain names (a label), and on the 45GS02 too
printf '    * = $1000\nlax:\n    .word lax\n' > $T/u3.s
./bin/ca45 $T/u3.s -o $T/u3.bin > /dev/null 2>&1 && [ "$(xxd -p $T/u3.bin)" = "0010" ] && pass || fail "lax as a label: $(xxd -p $T/u3.bin)"
printf '    .cpu 6502\n    * = $1000\n    lax $12\n' > $T/u4.s
! ./bin/ca45 $T/u4.s -o $T/u4.bin > /dev/null 2>&1 && pass || fail ".cpu 6502 took lax"
# the unstable ones are not there; 45GS02 instructions still refused
printf '    .cpu 6510x\n    * = $1000\n    ldz #1\n' > $T/u5.s
! ./bin/ca45 $T/u5.s -o $T/u5.bin > /dev/null 2>&1 && pass || fail ".cpu 6510x took ldz"
# -fundocumented (#1241): --target=c64's peepholes with the stable undocumented instructions
printf '    * = $c000\n    lda $12\n    tax\n    ldx $1234,y\n    txa\n    dec $40\n    cmp $40\n    inc $4000,x\n    sbc $4000,x\n    asl $41\n    ora $41\n    rol $42\n    and $42\n    lsr $43\n    eor $43\n    ror $44\n    adc $44\n    txa\n    sec\n    sbc #3\n    tax\n    lda $20,x\n    tax\n    ldx $13\nloop:\n    txa\n    dex\n    bne loop\n    rts\n' > $T/pu.s
want=a712bf3412c740ff004007412742474367448acb038ab520aaa6138acad0fc60
./bin/ca45 --target=c64 -fundocumented $T/pu.s -o $T/pu.bin > $T/pu.log 2>&1 && [ "$(xxd -p $T/pu.bin | tr -d '\n')" = "$want" ] && pass ||
    fail "-fundocumented peepholes: $(xxd -p $T/pu.bin | tr -d '\n') (want $want) $(head -3 $T/pu.log)"
# without it: as written
./bin/ca45 --target=c64 $T/pu.s -o $T/pu0.bin > /dev/null 2>&1 && [ "$(stat -c %s $T/pu0.bin)" = 48 ] && pass ||
    fail "--target=c64 without -fundocumented changed the code ($(stat -c %s $T/pu0.bin) bytes, want 48)"
# sbx only where V is not read after it
printf '    * = $c000\n    txa\n    sec\n    sbc #3\n    tax\n    bvs out\n    rts\nout:\n    rts\n' > $T/pv.s
./bin/ca45 --target=c64 -fundocumented $T/pv.s -o $T/pv.bin > /dev/null 2>&1 && [ "$(xxd -p $T/pv.bin | tr -d '\n')" = "8a38e903aa70016060" ] && pass ||
    fail "-fundocumented: sbx where V is read: $(xxd -p $T/pv.bin | tr -d '\n')"
# test_c64_unpack.c's streams (#1307): the committed header is what pack45 makes now
if src/test/gen_c64_unpack_stream.sh ./bin/pack45 $T/cu.h 2> $T/cu.err && cmp -s $T/cu.h src/test-resources/c64_unpack_stream.h; then
    pass
else
    fail "src/test-resources/c64_unpack_stream.h is not what pack45 makes now: run src/test/gen_c64_unpack_stream.sh ./bin/pack45 src/test-resources/c64_unpack_stream.h $(cat $T/cu.err)"
fi

echo "Target tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
