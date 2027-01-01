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

# not under a size budget (the stores on entry): the function's bytes, or a
# block's; a cycles budget, the function's or a block's, keeps it (it counts
# the patched instructions' own cycles, #776 step 3)
cat > $T/b.c <<'EOF'
void blk(unsigned char *d) { unsigned char i; __budget(cycles = 2000) { for (i = 0; i < 9; i++) d[i] = 0; } }
__budget(bytes = 200) void sized(unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }
__budget(cycles = 2000) void timed(unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }
void sblk(unsigned char *d) { unsigned char i; __budget(cycles = 2000, bytes = 100) { for (i = 0; i < 9; i++) d[i] = 0; } }
EOF
$CC -O2 -S $T/b.c -o $T/b.s45 2> $T/b.log || fail "the budgets: do not compile: $(head -1 $T/b.log)"
if [ "$(sites blk $T/b.s45)" = 1 ] && [ "$(sites sized $T/b.s45)" = 0 ] && [ "$(sites timed $T/b.s45)" = 1 ] &&
   [ "$(sites sblk $T/b.s45)" = 0 ]; then
    pass "not under a size budget (bytes = n: the function's, a block's); with cycles = n (a block's too)"
else fail "the budgets: blk $(sites blk $T/b.s45), sized $(sites sized $T/b.s45), timed $(sites timed $T/b.s45), sblk $(sites sblk $T/b.s45)"; fi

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

# step 2: a byte a loop only reads, in the immediates of its reads (ca45,
# where cc45 marks the loop: .loop_vars N, inline), stored there where the
# loop is entered
cat > $T/i.c <<'EOF'
void addk(unsigned char *d, unsigned char n, unsigned char k) { unsigned char i; for (i = 0; i < n; i++) d[i] = d[i] + k; }
unsigned int tri(unsigned char n) { unsigned char r, k; unsigned int t = 0; for (r = 0; r < n; r++) for (k = 0; k < r; k++) t++; return t; }
void masks(unsigned char *d, unsigned char n, unsigned char a, unsigned char o, unsigned char x) { unsigned char i; for (i = 0; i < n; i++) d[i] = ((d[i] & a) | o) ^ x; }
EOF
# the reads ca45 put in immediates (its report)
imms() { $CC $2 -S $T/i.c -o $T/i.s45 2> /dev/null && ./bin/ca45 -Roptimizer $T/i.s45 -o $T/i.o45 2>&1 | grep "where the loop is entered, #776" | grep -c "i.c:$1:"; }
grep -q "loop_vars 1, inline" <(./bin/cc45 -O2 -S $T/i.c -o - 2> /dev/null) && pass "cc45 marks a patchable loop (.loop_vars N, inline)" || fail "no .loop_vars N, inline"
[ "$(imms 1 -O2)" = 2 ] && pass "addk: n and k in immediates (cmp #, adc #)" || fail "addk: $(imms 1 -O2) reads"
[ "$(imms 2 -O2)" = 1 ] && pass "tri: the inner bound (the outer counter) in an immediate" || fail "tri: $(imms 2 -O2) reads"
[ "$(imms 3 -O2)" = 4 ] && pass "masks: and #, ora #, eor #, cmp # (more candidates than registers)" || fail "masks: $(imms 3 -O2) reads"
for opt in "-Os" "-O2 -fno-inline-vars" "-O0"; do
    [ "$(imms 1 "$opt")" = 0 ] && pass "no immediates with $opt" || fail "immediates with $opt: $(imms 1 "$opt")"
done
# the store where the loop is entered: into the immediate's byte (the
# instruction's address + 1)
./bin/cc45 -O2 -fno-lto -c $T/i.c -o $T/i.o45 2> /dev/null
d=$(./bin/objdump45 -d $T/i.o45 | awk '/<_addk>:/{on=1} /<_tri>:/{on=0} on' | sed 's/\t;.*//')
at=$(grep -E "\s(cmp|cp[xyz])\s#" <<< "$d" | head -1 | awk '{print $1}' | tr -d ':')
to=$(grep -E '\ssta\s[$]' <<< "$d" | awk '{print $NF}' | tr -d '$' | tr 'a-f' 'A-F' | sort -u)
want=$(printf "%04X" $((16#$at + 1)))
grep -qx "$want" <<< "$to" && pass "the entry stores n into the cmp's immediate (\$$want)" || fail "the entry stores: $(tr '\n' ' ' <<< "$to"), the cmp at $at"

# --- step 3: __inline_var ---
# a variable the source asks to be kept in instruction operands: honoured
# where the optimizer does not choose it (-Os), only the variables so
# marked; a warning naming why where it cannot be
cat > $T/v.c <<'EOF'
void addk(unsigned char *d, unsigned char n, __inline_var unsigned char k) { unsigned char i; for (i = 0; i < n; i++) d[i] = d[i] + k; }
void copy(const unsigned char *s, __inline_var unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = s[i]; }
EOF
# the reads ca45 put in immediates, their mnemonics (its report)
# (ca45 run as cc45 runs it: -Os's code size first, ca45 -Os)
vimms() {
    local os=; [[ "$1" == *-Os* ]] && os=-Os
    $CC $1 -S $T/v.c -o $T/v.s45 2> /dev/null &&
        ./bin/ca45 $os -Roptimizer $T/v.s45 -o $T/v.o45 2>&1 | grep "where the loop is entered, #776" | awk '{print $4}' | sort | tr '\n' ' '
}
[ "$(vimms -Os)" = "adc " ] && pass "-Os: the __inline_var byte k in its immediate (adc #), not the bound n" || fail "-Os: immediates: $(vimms -Os)"
[ "$(vimms "-Os -fno-zpcall")" = "adc " ] && pass "-Os -fno-zpcall: k (in the static block) in its immediate" || fail "-Os -fno-zpcall: immediates: $(vimms "-Os -fno-zpcall")"
[ "$(vimms -O2)" = "adc cmp cmp " ] && pass "-O2: k and the bounds (the optimizer's choice too)" || fail "-O2: immediates: $(vimms -O2)"
$CC -Os -S $T/v.c -o $T/vs.s45 2> /dev/null
[ "$(sites copy $T/vs.s45)" = 1 ] && [ "$(setup copy $T/vs.s45)" = 2 ] && pass "-Os: the __inline_var pointer d in its access's address, not s" ||
    fail "-Os: copy: $(sites copy $T/vs.s45) accesses, $(setup copy $T/vs.s45) stores"
# the attribute after the '*' (T *__inline_var p): the pointer's, as before it
cat > $T/v2.c <<'EOF'
void copy(const unsigned char *s, unsigned char *__inline_var d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = s[i]; }
void two(unsigned char n) { extern unsigned char *g; unsigned char *p = g, *__inline_var q = g; unsigned char i; for (i = 0; i < n; i++) { q[i] = 0; p[i] = 1; } }
EOF
$CC -Os -S $T/v2.c -o $T/v2.s45 2> $T/v2.log
if [ "$(sites copy $T/v2.s45)" = 1 ] && [ "$(setup copy $T/v2.s45)" = 2 ] &&
   grep -q "v2.c:2:[0-9]*: warning: __inline_var 'q' is not kept in instruction operands: a local pointer" $T/v2.log &&
   [ "$(grep -c "'p'" $T/v2.log)" = 0 ]; then
    pass "T *__inline_var d: d in its access's address; *__inline_var q in a second declarator: q's (warned), not p's"
else fail "T *__inline_var: copy $(sites copy $T/v2.s45) accesses, $(setup copy $T/v2.s45) stores; $(grep -E 'warning|error' $T/v2.log | head -2)"; fi
for opt in "-O0" "-O2 -fno-inline-vars" "-Os -fno-inline-vars" "-fno-inline-vars -Os"; do
    $CC $opt -S $T/v.c -o $T/vx.s45 2> $T/vx.log
    why=-fno-inline-vars; [ "$opt" = "-O0" ] && why=-O0
    if [ "$(sites copy $T/vx.s45)" = 0 ] && [ "$(vimms "$opt")" = "" ] &&
       [ "$(grep -c "is not kept in instruction operands: $why\$" $T/vx.log)" = 2 ]; then
        pass "$opt: neither, a warning naming $why for each"
    else fail "$opt: $(sites copy $T/vx.s45) accesses, immediates '$(vimms "$opt")'; $(grep warning $T/vx.log | head -2)"; fi
done
[ "$(vimms "-Os -finline-vars")" = "adc " ] && pass "-Os -finline-vars: k (-Os keeps code size first for the other bytes)" || fail "-Os -finline-vars: $(vimms "-Os -finline-vars")"

# the warnings, each with its reason, at the declaration
cat > $T/w.c <<'EOF'
__inline_var unsigned char g;
void wide(__inline_var unsigned int w, unsigned char *d) { unsigned char i; for (i = 0; i < 4; i++) d[i] = w; }
unsigned char deep(__inline_var unsigned char *d, unsigned char n) { unsigned char i; if (n == 0) return 0; for (i = 0; i < n; i++) d[i]++; return deep(d, n - 1); }
unsigned char noloop(__inline_var unsigned char k) { return k + 1; }
void loc(unsigned char *d, unsigned char n) { __inline_var unsigned char *p = d; unsigned char i; for (i = 0; i < n; i++) p[i] = 0; }
__interrupt void isr(void) { extern unsigned char *q; __inline_var unsigned char i; for (i = 0; i < 4; i++) q[i] = 0; }
__budget(bytes = 100) void sized(__inline_var unsigned char *d) { unsigned char i; for (i = 0; i < 9; i++) d[i] = 0; }
void addr(unsigned char *d, __inline_var unsigned char k) { unsigned char i, *pk = &k; for (i = 0; i < 4; i++) d[i] = *pk; }
void step(__inline_var unsigned char *d) { unsigned char i; for (i = 0; i < 4; i++) *d++ = 0; }
void vol(__inline_var volatile unsigned char k, unsigned char *d) { unsigned char i; for (i = 0; i < 4; i++) d[i] = k; }
unsigned char down(unsigned char *d, __inline_var unsigned char n) { unsigned char c = 0; while (n) { c += d[n]; d[n] = 0; n--; } return c; }
#pragma cc45 optimize(no-inline-vars)
void prag(unsigned char *d, __inline_var unsigned char k) { unsigned char i; for (i = 0; i < 9; i++) d[i] = k; }
#pragma cc45 optimize(off)
void off(unsigned char *d, __inline_var unsigned char k) { unsigned char i; for (i = 0; i < 9; i++) d[i] = k; }
EOF
$CC -O2 -fno-lto -c $T/w.c -o $T/w.o45 2> $T/w.log || fail "the warnings: does not compile: $(grep error $T/w.log | head -1)"
check_warn() {
    if grep -q "w.c:$1:[0-9]*: warning: __inline_var '$2' is not kept in instruction operands: $3" $T/w.log; then pass "warning: '$2': $3"
    else fail "no warning for '$2' (line $1): $3; $(grep "w.c:$1:[0-9]*: warning" $T/w.log | head -1)"; fi
}
check_warn 1 g "it applies to a local variable or a parameter"
check_warn 2 w "not a byte (a char) or a pointer"
check_warn 3 d "not a static-allocation function (recursive)"
check_warn 4 k "not read in a loop"
check_warn 5 p "a local pointer"
check_warn 6 i "an __interrupt handler"
check_warn 7 d "a size budget on the function"
check_warn 8 k "its address is taken"
check_warn 9 d "changed in the function"
check_warn 10 k "a volatile variable"
check_warn 11 n "the loop writes it"
check_warn 13 k "#pragma cc45 optimize(no-inline-vars)"
check_warn 15 k "#pragma cc45 optimize(off)"
n=$(grep -c "warning: __inline_var" $T/w.log)
[ "$n" = 13 ] && pass "a warning each, once" || fail "$n warnings: $(grep "warning: __inline_var" $T/w.log | sed 's/.*w.c://' | tr '\n' ';')"
# cl45 takes the keyword
if ./bin/cl45 -O2 $T/v.c > $T/cl.log 2>&1 && ! grep -q "inline_var\|error" $T/cl.log; then pass "cl45 takes __inline_var"
else fail "cl45: $(head -3 $T/cl.log)"; fi
# on a function: a warning, ignored
echo '__inline_var void f(void) {}' > $T/f.c
$CC -O2 -S $T/f.c -o $T/f.s45 2> $T/f.log && grep -q "applies to a local variable or a parameter, not to the function 'f'" $T/f.log &&
    pass "on a function: a warning" || fail "on a function: $(head -1 $T/f.log)"

# link-time code generation: the same patched code from the IR as cc45 makes,
# the same program (-Os too: ca45 -Os in the IR record's options, #1206)
count() { ./bin/objdump45 -d $1 2> /dev/null | grep -c -E "$2"; }
for opt in "-O2" "-O2 -fno-zpcall" "-Os" "-Os -fno-zpcall"; do
    lib=lib/build/c45.lib; [[ "$opt" == *fno-zpcall* ]] && lib=lib/build/c45_stack.lib
    $CC $opt -c src/test-resources/test_inline_var_xemu.c -o $T/lto.o45 2> /dev/null &&
        ./bin/ln45 -basic -o $T/lto.prg $T/lto.o45 $lib > $T/ln.log 2>&1
    $CC $opt -fno-lto -c src/test-resources/test_inline_var_xemu.c -o $T/nolto.o45 2> /dev/null &&
        ./bin/ln45 -basic -o $T/nolto.prg $T/nolto.o45 $lib > /dev/null 2>&1
    ./bin/nm45 --ir $T/lto.o45 > /dev/null 2>&1 || fail "$opt: no IR record in the object"
    pa=$(count $T/lto.prg '\$0000,[xy]'); pb=$(count $T/nolto.prg '\$0000,[xy]')
    ia=$(count $T/lto.prg '(adc|cmp)\s+#\$00'); ib=$(count $T/nolto.prg '(adc|cmp)\s+#\$00')
    if [ "$pa" = "$pb" ] && [ "$ia" = "$ib" ] && [ "$pa" -ge 2 ] && [ "$ia" -ge 3 ]; then
        pass "$opt: link-time code generation patches the same ($pa addresses, $ia immediates)"
    else fail "$opt: LTO $pa addresses / $ia immediates, without $pb / $ib"; fi
    cmp -s $T/lto.prg $T/nolto.prg && pass "$opt: the same program with and without" || fail "$opt: the programs differ"
    ! grep -q "__inline_var" $T/ln.log && pass "$opt: ln45 does not repeat cc45's warnings" || fail "$opt: ln45: $(grep __inline_var $T/ln.log | head -1)"
done

# __budget(cycles = n) counts a patched instruction's own cycles, the
# address's (lda abs,x 5, lda abs,y 5, sta abs,x 4) and the immediate's (adc #
# 2), a page crossing costing nothing more at 40 MHz: xl's loop of 10 passes
# takes 249 cycles (26 on entry, 22 a pass, the last one's bcc not taken 2
# less, the rts; rotated, its first test known to pass, #1272; its test cpx
# #10, not txa / cmp #10), 265 with the pointer in the base page (lda (p),y,
# Y = i; the table read with X, tax / lda tab,x, Y kept, #1345)
cat > $T/c.c <<'EOF'
unsigned char tab[256];
__budget(cycles = 2000) void xl(unsigned char *d) { unsigned char i; for (i = 0; i < 10; i++) d[i] = tab[d[i]]; }
__budget(cycles = 2000) void ak(unsigned char *d, __inline_var unsigned char k) { unsigned char i; for (i = 0; i < 10; i++) d[i] = d[i] + k; }
void blk(unsigned char *d, unsigned char k) { unsigned char i; __budget(cycles = 200, exact) { for (i = 0; i < 9; i++) d[i] = k; } }
EOF
cyc() { $CC $2 -fno-lto -Rbudget -c $T/c.c -o $T/c.o45 2>&1 | grep "c.c:$1:[0-9]*: note" | sed 's/.*takes \([0-9]*\) cycles.*/\1/'; }
[ "$(cyc 2 -O2)" = 249 ] && [ "$(cyc 2 "-O2 -fno-inline-vars")" = 265 ] && pass "a cycles budget: 249 cycles patched, 265 not" ||
    fail "the cycles budget: $(cyc 2 -O2) patched, $(cyc 2 "-O2 -fno-inline-vars") not"
a=$(cyc 3 -Os); b=$(cyc 3 "-Os -fno-inline-vars")
[ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ] && pass "-Os: the __inline_var's immediate counted ($a cycles, $b without)" || fail "-Os: $a with __inline_var, $b without"
[ "$(cyc 4 -O2)" = 200 ] && [ "$($CC -O2 -S $T/c.c -o - 2> /dev/null | awk '/proc _blk/,/endproc/' | grep -c 'abs \$0000,x')" = 1 ] &&
    pass "a block's cycles budget, exact: patched, every path 200 cycles" || fail "the exact block: $(cyc 4 -O2) cycles"

# txa / cmp #n -> cpx #n where A is not read after it (a void function's
# loop test), and not where it is (the counter returned, or used in the body)
cat > $T/f.c <<'EOF'
void fill(unsigned char *d, unsigned char n, unsigned char v) { unsigned char i; for (i = 0; i < n; i++) d[i] = v; }
void last(unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = i; }
EOF
$CC -O2 -S $T/f.c -o $T/f.s45 && ./bin/ca45 -c -Roptimizer $T/f.s45 -o $T/f.o45 2> $T/f.rep
fo=$(grep -c "TXA / CMP .* -> CPX" $T/f.rep)
[ "$fo" = 1 ] && grep "CPX" $T/f.rep | grep -q "f.c:1:" && pass "txa / cmp #n -> cpx #n (fill), not where A is read (last)" ||
    fail "cpx fold: $fo folds; $(grep CPX $T/f.rep | head -2)"

echo ""
echo "inline-vars tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
