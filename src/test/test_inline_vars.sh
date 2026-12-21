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

# step 2: a byte a loop only reads, in the immediates of its reads (ca45,
# where cc45 marks the loop: .loop_vars N, inline), stored there where the
# loop is entered
cat > $T/i.c <<'EOF'
void addk(unsigned char *d, unsigned char n, unsigned char k) { unsigned char i; for (i = 0; i < n; i++) d[i] = d[i] + k; }
unsigned int tri(unsigned char n) { unsigned char r, k; unsigned int t = 0; for (r = 0; r < n; r++) for (k = 0; k < r; k++) t++; return t; }
void masks(unsigned char *d, unsigned char n, unsigned char a, unsigned char o, unsigned char x) { unsigned char i; for (i = 0; i < n; i++) d[i] = ((d[i] & a) | o) ^ x; }
EOF
# the reads ca45 put in immediates (its report)
imms() { $CC $2 -S $T/i.c -o $T/i.s45 2> /dev/null && ./bin/ca45 -Roptimizer $T/i.s45 -o $T/i.o45 2>&1 | grep "#776" | grep -c "i.c:$1:"; }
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
at=$(grep -E "\scmp\s#" <<< "$d" | head -1 | awk '{print $1}' | tr -d ':')
to=$(grep -E '\ssta\s[$]' <<< "$d" | awk '{print $NF}' | tr -d '$' | tr 'a-f' 'A-F' | sort -u)
want=$(printf "%04X" $((16#$at + 1)))
grep -qx "$want" <<< "$to" && pass "the entry stores n into the cmp's immediate (\$$want)" || fail "the entry stores: $(tr '\n' ' ' <<< "$to"), the cmp at $at"

# step 3: __inline_var asks for it where -finline-vars does not (-Os,
# -fno-inline-vars), and warns, naming why, where it cannot be done
cat > $T/k.c <<'EOF'
void cpy(const unsigned char *__inline_var s, unsigned char *d, unsigned char n) { unsigned char i; for (i = 0; i < n; i++) d[i] = s[i]; }
void addk(unsigned char *d, unsigned char n, unsigned char __inline_var k) { unsigned char i; for (i = 0; i < n; i++) d[i] = d[i] + k; }
void front(__inline_var unsigned char *d, unsigned char m __inline_var) { unsigned char i; for (i = 0; i < m; i++) d[i] = 0; }
EOF
for opt in "-Os" "-O2 -fno-inline-vars"; do
    $CC $opt -S $T/k.c -o $T/k.s45 2> $T/k.log
    ok=1
    [ "$(sites cpy $T/k.s45)" = 1 ] || ok=0                # (s asked, d not)
    [ "$(sites front $T/k.s45)" = 1 ] || ok=0
    ./bin/ca45 -c -Roptimizer $T/k.s45 -o $T/k.o45 2> $T/k.rep
    [ "$(grep '#776' $T/k.rep | grep -c 'k.c:2:')" = 1 ] || ok=0   # (adc #k, not cmp #n)
    [ "$(grep '#776' $T/k.rep | grep -c 'k.c:3:')" = 1 ] || ok=0   # (cmp #m)
    [ -s $T/k.log ] && ok=0
    [ $ok = 1 ] && pass "__inline_var with $opt: those variables only, no warning" ||
        fail "__inline_var with $opt: cpy $(sites cpy $T/k.s45), front $(sites front $T/k.s45); $(grep -c '#776' $T/k.rep) immediates; $(head -1 $T/k.log)"
done
# the warnings, each naming why (once, and not again at the link)
cat > $T/w.c <<'EOF'
unsigned char __inline_var g;
void notloop(unsigned char __inline_var n, unsigned char *d) { d[0] = n; }
void wordv(unsigned int __inline_var w, unsigned int *d) { d[0] = w; }
void lptr(unsigned char *s) { unsigned char *__inline_var q = s + 1; unsigned char i; for (i = 0; i < 4; i++) q[i] = 0; }
unsigned char rec(unsigned char __inline_var n) { return n ? rec(n - 1) : 0; }
extern void f(void);
void calls(unsigned char *d, unsigned char __inline_var n) { unsigned char i; for (i = 0; i < n; i++) { d[i] = 0; f(); } }
void main(void) { }
EOF
$CC -O2 -c $T/w.c -o $T/w.o45 2> $T/w.log
for want in "w.c:1:.*'g'.*static or global" "w.c:2:.*'n'.*not read in a loop" "w.c:3:.*'w'.*only a pointer or a byte" \
            "w.c:4:.*'q'.*a local pointer" "w.c:5:.*'n'.*recursive" "w.c:7:.*'n'.*calls a function"; do
    [ "$(grep -c "$want" $T/w.log)" = 1 ] && pass "warning: $want" || fail "warning $want: $(grep -c "$want" $T/w.log) times; $(grep inline_var $T/w.log | head -3)"
done
$CC -O0 -S $T/k.c -o /dev/null 2> $T/w0.log
[ "$(grep -c "\-O0 does not optimize" $T/w0.log)" = 4 ] && pass "warning: -O0 (each variable)" || fail "-O0: $(cat $T/w0.log | head -2)"
printf 'void f(void) { }\n' > $T/m.c
$CC -O2 -c $T/m.c -o $T/m.o45 2> /dev/null
if ./bin/ln45 -basic -o $T/w.prg lib/build/crt0.o45 $T/w.o45 $T/m.o45 lib/build/c45.lib 2> $T/wl.log; then
    grep -q "'__inline_var'" $T/wl.log && fail "the link warns again: $(grep "'__inline_var'" $T/wl.log | head -1)" || pass "no warning again at the link (LTO)"
else fail "the link: $(head -1 $T/wl.log)"; fi

echo ""
echo "inline-vars tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
