#!/bin/bash
# crt0's start-up code, checked in the built objects (lib/build/crt0*.o45; a
# directory as $1 checks that one's instead):
#  1. the knock that enables the MEGA65's I/O ($47 then $53 to $D02F) runs with
#     interrupts masked -- php, sei, the two writes, plp. An IRQ between the
#     writes found $D611 reading $FF and the KERNAL's keyboard scan turned its
#     Ctrl-S pause ($1119) on: the next PRINT waited for ever (#667). The
#     window is two instructions, too narrow for a runtime test to hit.
#  2. a program that uses none of crt0's optional parts links without them
#     (#1264: .linkif pieces, defaults in sections of their own): int
#     main(void) { return 0; } is at most 213 bytes, in both conventions; one
#     that calls atexit and abort keeps their pieces

DIR=${1:-lib/build}
OBJDUMP=./bin/objdump45

passed=0
failed=0
pass() { echo "PASS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }

n=0
for o in "$DIR"/crt0*.o45; do
    [ -f "$o" ] || continue
    name=$(basename "$o")
    # the instructions as "mnemonic operand", one a line (a register objdump45
    # names, "sta VIC4_KEY ; $d02f", by its address)
    ops=$($OBJDUMP -d "$o" 2>/dev/null | awk -F'\t' '/^ *[0-9a-f]+:\t/ {
            op = $4; if ($5 ~ /^; \$[0-9a-fA-F]+$/) op = substr($5, 3)
            gsub(/[ \t]+$/, "", op); s = $3; if (op != "") s = s " " op; print tolower(s) }')
    # files without the knock (crt0_mega65*: crt0 did it) have nothing to check
    grep -q '^sta \$d02f' <<< "$ops" || continue
    n=$((n + 1))
    seq=$(grep -B3 -A1 -m2 '^sta \$d02f' <<< "$ops" | grep -v '^--' | tr '\n' ';')
    if [ "$seq" = 'php;sei;lda #$47;sta $d02f;lda #$53;sta $d02f;plp;' ]; then
        pass "$name: the \$D02F knock with interrupts masked"
    else
        fail "$name: the \$D02F knock is not php; sei; lda #\$47; sta \$d02f; lda #\$53; sta \$d02f; plp (got: $seq)"
    fi
done
[ $n -ge 2 ] || fail "no crt0 object with the \$D02F knock in $DIR (crt0.o45 and crt0_zp.o45 have it)"

if [ -z "$1" ] && [ -x ./bin/cc45 ]; then
    T=$(mktemp -d)
    printf 'int main(void) { return 0; }\n' > $T/min.c
    printf '#include <stdlib.h>\nstatic void bye(void) { }\nint main(void) { atexit(bye); if (!bye) abort(); return 0; }\n' > $T/use.c
    for conv in "" "-fno-zpcall"; do
        if ./bin/cc45 $conv $T/min.c -o $T/min.prg -Wl,-M,$T/min.map >/dev/null 2>&1; then
            sz=$(stat -c %s $T/min.prg)
            if [ "$sz" -le 213 ]; then pass "int main(void) { return 0; } ${conv:-zp}: $sz bytes (at most 213)"
            else fail "int main(void) { return 0; } ${conv:-zp}: $sz bytes, more than 213"; fi
            grep -q "linkif.___atexit_run" $T/min.map && pass "${conv:-zp}: crt0's atexit call dropped (none registered)" ||
                fail "${conv:-zp}: no dropped crt0 piece in the map"
        else
            fail "int main(void) { return 0; } ${conv:-zp}: does not link"
        fi
        if ./bin/cc45 $conv $T/use.c -o $T/use.prg -Wl,-M,$T/use.map >/dev/null 2>&1; then
            ! grep -q "linkif.___atexit_run" $T/use.map && grep -qE '^ *\$[0-9A-Fa-f]{4} +__abort ' $T/use.map &&
                pass "${conv:-zp}: atexit's call and __abort kept when the program uses them" ||
                fail "${conv:-zp}: atexit's call or __abort missing ($(grep -E 'linkif|__abort' $T/use.map | head -3 | tr '\n' ' '))"
        else
            fail "atexit/abort program ${conv:-zp}: does not link"
        fi
    done
    rm -rf $T
fi

echo "crt0 tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
