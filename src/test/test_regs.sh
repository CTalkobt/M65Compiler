#!/bin/bash
# __regs (#770): a function whose struct or union result (1, 2 or 4 bytes)
# comes back in A, X, Y, Z as an integer of its size does, not through a
# hidden __sret pointer. The declaration's errors, the code cc45 writes for
# the function and its callers, the object's ret_regs flag, and ln45's check
# that a call reads the result where the definition leaves it (the run time:
# test_xemu.sh, test_regs_xemu.c).
cd "$(dirname "$0")/../.."
CC="./bin/cc45 -O2"
T=build/test/regs
mkdir -p $T
passed=0
failed=0
pass() { echo "PASS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }
CRT0=lib/build/crt0.o45
LIB=lib/build/c45.lib

# $1 the description, $2 the message expected (a fixed string), $3 the code
err() {
    printf '%b\n' "$3" > $T/e.c
    if $CC -c $T/e.c -o $T/e.o45 > $T/e.log 2>&1; then fail "$1: compiles"; return; fi
    if grep -qF "$2" $T/e.log; then pass "$1"; else fail "$1: $(head -1 $T/e.log)"; fi
}
S='struct pt { unsigned char x, y; };\n'
err "an int function" "__regs needs a function returning a struct or union: 'f' returns int" \
    'int __regs f(void) { return 1; }'
err "a function returning a pointer" "__regs needs a function returning a struct or union: 'f' returns a pointer" \
    "$S"'__regs struct pt *f(void) { return 0; }'
err "a 3-byte struct" "__regs needs a result of 1, 2 or 4 bytes (A; A and X; A, X, Y and Z): 'f' returns struct t3, 3 bytes" \
    'struct t3 { unsigned char a, b, c; };\n__regs struct t3 f(void) { struct t3 t = {1, 2, 3}; return t; }'
err "an 8-byte struct" "returns struct t8, 8 bytes" \
    'struct t8 { unsigned long a, b; };\n__regs struct t8 f(void) { struct t8 t = {1, 2}; return t; }'
err "a pointer to a function" "__regs applies to a function returning a struct or union (not to a pointer to one, nor a variable)" \
    "$S"'__regs struct pt (*fp)(void);\nint g(void) { return 1; }'
err "a variable" "__regs applies to a function returning a struct or union, not to 'v'" \
    "$S"'__regs struct pt v;'
err "both __carry and __regs" "a function cannot be both __carry and __regs" \
    "$S"'__carry __regs struct pt f(void) { struct pt p = {1, 2}; return p; }'
err "main" "main cannot be __regs (crt0 reads its result from A and X)" \
    "$S"'__regs struct pt main(void) { struct pt p = {1, 2}; return p; }'
err "its address in an initializer" "the address of the __regs function 'f' cannot be taken (in the initializer of 'p'" \
    "$S"'__regs struct pt f(void) { struct pt q = {1, 2}; return q; }\nstruct pt (*p)(void) = f;'
err "its address in code" "the address of the __regs function 'f' cannot be taken (a call through a pointer passes __sret" \
    "$S"'__regs struct pt f(void) { struct pt q = {1, 2}; return q; }\nvoid *g(void) { return (void *)f; }'
err "a prototype without, a definition with" "'f' is declared __regs here but not before" \
    "$S"'struct pt f(void);\n__regs struct pt f(void) { struct pt q = {1, 2}; return q; }'
err "a prototype with, a definition without" "'f' is declared without __regs here but __regs before" \
    "$S"'__regs struct pt f(void);\nstruct pt f(void) { struct pt q = {1, 2}; return q; }'
printf "$S"'__regs struct pt f(void);\n__regs struct pt f(void) { struct pt q = {1, 2}; return q; }\n' > $T/ok.c
if $CC -c $T/ok.c -o $T/ok.o45 > $T/ok.log 2>&1 && ! grep -q "warning" $T/ok.log; then pass "a prototype and a definition, both __regs"
else fail "a prototype and a definition, both __regs: $(head -1 $T/ok.log)"; fi

# The code: each function's lines between proc and endproc, for both
# conventions and -O0 / -Os
cat > $T/c.c <<'EOF'
struct pt { unsigned char x, y; };
struct q4 { unsigned char a, b, c, d; };
struct pt g;
struct q4 g4;
unsigned char r;
__regs struct pt mk(unsigned char a, unsigned char b) { struct pt p; p.x = a; p.y = b; return p; }
__regs struct q4 mk4(unsigned char a) { struct q4 q = { a, a, a, a }; return q; }
struct pt old(unsigned char a) { struct pt p = { a, a }; return p; }
void use(void) { g = mk(1, 2); }
void use4(void) { g4 = mk4(3); }
void member(void) { r = mk(1, 2).y; }
void useOld(void) { g = old(1); }
EOF
fn() { awk -v p="proc _$1" '$0 ~ p"([ ,]|$)" {on=1} on && !/^[ \t]*[.;]/ && !/^[ \t]*$/ && !/:$/ {print $1" "$2} /endproc/ {on=0}' $T/c.s45; }
procline() { grep -E "^[ \t]*proc _$1([ ,]|$)" $T/c.s45; }
for opt in "" "-fno-zpcall" "-Os" "-O0"; do
    if ! $CC $opt -S $T/c.c -o $T/c.s45 > $T/c.log 2>&1; then fail "the code ($opt): does not compile"; continue; fi
    # no hidden __sret parameter: the two declared ones only (the old way
    # has it first)
    if [ "$(procline mk | grep -o '#' | wc -l)" = 2 ] && ! procline mk | grep -q "__sret" && procline old | grep -q "__sret"; then
        pass "no __sret parameter ($opt)"
    else fail "the parameters ($opt): $(procline mk) / $(procline old)"; fi
    # the result in A and X at the rts
    if fn mk | grep -B2 "^rts" | grep -q "^ldx"; then pass "its result in A and X ($opt)"
    else fail "its result ($opt): $(fn mk | tr '\n' ';')"; fi
    if fn mk4 | grep -B4 "^rts" | grep -q "^ldz\|^ldq"; then pass "a 4-byte result in A, X, Y, Z ($opt)"
    else fail "a 4-byte result ($opt): $(fn mk4 | tr '\n' ';')"; fi
    # the caller: stored from the registers, no buffer address passed
    if fn use | grep -A2 "jsr _mk" | tr '\n' ' ' | grep -q "sta _g stx _g+1" || { [ "$opt" = "-O0" ] && fn use | grep -A1 "jsr _mk" | grep -q "^st"; }; then
        pass "g = mk(): stored from A and X ($opt)"
    else fail "g = mk() ($opt): $(fn use | tr '\n' ';')"; fi
    if ! fn use | grep -q "#<\|#>"; then pass "g = mk(): no result buffer's address ($opt)"
    else fail "g = mk(): an address passed ($opt): $(fn use | tr '\n' ';')"; fi
    if fn use4 | grep -A6 "jsr _mk4" | grep -q "stq _g4\|stz"; then pass "g4 = mk4(): from A, X, Y, Z ($opt)"
    else fail "g4 = mk4() ($opt): $(fn use4 | tr '\n' ';')"; fi
done

# The object: ret_regs in the function's attributes; cc45.regscall.<callee>
# for a call that reads the registers
$CC -c $T/c.c -o $T/c.o45 > /dev/null 2>&1
if ./bin/nm45 -f $T/c.o45 | grep " _mk  " | grep -q "ret_regs" && ! ./bin/nm45 -f $T/c.o45 | grep " _old  " | grep -q "ret_regs"; then
    pass "nm45 -f: ret_regs on a __regs function only"
else fail "nm45 -f: $(./bin/nm45 -f $T/c.o45 | grep ' _mk  ')"; fi
if ./bin/nm45 $T/c.o45 | grep -q "cc45.regscall._mk" && ! ./bin/nm45 $T/c.o45 | grep -q "cc45.regscall._old"; then
    pass "cc45.regscall._mk marks its calls"
else fail "cc45.regscall markers: $(./bin/nm45 $T/c.o45 | grep regscall | tr '\n' ' ')"; fi

# ln45: the caller's declaration and the definition agree (each way), with
# link-time code generation and without (noinline: a callee inlined across
# files needs no convention)
cat > $T/main.c <<'EOF'
struct pt { unsigned char x, y; };
__regs struct pt ok(unsigned char a);
#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
void main() { RESULT(0) = ok(5).y == 6; RESULT(1) = 0xAA; }
EOF
D='struct pt { unsigned char x, y; };\n'
printf "$D"'__attribute__((noinline)) __regs struct pt ok(unsigned char a) { struct pt p = { a, a + 1 }; return p; }\n' > $T/def.c
printf "$D"'struct pt ok(unsigned char a);\nunsigned char use1(unsigned char a) { return ok(a).x; }\n' > $T/bad1.c
printf "$D"'__attribute__((noinline)) struct pt plain(unsigned char a) { struct pt p = { a, a }; return p; }\n' > $T/plain.c
printf "$D"'__regs struct pt plain(unsigned char a);\nunsigned char use2(unsigned char a) { return plain(a).x; }\n' > $T/bad2.c
for lto in "" "-fno-lto"; do
    tag="${lto:-lto}"
    for f in main def bad1 plain bad2; do $CC $lto -c $T/$f.c -o $T/$f.o45 > $T/$f.log 2>&1 || fail "$f.c ($tag): does not compile"; done
    if ./bin/ln45 -o $T/ok.prg $CRT0 $T/main.o45 $T/def.o45 $LIB > $T/l.log 2>&1; then pass "ln45: both __regs ($tag)"
    else fail "ln45: both __regs ($tag): $(tail -1 $T/l.log)"; fi
    if ! ./bin/ln45 -o $T/b1.prg $CRT0 $T/main.o45 $T/def.o45 $T/bad1.o45 $LIB > $T/l.log 2>&1 &&
       grep -qF "'use1' calls 'ok', which is defined __regs (its result is in A, X, Y, Z), but 'use1''s file declares it without __regs" $T/l.log; then
        pass "ln45: a call passing __sret to a __regs function ($tag)"
    else fail "ln45: a call passing __sret to a __regs function ($tag): $(tail -1 $T/l.log)"; fi
    if ! ./bin/ln45 -o $T/b2.prg $CRT0 $T/main.o45 $T/def.o45 $T/plain.o45 $T/bad2.o45 $LIB > $T/l.log 2>&1 &&
       grep -qF "'use2' calls 'plain' as __regs (its file's declaration), but 'plain' is not defined __regs" $T/l.log; then
        pass "ln45: a call reading the registers of a function that is not __regs ($tag)"
    else fail "ln45: a call reading the registers of a function that is not __regs ($tag): $(tail -1 $T/l.log)"; fi
done

# A hand-written routine: no attributes, taken as the C declaration says;
# .func_flags ret_regs says it too; attributes without it: an error
cat > $T/asm1.s45 <<'EOF'
    .global _ok
    proc _ok
    lda $10
    tax
    inx
    rts
    endproc
EOF
sed 's/^    proc _ok$/    proc _ok\n    .func_flags zp_call, ret_regs/' $T/asm1.s45 > $T/asm2.s45
sed 's/^    proc _ok$/    proc _ok\n    .func_flags zp_call/' $T/asm1.s45 > $T/asm3.s45
$CC -fno-lto -c $T/main.c -o $T/main.o45 > /dev/null 2>&1
for k in 1 2 3; do ./bin/ca45 -c $T/asm$k.s45 -o $T/asm$k.o45 > $T/a$k.log 2>&1 || fail "asm$k.s45 does not assemble: $(head -1 $T/a$k.log)"; done
if ./bin/ln45 -o $T/a1.prg $CRT0 $T/main.o45 $T/asm1.o45 $LIB > $T/l.log 2>&1; then pass "a hand-written routine without attributes"
else fail "a hand-written routine without attributes: $(tail -1 $T/l.log)"; fi
if ./bin/nm45 -f $T/asm2.o45 | grep -q "ret_regs" && ./bin/ln45 -o $T/a2.prg $CRT0 $T/main.o45 $T/asm2.o45 $LIB > $T/l.log 2>&1; then
    pass "a hand-written routine with .func_flags ret_regs"
else fail "a hand-written routine with .func_flags ret_regs: $(tail -1 $T/l.log)"; fi
if ! ./bin/ln45 -o $T/a3.prg $CRT0 $T/main.o45 $T/asm3.o45 $LIB > $T/l.log 2>&1 && grep -qF "but 'ok' is not defined __regs" $T/l.log; then
    pass "a hand-written routine with attributes but no ret_regs"
else fail "a hand-written routine with attributes but no ret_regs: $(tail -1 $T/l.log)"; fi

echo ""
echo "__regs tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
