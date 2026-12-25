#!/bin/bash
# test_lint_fixes.sh — the linters' fixes (#1218; doc/architecture/lint.md
# "Fixes"): each fix of the rules that remove code, applied alone, takes its
# finding away and leaves a file that assembles; the layout rules' fixes are
# af45's text and the same bytes; the C casts compile to the same code and
# 'signed' takes the warning away; SARIF's fixes are the JSON's; a rule with
# no safe fix gives none
cd "$(dirname "$0")/../.."
AL=./bin/al45
CL=./bin/cl45
export PYTHONDONTWRITEBYTECODE=1
FX="python3 src/test/lint_fix.py"
D=build/test/lint_fixes
mkdir -p $D
# (a personal ~/.config/m65/cc45-lint.yml must not change the results)
export HOME=$PWD/$D/home
mkdir -p $HOME
passed=0; failed=0
pass() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }
count() { grep -c "\"rule\": \"$1\"" "$2"; }

# assembly: each fix alone
for n in redundant_load dead_reg_write dead_store unused_label; do
    f=src/test-resources/al45/$n.s45
    rule=mega65-${n//_/-}
    $AL --format=json $f > $D/$n.json 2>$D/$n.err
    fixes=0; bad=""
    while read -r i r; do
        [ "$r" = "$rule" ] || continue
        fixes=$((fixes + 1))
        out=$D/$n.$i.s45
        $FX apply $D/$n.json $f $out $i
        $AL --format=json $out > $D/$n.$i.json 2>&1
        if [ "$(count $rule $D/$n.$i.json)" -ge "$(count $rule $D/$n.json)" ]; then bad="$bad $i:still-reported"; fi
        ./bin/ca45 $out -o $D/$n.$i.bin > $D/$n.$i.log 2>&1 || bad="$bad $i:does-not-assemble"
    done < <($FX rules $D/$n.json)
    if [ $fixes -gt 0 ] && [ -z "$bad" ] && [ ! -s $D/$n.err ]; then
        pass "al45 $n: $fixes fixes, each alone takes its finding away and the file assembles"
    else
        fail "al45 $n: $fixes fixes,$bad $(head -2 $D/$n.err)"
    fi
done

# the layout rules: the fixes are af45's layout; the bytes do not change
L=src/test-resources/lint_fixes/layout.s45
$AL --format=json --checks='mega65-style-*' $L > $D/layout.json
$AL --format=sarif --checks='mega65-style-*' $L > $D/layout.sarif
$FX apply $D/layout.json $L $D/layout.fixed.s45 layout
./bin/af45 $L > $D/layout.af45.s45
./bin/ca45 $L -o $D/layout.bin > /dev/null 2>&1
./bin/ca45 $D/layout.fixed.s45 -o $D/layout.fixed.bin > /dev/null 2>&1
$AL --checks='mega65-style-*' $D/layout.fixed.s45 > $D/layout.after.txt 2>&1
if [ "$($FX count $D/layout.json)" -ge 8 ] && cmp -s $D/layout.fixed.s45 $D/layout.af45.s45 &&
   [ -s $D/layout.bin ] && cmp -s $D/layout.bin $D/layout.fixed.bin && ! grep -q "mega65-style-" $D/layout.after.txt; then
    pass "al45 style: the layout fixes give af45's text, the same bytes, and nothing left to report"
else
    fail "al45 style: $($FX count $D/layout.json) fixes; $(diff $D/layout.fixed.s45 $D/layout.af45.s45 | head -4) $(head -2 $D/layout.after.txt)"
fi

# SARIF's fixes are the JSON's; a rule with no safe fix (no-bp-mode) has none
$AL --format=sarif src/test-resources/al45/redundant_load.s45 > $D/rl.sarif
$AL --format=json src/test-resources/al45/no_bp_mode.s45 > $D/nobp.json
if $FX sarif $D/layout.json $D/layout.sarif && $FX sarif $D/redundant_load.json $D/rl.sarif &&
   [ "$(count mega65-no-bp-mode $D/nobp.json)" -gt 0 ] && [ "$($FX count $D/nobp.json)" = 0 ]; then
    pass "al45: SARIF's fixes (artifactChanges / replacements) are the JSON's; no-bp-mode carries none"
else
    fail "al45: SARIF and JSON fixes differ, or no-bp-mode has a fix"
fi

# C: the casts change nothing compiled; each fix alone takes its finding away
N=src/test-resources/cl45/narrowing.c
$CL -O2 --format=json $N > $D/narrowing.json 2>/dev/null
$CL -O2 --format=sarif $N > $D/narrowing.sarif 2>/dev/null
cp $N $D/narrowing.all.c
bad=""; fixes=0
while read -r i r; do
    fixes=$((fixes + 1))
    $FX apply $D/narrowing.json $N $D/narrowing.$i.c $i
    $CL -O2 --format=json $D/narrowing.$i.c > $D/narrowing.$i.json 2>/dev/null
    [ "$(count $r $D/narrowing.$i.json)" -lt "$(count $r $D/narrowing.json)" ] || bad="$bad $i:still-reported"
done < <($FX rules $D/narrowing.json)
# (all at once: one line each, applied from the last; the code without line information)
python3 - "$D/narrowing.json" "$N" "$D/narrowing.all.c" <<'PY'
import json, sys
sys.path.insert(0, "src/test")
from lint_fix import apply
fs = json.load(open(sys.argv[1]))
open(sys.argv[3], "w").write(apply(open(sys.argv[2]).read(), [e for f in fs if "fix" in f for e in f["fix"]["edits"]]))
PY
code() { ./bin/cc45 -O2 -S "$1" -o "$2" 2>/dev/null && grep -vE '^\s*(\.loc|;)|^\s*$' "$2" > "$2.code"; }
code $N $D/n0.s45
code $D/narrowing.all.c $D/n1.s45
$CL -O2 $D/narrowing.all.c > $D/narrowing.after.txt 2>/dev/null
if [ $fixes -ge 8 ] && [ -z "$bad" ] && [ -s $D/n0.s45.code ] && cmp -s $D/n0.s45.code $D/n1.s45.code &&
   ! grep -q mega65-implicit-narrowing $D/narrowing.after.txt && $FX sarif $D/narrowing.json $D/narrowing.sarif; then
    pass "cl45 narrowing: $fixes casts, each alone takes its finding away; all together the same code, nothing reported"
else
    fail "cl45 narrowing: $fixes fixes,$bad; $(diff $D/n0.s45.code $D/n1.s45.code | head -4) $(head -2 $D/narrowing.after.txt)"
fi

S=src/test-resources/cl45/signedness.c
$CL -O2 --format=json $S > $D/signedness.json 2>/dev/null
bad=""; fixes=0
while read -r i r; do
    fixes=$((fixes + 1))
    $FX apply $D/signedness.json $S $D/signedness.$i.c $i
    $CL -O2 --format=json $D/signedness.$i.c > $D/signedness.$i.json 2>/dev/null
    [ "$(count $r $D/signedness.$i.json)" -lt "$(count $r $D/signedness.json)" ] || bad="$bad $i:still-reported"
    ./bin/cc45 -O2 -c $D/signedness.$i.c -o $D/signedness.$i.o45 > /dev/null 2>&1 || bad="$bad $i:does-not-compile"
done < <($FX rules $D/signedness.json)
if [ $fixes -ge 5 ] && [ -z "$bad" ]; then
    pass "cl45 signedness: $fixes fixes ('signed' in the declaration), each alone takes findings away and compiles"
else
    fail "cl45 signedness: $fixes fixes,$bad"
fi

echo ""
echo "lint fix tests: $passed passed, $failed failed"
[ $failed = 0 ]
