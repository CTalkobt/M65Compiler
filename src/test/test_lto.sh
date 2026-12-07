#!/usr/bin/env bash
# test_lto.sh — link-time code generation (#1051, #1052): cc45 writes the
# module's IR in the object (OPT_IR, on from -O1); ln45 generates its code
# again from it with the base-page blocks chosen for the program linked.
# That choice is --zp-plan-out's greedy pass, so a program built with LTO is
# byte for byte the two-pass plan build (-fno-lto, ln45 --zp-plan-out, then
# cc45 -fzp-plan): the check that the IR record holds everything (a field the
# serializer misses makes some program differ) and that the choice is the plan's.
#   - the xemu test programs, both conventions, built both ways (a fixed third
#     of them; --all: every one)
#   - a mixed link: an LTO object, a -fno-lto one, an LTO library member; -O0
#   - ln45 --no-lto; a record of another toolchain build (a warning, the
#     machine code linked); a damaged record (an error); nm45 on an LTO object
cd "$(dirname "$0")/../.." || exit 1
BIN=./bin
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
passed=0
failed=0
ok() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }

# --- the test programs both ways ------------------------------------------
all=0
[ "$1" = "--all" ] && all=1
export BIN TMP
one() {   # source, convention: SAME / DIFF / NOPLAN (the plan build's first link fails) / (both fail: nothing)
    local src=$1 conv=$2 fl=""
    local b; b=$(basename "$src" .c)_$conv
    [ "$conv" = stack ] && fl="-fno-zpcall"
    $BIN/cc45 -O2 $fl "$src" -o "$TMP/$b.l.prg" >/dev/null 2>&1; local rl=$?
    $BIN/cc45 -O2 -fno-lto $fl "$src" -o "$TMP/$b.0.prg" "-Wl,--zp-plan-out=$TMP/$b.plan" >/dev/null 2>&1
    $BIN/cc45 -O2 -fno-lto $fl "-fzp-plan=$TMP/$b.plan" "$src" -o "$TMP/$b.p.prg" >/dev/null 2>&1; local rp=$?
    if [ $rl -ne 0 ] && [ $rp -ne 0 ]; then return 0; fi
    if [ ! -s "$TMP/$b.plan" ]; then echo "NOPLAN $b"
    elif [ $rl -ne $rp ]; then echo "EXIT $b (LTO $rl, plan $rp)"
    elif cmp -s "$TMP/$b.l.prg" "$TMP/$b.p.prg"; then echo "SAME $b"
    else echo "DIFF $b"; fi
    rm -f "$TMP/$b.l.prg" "$TMP/$b.0.prg" "$TMP/$b.p.prg" "$TMP/$b.plan"
}
export -f one
ls src/test-resources/*_xemu.c | awk -v all=$all 'all || NR % 3 == 0' |
    while read -r f; do echo "$f zp"; echo "$f stack"; done |
    xargs -P "${TEST_JOBS:-$(nproc)}" -L1 bash -c 'one "$0" "$1"' > "$TMP/progs.txt"
same=$(grep -c '^SAME' "$TMP/progs.txt")
if [ "$same" -gt 100 ] && ! grep -qv '^SAME\|^NOPLAN' "$TMP/progs.txt"; then
    ok "LTO: $same test programs byte-identical to the two-pass base-page plan build"
else
    bad "LTO: programs that differ from the plan build ($same identical): $(grep -v '^SAME\|^NOPLAN' "$TMP/progs.txt" | head -5 | tr '\n' ' ')"
fi

# --- a mixed link ------------------------------------------------------------
# (zp_plan_warn's two files: many functions with base-page blocks)
D=src/test-resources/zp_plan_warn
$BIN/cc45 -O2 -fno-lto -c $D/p1.c -o "$TMP/p1.o45" 2>/dev/null &&
$BIN/cc45 -O2 -fno-lto -c $D/shared.c -o "$TMP/sh.o45" 2>/dev/null &&
$BIN/cc45 -O2 -c $D/p1.c -o "$TMP/p1l.o45" 2>/dev/null &&
$BIN/cc45 -O2 -c $D/shared.c -o "$TMP/shl.o45" 2>/dev/null &&
$BIN/cc45 -O0 -c $D/shared.c -o "$TMP/sh0.o45" 2>/dev/null &&
$BIN/ar45 c "$TMP/shl.lib" "$TMP/shl.o45" >/dev/null &&
$BIN/ln45 -basic -o "$TMP/m_n.prg" "$TMP/p1.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>&1 &&
$BIN/ln45 -v -basic -o "$TMP/m_a.prg" "$TMP/p1l.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_a.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_b.prg" "$TMP/p1.o45" "$TMP/shl.lib" lib/build/c45.lib >/dev/null 2>"$TMP/m_b.log" &&
$BIN/ln45 -v --no-lto -basic -o "$TMP/m_c.prg" "$TMP/p1l.o45" "$TMP/shl.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_c.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_d.prg" "$TMP/p1l.o45" "$TMP/sh0.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_d.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_e.prg" "$TMP/p1l.o45" "$TMP/shl.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_e.log"
if [ $? -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/m_c.prg" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_a.log" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_b.log" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_d.log" &&
   grep -q "link-time code generation: 2 object" "$TMP/m_e.log" &&
   ! grep -q "link-time code generation" "$TMP/m_c.log" &&
   ! grep -q "OPT_IR\|IR45" "$TMP/sh0.o45" && grep -q "IR45" "$TMP/shl.o45" &&
   [ "$(stat -c %s "$TMP/m_e.prg")" -lt "$(stat -c %s "$TMP/m_n.prg")" ]; then
    ok "ln45: LTO objects, -fno-lto and -O0 ones and an LTO library member link together; --no-lto links the machine code; the program is smaller"
else
    bad "ln45: mixed link: $(cat "$TMP"/m_*.log | grep -i 'lto\|error' | head -3)"
fi
if $BIN/cc45 -O0 -flto -c $D/shared.c -o "$TMP/w.o45" 2>&1 | grep -q "warning: -flto has no effect at -O0" &&
   $BIN/cc45 -O2 -fzp-locals-max=8 -c $D/shared.c -o "$TMP/w.o45" 2>&1 |
       grep -q "warning: -fzp-locals-max has no effect with LTO" &&
   [ -z "$($BIN/cc45 -O2 -fno-lto -fzp-locals-max=8 -c $D/shared.c -o "$TMP/w.o45" 2>&1)" ]; then
    ok "cc45: -flto at -O0 and -fzp-locals-max with LTO warn"
else
    bad "cc45: the LTO option warnings"
fi

# --- a record of another build, a damaged one --------------------------------
# (the IR stream starts "IR45", a format byte, the string count, then the first
# string: the build id; one of its digits changed / the magic changed)
patch() {   # in, out, what
    python3 - "$1" "$2" "$3" <<'PYEOF'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
i = d.find(b'IR45')
if sys.argv[3] == 'magic':
    d[i + 3] = ord('6')
else:
    j = i + 4 + 1          # after the magic and the format (one byte)
    while d[j] & 0x80: j += 1
    j += 1                 # after the string count
    while d[j] & 0x80: j += 1
    j += 1                 # after the build id's length: its first character
    d[j] = ord('1') if d[j] != ord('1') else ord('2')
open(sys.argv[2], 'wb').write(d)
PYEOF
}
patch "$TMP/p1l.o45" "$TMP/p1o.o45" id
patch "$TMP/p1l.o45" "$TMP/p1d.o45" magic
$BIN/ln45 -basic -o "$TMP/o.prg" "$TMP/p1o.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/o.log"
ro=$?
$BIN/ln45 -basic -o "$TMP/d.prg" "$TMP/p1d.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/d.log"
rd=$?
if [ $ro -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/o.prg" &&   # (its machine code: the -fno-lto build's)
   grep -q "1 object (.*p1o.o45) carries IR from another build of the toolchain" "$TMP/o.log" &&
   [ $rd -ne 0 ] && grep -q "p1d.o45: the IR record cannot be read: not an IR record" "$TMP/d.log"; then
    ok "ln45: a record of another toolchain build links the machine code (a warning); a damaged one is an error"
else
    bad "ln45: other build ($ro) / damaged record ($rd): $(cat "$TMP/o.log" "$TMP/d.log" | head -3)"
fi

# --- the object is still an object -----------------------------------------
if $BIN/nm45 "$TMP/p1l.o45" > "$TMP/nm_l.txt" 2>&1 && $BIN/nm45 "$TMP/p1.o45" > "$TMP/nm_n.txt" 2>&1 &&
   diff -q "$TMP/nm_n.txt" "$TMP/nm_l.txt" >/dev/null; then
    ok "nm45: an -flto object's symbols as the normal object's"
else
    bad "nm45 on an -flto object: $(diff "$TMP/nm_n.txt" "$TMP/nm_l.txt" | head -3)"
fi

echo "LTO tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
