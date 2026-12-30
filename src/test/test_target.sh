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

# test_c64_unpack.c's streams (#1307): the committed header is what pack45 makes now
if src/test/gen_c64_unpack_stream.sh ./bin/pack45 $T/cu.h 2> $T/cu.err && cmp -s $T/cu.h src/test-resources/c64_unpack_stream.h; then
    pass
else
    fail "src/test-resources/c64_unpack_stream.h is not what pack45 makes now: run src/test/gen_c64_unpack_stream.sh ./bin/pack45 src/test-resources/c64_unpack_stream.h $(cat $T/cu.err)"
fi

echo "Target tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
