#!/bin/bash
# Variables in instruction operands (#776): a pointer a loop indexes (p[i], p
# a parameter the function never changes) kept in the address of each access
# (lda $nnnn,x), stored there on entry. Where cc45 does it and where not, the
# switches that turn it off, and the code after ca45 (the index kept in X
# across the loop). The run time: test_xemu.sh, test_inline_vars_xemu.c.
cd "$(dirname "$0")/../.."
CC="./bin/cc45"
T=build/test/inline_vars
mkdir -p $T
passed=0
failed=0
pass() { echo "PASS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }

cat > $T/a.c <<'EOF'
unsigned char tab[256];
void copy(const unsigned char *s, unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = s[i]; }
void xlat(unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = tab[d[i]]; }
unsigned char once(const unsigned char *s) { return s[3]; }
unsigned char walk(const unsigned char *s, unsigned char n) { unsigned char t = 0; while (n--) t += *s++; return t; }
void words(unsigned int *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = 0; }
unsigned char deep(unsigned char *d, unsigned char n) { unsigned char i; if (n == 0) return 0; for (i = 0; i < n; i++) d[i]++; return deep(d, n - 1); }
__interrupt void isr(void) { extern unsigned char *q; unsigned char i; for (i = 0; i < 4; i++) q[i] = 0; }
EOF
# the patched accesses of a function in the assembly cc45 writes
sites() { awk -v p="proc _$1" '$0 ~ p"([ ,]|$)" {on=1} on && /(lda|sta)\.abs \$0000,x/ {n++} /endproc/ {on=0} END {print n+0}' $2; }
setup() { awk -v p="proc _$1" '$0 ~ p"([ ,]|$)" {on=1} on && /sta @__iv[0-9]+\+[12]/ {n++} /endproc/ {on=0} END {print n+0}' $2; }

$CC -O2 -S $T/a.c -o $T/o2.s45 2> $T/o2.log || fail "-O2: does not compile: $(head -1 $T/o2.log)"
if [ "$(sites copy $T/o2.s45)" = 2 ] && [ "$(setup copy $T/o2.s45)" = 4 ]; then pass "copy: both pointers in their accesses, stored on entry"
else fail "copy: $(sites copy $T/o2.s45) accesses, $(setup copy $T/o2.s45) stores"; fi
if [ "$(sites xlat $T/o2.s45)" = 2 ] && ! awk '/proc _xlat/,/endproc/' $T/o2.s45 | grep -q "),y"; then
    pass "xlat: d[i] read and written in place, no base-page pointer"
else fail "xlat: $(awk '/proc _xlat/,/endproc/' $T/o2.s45 | grep -v '^\s*[.;]' | tr -s ' \t' ' ' | tr '\n' ';')"; fi
[ "$(sites once $T/o2.s45)" = 0 ] && pass "not outside a loop" || fail "once: kept in an address"
[ "$(sites walk $T/o2.s45)" = 0 ] && pass "not a pointer the loop steps" || fail "walk: kept in an address"
[ "$(sites words $T/o2.s45)" = 0 ] && pass "not a word through it" || fail "words: kept in an address"
[ "$(sites deep $T/o2.s45)" = 0 ] && pass "not a recursive function (a stack frame)" || fail "deep: kept in an address"
[ "$(sites isr $T/o2.s45)" = 0 ] && pass "not an interrupt handler" || fail "isr: kept in an address"

for opt in "-O0" "-Os" "-O2 -fno-inline-vars" "-O2 -fno-staticalloc"; do
    $CC $opt -S $T/a.c -o $T/x.s45 2> /dev/null
    [ "$(sites copy $T/x.s45)" = 0 ] && pass "not with $opt" || fail "with $opt: $(sites copy $T/x.s45) accesses"
done
for opt in "-Os -finline-vars" "-finline-vars -Os" "-O3"; do
    $CC $opt -S $T/a.c -o $T/x.s45 2> /dev/null
    [ "$(sites copy $T/x.s45)" = 2 ] && pass "with $opt" || fail "with $opt: $(sites copy $T/x.s45) accesses"
done
# a function's own pragma
{ echo 'void other(unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }'
  echo '#pragma cc45 optimize(no-inline-vars)'
  echo 'void copy(const unsigned char *s, unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = s[i]; }'; } > $T/p.c
$CC -O2 -S $T/p.c -o $T/p.s45 2> $T/p.log
if [ "$(sites other $T/p.s45)" = 1 ] && [ "$(sites copy $T/p.s45)" = 0 ] && ! grep -q warning $T/p.log; then
    pass "#pragma cc45 optimize(no-inline-vars): that function only"
else fail "the pragma: other $(sites other $T/p.s45), copy $(sites copy $T/p.s45); $(head -1 $T/p.log)"; fi

# not under a size budget (the stores on entry): a budget block, or the
# function's bytes; a cycles budget on the function keeps it
cat > $T/b.c <<'EOF'
void blk(unsigned char *d) { unsigned char i; __budget(cycles = 2000) { for (i = 0; i < 9; i++) d[i] = 0; } }
__budget(bytes = 200) void sized(unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }
__budget(cycles = 2000) void timed(unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }
EOF
$CC -O2 -S $T/b.c -o $T/b.s45 2> $T/b.log || fail "the budgets: do not compile: $(head -1 $T/b.log)"
if [ "$(sites blk $T/b.s45)" = 0 ] && [ "$(sites sized $T/b.s45)" = 0 ] && [ "$(sites timed $T/b.s45)" = 1 ]; then
    pass "not under a size budget (a block, bytes = n); with cycles = n"
else fail "the budgets: blk $(sites blk $T/b.s45), sized $(sites sized $T/b.s45), timed $(sites timed $T/b.s45)"; fi

# after ca45: the index in X across the loop (the patched instructions do not
# keep the loop's register from it); xlat's loop: lda d,x / tay / lda tab,y /
# sta d,x / inx
$CC -O2 -fno-lto -c $T/a.c -o $T/a.o45 2> /dev/null
loop=$(./bin/objdump45 -d $T/a.o45 | awk '/<_xlat>:/{on=1} /<_once>:/{on=0} on' | sed 's/\t;.*//' |
       awk -F'\t' '/^ +[0-9a-f]+:/ {print $3 ($4 == "" ? "" : " " $4)}' | tr -s ' ' | tr '\n' ';')
if grep -q "lda \$0000,x;tay;lda \$[0-9a-f]*,y;sta \$0000,x;inx" <<< "$loop"; then pass "xlat after ca45: the index in X, the table through Y"
else fail "xlat after ca45: $loop"; fi
if ./bin/objdump45 -d $T/a.o45 | awk '/<_copy>:/{on=1} /<_xlat>:/{on=0} on' | grep -q "inx"; then pass "copy after ca45: the index in X"
else fail "copy after ca45: $(./bin/objdump45 -d $T/a.o45 | awk '/<_copy>:/{on=1} /<_xlat>:/{on=0} on' | tr '\n' ';')"; fi

echo ""
echo "inline-vars tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
