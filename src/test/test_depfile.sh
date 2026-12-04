#!/bin/bash
# -MD (make dependency files) of cc45, cp45 and ca45: the target, the source,
# every file read (#include, #embed, .include, .incbin), an empty rule for each
# (as GCC's -MP); -MF names the file; no file when the compile fails

DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
ROOT=$PWD

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); [ -n "$2" ] && echo "$2" | head -12; }

echo "--- Test: -MD dependency files (cc45, cp45, ca45) ---"

cd "$DIR" || exit 1
printf '#define X 1\n' > loc.h
printf 'AB' > blob.bin
printf '#include <string.h>\n#include "loc.h"\nstatic const unsigned char b[] = {\n#embed "blob.bin"\n};\nint f(void) { return X + b[0] + (int)strlen("a"); }\n' > a.c

# cc45 -c: a.d beside a.o45
"$ROOT/bin/cc45" -O2 -c -MD a.c -o a.o45 > /dev/null 2>&1
if [ -f a.d ] && head -1 a.d | grep -q '^a.o45: \\$' && grep -q '^  a.c \\$' a.d && grep -q 'lib/include/string.h \\$' a.d &&
   grep -q '^  loc.h' a.d && grep -q '^  blob.bin' a.d && grep -q '^loc.h:$' a.d && grep -q '^blob.bin:$' a.d &&
   ! grep -q '^a.c:$' a.d; then
    pass "cc45 -c -MD: the object, the source, the headers, #embed's file, empty rules"
else
    fail "cc45 -c -MD" "$(cat a.d 2>&1)"
fi

# -MF: another name
"$ROOT/bin/cc45" -O2 -c -MD -MF deps.mk a.c -o a2.o45 > /dev/null 2>&1
if [ -f deps.mk ] && head -1 deps.mk | grep -q '^a2.o45: \\$'; then pass "cc45 -MF"; else fail "cc45 -MF" "$(cat deps.mk 2>&1)"; fi

# cp45 to standard output: the target is the source's name with .i
rm -f a.d
"$ROOT/bin/cp45" -MD a.c > /dev/null 2>&1
if [ -f a.d ] && head -1 a.d | grep -q '^a.i: \\$' && grep -q '^  loc.h' a.d; then
    pass "cp45 -MD (standard output: a.i)"
else
    fail "cp45 -MD" "$(cat a.d 2>&1)"
fi

# a failing compile writes none
printf '#include "loc.h"\nint g(void) { return nope; }\n' > bad.c
"$ROOT/bin/cc45" -O2 -c -MD bad.c -o bad.o45 > /dev/null 2>&1
if [ ! -f bad.d ]; then pass "no dependency file for a failed compile"; else fail "a failed compile wrote bad.d"; fi

# ca45: #include, .include and .incbin
printf 'V = 3\n' > defs.inc
printf 'W = 4\n' > more.inc
printf '#include "defs.inc"\n.include "more.inc"\n    lda #V+W\n    .incbin "blob.bin"\n' > b.s45
"$ROOT/bin/ca45" -c -MD b.s45 -o b.o45 > /dev/null 2>&1
if [ -f b.d ] && head -1 b.d | grep -q '^b.o45: \\$' && grep -q '^  b.s45 \\$' b.d && grep -q '^  defs.inc' b.d &&
   grep -q '^  more.inc' b.d && grep -q '^  blob.bin' b.d && grep -q '^blob.bin:$' b.d; then
    pass "ca45 -c -MD: #include, .include, .incbin"
else
    fail "ca45 -c -MD" "$(cat b.d 2>&1)"
fi

# make reads them: touching the header rebuilds the object, nothing else does
printf 'a.o45: a.c\n\t%s/bin/cc45 -O2 -c -MD a.c -o a.o45\n-include a.d\n' "$ROOT" > Makefile
rm -f a.o45 a.d
make -s a.o45 > /dev/null 2>&1
sleep 1
make -q a.o45; q1=$?                    # (-q: 0 up to date, 1 out of date)
touch loc.h
make -q a.o45; q2=$?
if [ -f a.d ] && [ $q1 = 0 ] && [ $q2 = 1 ]; then pass "make: the object rebuilt for its header only"; else fail "make with a.d" "q $q1 $q2"; fi

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
