#!/bin/bash
# ln45 -g's call graph (#1235): each routine's calls and its worst-case stack
# and base-page use in the debug file ("callgraph") and the map ("Stack and
# Base Page"), measured as __budget's stack = n is, leniently: a call outside
# the program or through a pointer, a recursive call, a stack switch counted
# as far as can be (the value "at least", the shortcut in "partial").

CC="./bin/cc45 -O2 -fno-lto"
LD=./bin/ln45
LIB=lib/build
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: ln45 -g call graph, stack and base page ---"

# stack use counted by hand: _sb 2 (pha php), _sa 2 + 2 (jsr) + 2 = 6,
# _sptr 1 (and a jump through a pointer), _srec 1 + 2 (one level), _main 2 + 6
cat > $T/s.s45 <<'END'
.global _sa, _sb, _srom, _sptr, _srec
.segment "code"
proc _sa
    pha
    pha
    jsr _sb
    pla
    pla
    rts
endproc
proc _sb
    pha
    php
    plp
    pla
    rts
endproc
proc _srom
    lda #65
    jsr $ffd2
    rts
endproc
proc _sptr
    pha
    jmp ($0300)
endproc
proc _srec
    pha
    jsr _srec
    pla
    rts
endproc
END
cat > $T/m.c <<'END'
void sa(void); void srom(void); void sptr(void); void srec(void);
int main(void) { sa(); srom(); sptr(); srec(); return 0; }
END
./bin/ca45 -c $T/s.s45 -o $T/s.o45 > /dev/null && $CC -c $T/m.c -o $T/m.o45 &&
    $LD -basic -g -M $T/m.map -o $T/m.prg $LIB/crt0_zp.o45 $T/m.o45 $T/s.o45 -l $LIB/c45.lib > $T/m.log 2>&1 ||
    { fail "the link: $(tail -2 $T/m.log)"; }

check() { # description python-expression-over-r (the routine) name
    local got
    got=$(python3 - "$T/m.dbg" "$3" "$2" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
r = next((x for x in d.get("callgraph", []) if x["name"] == sys.argv[2]), None)
print("yes" if r is not None and eval(sys.argv[3], {"r": r}) else "no: %s" % r)
PY
)
    [ "$got" = yes ] && pass "$1" || fail "$1: $got"
}
check "_sb: 2 bytes (two pushes)" 'r["stack"] == 2 and "partial" not in r' _sb
check "_sa: its pushes, the call's return address and _sb's: 6" 'r["stack"] == 6 and r["calls"] == ["_sb"]' _sa
check "_sptr: 1, a jump through a pointer not followed" 'r["stack"] == 1 and r["partial"] == ["a call or jump through a pointer"]' _sptr
check "_srec: one level of its recursion counted (3)" 'r["stack"] == 3 and r["calls"] == ["_srec"] and "a recursive call (one level counted)" in r["partial"]' _srec
check "_srom: the ROM's call noted" 'any("outside the program ($FFD2)" in p for p in r["partial"])' _srom
check "_main: 2 + _sa's 6, the shortcuts of its callees" 'r["stack"] == 8 and len(r["partial"]) == 3 and r["calls"] == ["_sa", "_sptr", "_srec", "_srom"]' _main
grep -q "^Stack and Base Page" $T/m.map && grep -Eq "^  _sa +stack 6  zp 0$" $T/m.map && grep -Eq "^  _main +stack 8\+  zp 0" $T/m.map &&
    pass "the map's Stack and Base Page section (+: at least)" || fail "the map: $(grep -A3 'Stack and Base' $T/m.map)"

# C: a call through a pointer, a tail call, a function whose address is taken, base-page bytes
cat > $T/c.c <<'END'
int twice(int x) { return x * 2; }
int __attribute__((noinline)) apply(int (*f)(int), int v) { return f(v) + 1; }
int last(int v) { return v - 1; }
int main(void) { return last(apply(twice, 3)); }
END
$CC -fno-inline-small-functions -c $T/c.c -o $T/c.o45 2> /dev/null &&
    $LD -basic -g -o $T/m.prg $LIB/crt0_zp.o45 $T/c.o45 -l $LIB/c45.lib > $T/c.log 2>&1 || fail "the C link: $(tail -2 $T/c.log)"
check "C: twice's address taken" 'r.get("address_taken") is True' _twice
check "C: apply calls through a pointer of its signature" 'len(r.get("calls_pointers", [])) == 1 and r["zp"] > 0' _apply
check "C: main's tail call of last" '"_last" in r["tail_calls"] + r["calls"] and r["stack"] is not None' _main

# without -g: no debug file; the map still has the section
$LD -basic -M $T/n.map -o $T/n.prg $LIB/crt0_zp.o45 $T/c.o45 -l $LIB/c45.lib > /dev/null 2>&1
grep -q "^Stack and Base Page" $T/n.map && pass "the map without -g" || fail "the map without -g has no Stack and Base Page"

echo "ln45 call graph tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
