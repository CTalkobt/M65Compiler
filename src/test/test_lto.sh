#!/usr/bin/env bash
# test_lto.sh — link-time code generation (#1051): cc45 -flto writes the
# module's IR in the object (OPT_IR); ln45 generates its code again from it.
# With no whole-program decisions yet the program must be byte-identical to
# the normal build: that is the check that the IR record holds everything
# (a field the serializer misses makes some program differ).
#   - the xemu test programs, both conventions, built both ways (a fixed third
#     of them; --all: every one)
#   - a mixed link: an -flto object, a normal one, an -flto library member
#   - ln45 --no-lto; a record of another toolchain build (a warning, the
#     machine code linked); a damaged record (an error); nm45 on an -flto object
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
one() {   # source, convention: SAME / DIFF / (both fail: nothing)
    local src=$1 conv=$2 fl=""
    local b; b=$(basename "$src" .c)_$conv
    [ "$conv" = stack ] && fl="-fno-zpcall"
    $BIN/cc45 -O2 $fl "$src" -o "$TMP/$b.n.prg" >/dev/null 2>&1; local rn=$?
    $BIN/cc45 -O2 -flto $fl "$src" -o "$TMP/$b.l.prg" >/dev/null 2>&1; local rl=$?
    if [ $rn -ne 0 ] && [ $rl -ne 0 ]; then return 0; fi
    if [ $rn -ne $rl ]; then echo "EXIT $b ($rn, -flto $rl)"
    elif cmp -s "$TMP/$b.n.prg" "$TMP/$b.l.prg"; then echo "SAME $b"
    else echo "DIFF $b"; fi
    rm -f "$TMP/$b.n.prg" "$TMP/$b.l.prg"
}
export -f one
ls src/test-resources/*_xemu.c | awk -v all=$all 'all || NR % 3 == 0' |
    while read -r f; do echo "$f zp"; echo "$f stack"; done |
    xargs -P "${TEST_JOBS:-$(nproc)}" -L1 bash -c 'one "$0" "$1"' > "$TMP/progs.txt"
same=$(grep -c '^SAME' "$TMP/progs.txt")
if [ "$same" -gt 100 ] && ! grep -qv '^SAME' "$TMP/progs.txt"; then
    ok "cc45 -flto + ln45: $same test programs byte-identical to the normal build"
else
    bad "cc45 -flto: programs that differ ($same identical): $(grep -v '^SAME' "$TMP/progs.txt" | head -5 | tr '\n' ' ')"
fi

# --- a mixed link ------------------------------------------------------------
D=src/test-resources/zp_plan_warn
$BIN/cc45 -O2 -c $D/p1.c -o "$TMP/p1.o45" 2>/dev/null &&
$BIN/cc45 -O2 -c $D/shared.c -o "$TMP/sh.o45" 2>/dev/null &&
$BIN/cc45 -O2 -flto -c $D/p1.c -o "$TMP/p1l.o45" 2>/dev/null &&
$BIN/cc45 -O2 -flto -c $D/shared.c -o "$TMP/shl.o45" 2>/dev/null &&
$BIN/ar45 c "$TMP/shl.lib" "$TMP/shl.o45" >/dev/null &&
$BIN/ln45 -basic -o "$TMP/m_n.prg" "$TMP/p1.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>&1 &&
$BIN/ln45 -v -basic -o "$TMP/m_a.prg" "$TMP/p1l.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_a.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_b.prg" "$TMP/p1.o45" "$TMP/shl.lib" lib/build/c45.lib >/dev/null 2>"$TMP/m_b.log" &&
$BIN/ln45 -v --no-lto -basic -o "$TMP/m_c.prg" "$TMP/p1l.o45" "$TMP/shl.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_c.log"
if [ $? -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/m_a.prg" && cmp -s "$TMP/m_n.prg" "$TMP/m_b.prg" &&
   cmp -s "$TMP/m_n.prg" "$TMP/m_c.prg" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_a.log" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_b.log" &&
   ! grep -q "link-time code generation" "$TMP/m_c.log"; then
    ok "ln45: an -flto object, a normal one and an -flto library member link as the normal build; --no-lto links the machine code"
else
    bad "ln45: mixed link: $(cat "$TMP"/m_*.log | grep -i 'lto\|error' | head -3)"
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
if [ $ro -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/o.prg" &&
   grep -q "1 object (.*p1o.o45) carries IR from another build of the toolchain" "$TMP/o.log" &&
   [ $rd -ne 0 ] && grep -q "p1d.o45: the IR record (cc45 -flto) cannot be read: not an IR record" "$TMP/d.log"; then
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
