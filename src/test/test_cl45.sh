#!/bin/bash
# test_cl45.sh — cl45, the C linter (#199; doc/architecture/lint.md): each
# fixture of src/test-resources/cl45 reports exactly the rules its
# "// EXPECT <rule>" comments name, on their lines; the library's C lints
# clean; suppression, the configuration file, the command line, the output
# formats, exit codes; cc45 compiles the fixtures as before
cd "$(dirname "$0")/../.."
CL=./bin/cl45
F=src/test-resources/cl45
D=build/test/cl45
mkdir -p $D
# (a personal ~/.config/m65/cc45-lint.yml or cc45.conf must not change the results)
export HOME=$PWD/$D/home
mkdir -p $HOME
passed=0; failed=0
pass() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }

for f in $F/*.c; do
    n=$(basename $f .c)
    opts=""
    case $n in io_personality|io_knock) opts="--profile=standalone" ;; c64_*) opts="--target=c64" ;; esac
    # (a line can expect several findings)
    want=$(grep -n "EXPECT mega65-" $f | awk -F: '{ l = $1; s = $0
        while (match(s, /EXPECT mega65-[a-z0-9-]+/)) { print l, substr(s, RSTART + 7, RLENGTH - 7); s = substr(s, RSTART + RLENGTH) } }' | sort)
    got=$($CL -O2 $opts $f 2>$D/$n.err | sed -nE 's/^[^:]+:([0-9]+):[0-9]+: [a-z]+: .* \[(mega65-[a-z0-9-]+)\]$/\1 \2/p' | sort)
    if [ "$want" = "$got" ]; then
        pass "cl45 $n ($(echo "$want" | grep -c mega65) findings)"
    else
        fail "cl45 $n: want [$(echo $want)] got [$(echo $got)] $(head -3 $D/$n.err)"
    fi
done

# the library's C, with the options lib/Makefile compiles it with, lints clean
# (make lint-lib: the same, and its assembly with al45)
if make -s lint-lib > $D/lib.txt 2>&1 && [ ! -s $D/lib.txt ]; then
    pass "cl45: the library lints clean (make lint-lib)"
else
    fail "cl45 library: $(head -5 $D/lib.txt)"
fi

# a finding in a header of the project is reported, one in a system header not
C=$D/hdr
mkdir -p $C
printf 'static void poke_border(unsigned char v) { *(char *)0xD020 = v; }\n' > $C/mine.h
printf '#include "mine.h"\n#include <mega65.h>\nvoid f(void) { poke_border(1); vic4->border = 2; }\n' > $C/a.c
$CL -O2 $C/a.c > $D/hdr.txt 2>&1
if [ "$(grep -c mega65- $D/hdr.txt)" = 1 ] && grep -q "mine.h:1:[0-9]*: warning: .*\[mega65-io-not-volatile\]" $D/hdr.txt; then
    pass "cl45: a project header's finding is reported at its line; system headers are not"
else
    fail "cl45 headers: $(head -3 $D/hdr.txt)"
fi

# the same with the project's header in a -I directory (the last include
# path is not the system headers')
rm -rf $C/inc
mkdir -p $C/inc
cp $C/mine.h $C/inc/theirs.h
printf '#include <theirs.h>\n#include <mega65.h>\nvoid f(void) { poke_border(1); vic4->border = 2; }\n' > $C/c.c
$CL -O2 -I$C/inc $C/c.c > $D/hdr3.txt 2>&1
if [ "$(grep -c mega65- $D/hdr3.txt)" = 1 ] && grep -q "inc/theirs.h:1:[0-9]*: warning: .*\[mega65-io-not-volatile\]" $D/hdr3.txt; then
    pass "cl45: a project header in a -I directory is reported; system headers are not"
else
    fail "cl45 -I headers: $(head -3 $D/hdr3.txt)"
fi

# ... nor one in a copy of the system headers that CC45_INCLUDE names (the
# Docker image's /usr/local/include/cc45, #630); another CC45_INCLUDE
# directory is the project's
rm -rf $C/sys
cp -r lib/include $C/sys
cp $C/mine.h $C/inc/theirs.h
printf '#include <theirs.h>\n#include <mega65.h>\nvoid f(void) { poke_border(1); vic4->border = 2; }\n' > $C/b.c
CC45_INCLUDE=$C/sys:$C/inc $CL -O2 $C/b.c > $D/hdr2.txt 2>&1
if [ "$(grep -c mega65- $D/hdr2.txt)" = 1 ] && grep -q "inc/theirs.h:1:[0-9]*: warning: .*\[mega65-io-not-volatile\]" $D/hdr2.txt; then
    pass "cl45: CC45_INCLUDE: a copy of the system headers is not reported, another directory is"
else
    fail "cl45 CC45_INCLUDE headers: $(head -3 $D/hdr2.txt)"
fi

# configuration: a project .cc45-lint.yml (found from the source's directory):
# c_checks.enabled, a rule's option, a severity; then the command line
C=$D/cfg
mkdir -p $C/sub
cp $F/frames.c $C/sub/a.c
printf 'c_checks:\n  enabled: "-mega65-recursion-frame"\n  options:\n    mega65-stack-frame-limit: 32\noverrides:\n  mega65-stack-frame-limit: error\n' > $C/.cc45-lint.yml
$CL -O2 $C/sub/a.c > $D/cfg1.txt 2>&1; rc1=$?
$CL -O2 --disable=mega65-stack-frame-limit $C/sub/a.c > $D/cfg2.txt 2>&1; rc2=$?
$CL -O2 --config=/dev/null --checks='-*,mega65-recursion-frame' --severity=mega65-recursion-frame=error $C/sub/a.c > $D/cfg3.txt 2>&1; rc3=$?
rm -f $C/.cc45-lint.yml
if [ $rc1 = 1 ] && [ "$(grep -c ": error: .*\[mega65-stack-frame-limit\]" $D/cfg1.txt)" = 2 ] &&
   ! grep -q recursion-frame $D/cfg1.txt && [ $rc2 = 0 ] && [ ! -s $D/cfg2.txt ] &&
   [ $rc3 = 1 ] && [ "$(grep -c ": error: .*\[mega65-recursion-frame\]" $D/cfg3.txt)" = 3 ] &&
   ! grep -q stack-frame-limit $D/cfg3.txt; then
    pass "cl45: .cc45-lint.yml (enabled, an option, a severity), --disable, --checks, --severity; an error fails the run"
else
    fail "cl45 configuration: rc $rc1 $rc2 $rc3: $(cat $D/cfg1.txt $D/cfg2.txt $D/cfg3.txt | head -5)"
fi

# #640: the three options: maps (top level, c_checks, an asm_rules entry) set a
# rule's option; an unknown key is an error naming it
C=$D/opts
mkdir -p $C
cp $F/frames.c $C/a.c
o640=1
for y in 'options:\n  mega65-stack-frame-limit: 1000\n' \
         'asm_rules:\n  - id: mega65-dead-store\n    options:\n      mega65-stack-frame-limit: 1000\n'; do
    printf "$y" > $C/.cc45-lint.yml
    $CL -O2 $C/a.c > $D/opt.txt 2>&1
    grep -q stack-frame-limit $D/opt.txt && o640=0
done
printf 'colour: red\n' > $C/.cc45-lint.yml
$CL -O2 $C/a.c > $D/opt.txt 2>&1 && o640=0
grep -q "unknown key 'colour'" $D/opt.txt || o640=0
printf 'c_checks:\n  colour: red\n' > $C/.cc45-lint.yml
$CL -O2 $C/a.c > $D/opt.txt 2>&1 && o640=0
grep -q "unknown key 'c_checks.colour'" $D/opt.txt || o640=0
rm -f $C/.cc45-lint.yml
if [ $o640 = 1 ]; then
    pass "cl45: options: at the top and in an asm_rules entry set a rule's option; an unknown key is an error"
else
    fail "cl45 options: maps / unknown keys: $(head -3 $D/opt.txt)"
fi

# #640: mega65-narrow-param names a static function by its C name;
# #639: mega65-stack-frame-limit gives the frame's size (one 600-byte array
# in a recursive function inlined into itself: two copies, not three)
$CL -O2 $F/narrow_param.c > $D/np.txt 2>&1
printf 'unsigned char sink(char *p);\n#pragma cc45 recurse\nunsigned char big(unsigned char n) {\n    char b[600];\n    b[0] = n;\n    return sink(b) + (n ? big(n - 1) : 0);\n}\n' > $C/f.c
$CL -O2 $C/f.c > $D/fr.txt 2>&1
$CL -O1 $C/f.c > $D/fr1.txt 2>&1
fr=$(sed -n "s/.*stack frame of \([0-9]*\) bytes.*/\1/p" $D/fr.txt)
fr1=$(sed -n "s/.*stack frame of \([0-9]*\) bytes.*/\1/p" $D/fr1.txt)
if grep -q "of 'fill' could be" $D/np.txt && ! grep -q "fill__" $D/np.txt &&
   [ -n "$fr" ] && [ -n "$fr1" ] && [ "$fr" -lt 1250 ] && [ "$fr1" -lt 650 ]; then
    pass "cl45: narrow-param names fill, not its symbol; stack-frame-limit: $fr bytes (-O2), $fr1 (-O1)"
else
    fail "cl45 narrow-param name / frame size: $(head -2 $D/np.txt) frames [$fr] [$fr1]"
fi

# output formats; --list-rules, --explain; the -v level does not change the output
$CL -O2 --format=json $F/dma_order.c > $D/j.json 2>&1
$CL -O2 --format=sarif $F/dma_order.c > $D/s.json 2>&1
$CL -O2 -vv $F/dma_order.c > $D/v.txt 2>/dev/null
$CL -O2 $F/dma_order.c > $D/t.txt 2>/dev/null
if python3 -c "
import json,sys
j=json.load(open('$D/j.json')); s=json.load(open('$D/s.json'))
assert j[0]['rule']=='mega65-dma-trigger-order' and j[0]['line']==18 and len(j)==3
r=s['runs'][0]
assert s['version']=='2.1.0' and r['results'][0]['ruleId']=='mega65-dma-trigger-order'
assert r['tool']['driver']['name']=='cl45'
assert any(x['id']=='mega65-signedness' for x in r['tool']['driver']['rules'])
" 2>/dev/null && cmp -s $D/v.txt $D/t.txt && $CL --list-rules | grep -q "^mega65-signedness " &&
   $CL --explain=mega65-sac-interrupt | grep -q "ln45" && ! $CL --explain=mega65-nope >/dev/null 2>&1 &&
   $CL --help | grep -q -- "--checks"; then
    pass "cl45: JSON and SARIF output, --list-rules, --explain, --help, -v leaves the output alone"
else
    fail "cl45 output formats"
fi

# the level of optimization is the file's as compiled: at -O0 nothing is
# inlined, so a small static function an interrupt handler calls is reached
printf 'volatile unsigned char t;\nstatic unsigned char two(unsigned char v) { return v + v; }\n__interrupt void h(void) { t = two(t); }\n' > $D/inl.c
$CL -O0 $D/inl.c > $D/inl0.txt 2>&1
$CL -O2 $D/inl.c > $D/inl2.txt 2>&1
if grep -q "inl.c:2:.*\[mega65-sac-interrupt\]" $D/inl0.txt && [ ! -s $D/inl2.txt ]; then
    pass "cl45: lints the file as its -O level compiles it (an inlined function is not called)"
else
    fail "cl45 -O: $(head -2 $D/inl0.txt) / $(head -2 $D/inl2.txt)"
fi

# cc45 takes no notice of #pragma cc45 lint and NOLINT, and keeps its own
# warnings (the ones a rule covers: on stderr, as before)
./bin/cc45 -O2 -c $F/suppress.c -o $D/suppress.o45 > $D/cc1.txt 2>&1; rc1=$?
./bin/cc45 -O2 -c $F/signedness.c -o $D/signedness.o45 > $D/cc2.txt 2>&1; rc2=$?
if [ $rc1 = 0 ] && [ ! -s $D/cc1.txt ] && [ $rc2 = 0 ] && grep -q "signedness.c:10:.*warning: 'x' is unsigned" $D/cc2.txt &&
   ! grep -q "\[mega65-" $D/cc2.txt && [ ! -e src/test-resources/cl45/suppress.o45 ]; then
    pass "cc45 compiles the fixtures as before (its own warnings, no rule ids; cl45 writes no file)"
else
    fail "cc45 on the fixtures: rc $rc1 $rc2: $(head -3 $D/cc1.txt $D/cc2.txt)"
fi

# #708: what the configuration names that nothing reads is a warning naming the
# file and the key (the run goes on): an unknown option, an unknown rule id, a
# glob matching no rule, a stack frame limit that is not a number (256 used);
# al45's rule ids are known too (one file serves both linters)
C=$D/cfg708
mkdir -p $C
cp $F/frames.c $C/a.c
printf 'options:\n  mega65-stack-frame-limt: 1000\n  mega65-stack-frame-limit: 1000x\noverrides:\n  mega65-unused-label: off\n  mega65-recursion-fram: error\nc_checks:\n  enabled: "mega65-*,-mega65-nosuch-*"\n' > $C/.cc45-lint.yml
$CL -O2 $C/a.c > $D/w708.txt 2>&1; rc=$?
$CL -O2 --severity=mega65-nope=error --disable=mega65-zz-* $C/a.c > $D/w708b.txt 2>&1; rc2=$?
rm -f $C/.cc45-lint.yml
$CL -O2 --foo $C/a.c > $D/w708c.txt 2>&1; rc3=$?
if [ $rc = 0 ] && [ $rc2 = 0 ] && [ $rc3 = 0 ] &&
   grep -qF "cl45: warning: $C/.cc45-lint.yml:2: options: unknown option 'mega65-stack-frame-limt' ignored" $D/w708.txt &&
   grep -qF "cl45: warning: $C/.cc45-lint.yml:3: options: mega65-stack-frame-limit: '1000x' is not a number; 256 is used" $D/w708.txt &&
   grep -q "stack frame of 304 bytes (limit 256)" $D/w708.txt &&
   grep -qF "cl45: warning: $C/.cc45-lint.yml:6: overrides: unknown rule 'mega65-recursion-fram' ignored" $D/w708.txt &&
   ! grep -q "mega65-unused-label" $D/w708.txt &&
   grep -qF "cl45: warning: $C/.cc45-lint.yml:8: c_checks.enabled: 'mega65-nosuch-*' matches no rule" $D/w708.txt &&
   grep -qF "cl45: warning: --severity: unknown rule 'mega65-nope' ignored" $D/w708b.txt &&
   grep -qF "cl45: warning: --disable: 'mega65-zz-*' matches no rule" $D/w708b.txt &&
   grep -qF "cl45: warning: unknown option '--foo' ignored" $D/w708c.txt; then
    pass "cl45: unknown options, rule ids and globs, a frame limit not a number: warnings, the run goes on (#708)"
else
    fail "cl45 #708 warnings: rc $rc $rc2 $rc3: $(head -4 $D/w708.txt $D/w708b.txt $D/w708c.txt)"
fi

echo ""
echo "cl45 tests: $passed passed, $failed failed"
[ $failed = 0 ]
