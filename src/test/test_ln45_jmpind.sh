#!/bin/bash
# A 6502's JMP ($xxFF) takes the vector's high byte from $xx00, not the next
# page: ln45 makes it a link error for a 6502 target (the C64), and the
# library's vectors are at even addresses (.align 2), so a program's layout
# can't land one there (test_c64_tgi_stack once failed by 4 bytes of code)

LD=./bin/ln45
AS=./bin/ca45
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: ln45 and a 6502's jmp (\$xxFF) ---"

obj() { # pad: a vector after pad bytes of data, jumped through
    printf '.global vec\n.segment "code"\nproc _main\n    jmp (vec)\nendproc\n.segment "data"\npad: .res %s\nvec: .word _main\n' "$1" > $T/j.s45
    $AS --cpu 6502 -c $T/j.s45 -o $T/j.o45 > /dev/null 2>&1
}
obj 1
$LD --target=c64 -m -o $T/j.prg $T/j.o45 > $T/a.log 2>&1
v=$(awk '$2 == "vec" { print $1 }' $T/a.log)
[ -n "$v" ] || { fail "no address for vec in the map"; echo "ln45 jmp (\$xxFF) tests: $passed passed, $failed failed"; exit 1; }
obj $(( 1 + (0xFF - (16#$v & 0xFF)) ))   # the vector moved to $xxFF
if $LD --target=c64 -m -o $T/j.prg $T/j.o45 > $T/b.log 2>&1; then
    fail "a 6502 link with jmp (\$xxFF) succeeded"
else
    grep -q 'jmp (\$..FF) in .*a 6502 takes the vector.s high byte from' $T/b.log &&
        pass "jmp (\$xxFF) a link error for the C64" || fail "the link failed, but not for jmp (\$xxFF): $(head -1 $T/b.log)"
fi
# a $6C byte in data before a .word of an $xxFF address: data, not a jmp
printf '.global vec, d\n.segment "code"\nproc _main\n    rts\nendproc\n.segment "data"\npad: .res %s\nvec: .byte 0\nd: .byte $6C\n    .word vec\n' 1 > $T/d.s45
$AS --cpu 6502 -c $T/d.s45 -o $T/d.o45 > /dev/null 2>&1
$LD --target=c64 -m -o $T/d.prg $T/d.o45 > $T/d.log 2>&1
dv=$(awk '$2 == "vec" { print $1 }' $T/d.log)
sed -i "s/^pad: .res 1$/pad: .res $(( 1 + (0xFF - (16#$dv & 0xFF)) ))/" $T/d.s45
$AS --cpu 6502 -c $T/d.s45 -o $T/d.o45 > /dev/null 2>&1
$LD --target=c64 -m -o $T/d.prg $T/d.o45 > $T/d.log 2>&1 &&
    [ "$(awk '$2 == "vec" { print $1 }' $T/d.log | cut -c7-8)" = ff ] &&
    pass "data's \$6C, .word \$xxFF: linked (only code is checked)" || fail "data's \$6C, .word \$xxFF: $(head -1 $T/d.log)"
$LD -m -o $T/m.prg $T/j.o45 > $T/c.log 2>&1 && pass "the 45GS02 (MEGA65) has no such bug: linked" ||
    fail "the MEGA65 link failed: $(head -1 $T/c.log)"

# every jmp (vector) of the library's in data or BSS is at an even address
bad=0
for f in $(grep -rlE '^\s*jmp\s*\(' lib --include=*.s45); do
    for v in $(grep -E '^\s*jmp\s*\([A-Za-z_][A-Za-z0-9_]*\)' $f | sed -E 's/.*jmp\s*\(([A-Za-z0-9_]+)\).*/\1/' | sort -u); do
        line=$(grep -nE "^$v:" $f | head -1 | cut -d: -f1)
        [ -n "$line" ] || continue          # an equate, or defined elsewhere
        seg=$(head -n $line $f | grep -oE '^\.segment "[a-z]+"' | tail -1)
        case "$seg" in '.segment "data"'|'.segment "bss"') ;; *) continue ;; esac
        # .align 2 before it, or a word-sized entry of a run starting at one
        prev=$(head -n $((line - 1)) $f | grep -vE '^\s*(;|$|#)' | tail -1)
        k=$line
        while ! echo "$prev" | grep -qE '^\s*\.align 2'; do
            echo "$prev" | grep -qE '^[A-Za-z_][A-Za-z0-9_]*:\s*(\.word\b|\.res 2\b)' || { echo "    $f: $v not at an even address"; bad=1; break; }
            k=$((k - 1)); prev=$(head -n $((k - 1)) $f | grep -vE '^\s*(;|$|#)' | tail -1)
        done
    done
done
[ $bad = 0 ] && pass "the library's jmp (vector)s: each vector even (.align 2)" || fail "a library vector without .align 2"

echo "ln45 jmp (\$xxFF) tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
