#!/bin/bash
# __carry (#770): a bool function whose result is the carry flag, not A.
# The declaration's errors, the code cc45 writes for its returns and its
# callers, the object's ret_carry flag, and ln45's check that a call reads the
# result where the definition leaves it (the run time: test_xemu.sh,
# test_carry_xemu.c).
cd "$(dirname "$0")/../.."
CC="./bin/cc45 -O2"
T=build/test/carry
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
err "an int function" "__carry needs a function returning bool: 'f' returns int" \
    'int __carry f(void) { return 1; }'
err "a function returning a pointer to bool" "__carry needs a function returning bool" \
    '__carry bool *f(void) { return 0; }'
err "a pointer to a function" "__carry applies to a function returning bool (not to a pointer to one, nor a variable)" \
    '__carry bool (*fp)(void);\nbool g(void) { return 1; }'
err "a local pointer to a function" "__carry applies to a function returning bool (not to a pointer to one" \
    'void h(void) { __carry bool (*fp)(void); }'
err "a variable" "__carry applies to a function returning bool, not to 'v'" \
    '__carry unsigned char v;'
err "an interrupt handler" "an __interrupt function cannot be __carry (its rti restores the flags)" \
    '__carry __interrupt bool f(void) { return 1; }'
err "main" "main cannot be __carry (crt0 reads its result from A and X)" \
    '__carry bool main(void) { return 1; }'
err "its address in an initializer" "the address of the __carry function 'f' cannot be taken (in the initializer of 'p'" \
    '__carry bool f(void) { return 1; }\nbool (*p)(void) = f;'
err "its address in code" "the address of the __carry function 'f' cannot be taken (a call through a pointer reads its result from A)" \
    '__carry bool f(void) { return 1; }\nvoid *g(void) { return (void *)f; }'
err "a prototype without, a definition with" "'f' is declared __carry here but not before" \
    'bool f(void);\n__carry bool f(void) { return 1; }'
err "a prototype with, a definition without" "'f' is declared without __carry here but __carry before" \
    '__carry bool f(void);\nbool f(void) { return 1; }'
printf '__carry bool f(void);\n__carry bool f(void) { return 1; }\n' > $T/ok.c
if $CC -c $T/ok.c -o $T/ok.o45 > $T/ok.log 2>&1 && ! grep -q "warning" $T/ok.log; then pass "a prototype and a definition, both __carry"
else fail "a prototype and a definition, both __carry: $(head -1 $T/ok.log)"; fi

# The code: each function's lines between proc and endproc, for both
# conventions and -O0 / -Os
cat > $T/c.c <<'EOF'
unsigned char x;
__carry bool ready(unsigned char a) { return a >= 5; }
__carry bool same(unsigned char a) { return a == x; }
__carry bool yes(void) { return 1; }
__carry bool none(void) { return 0; }
__attribute__((noinline)) __carry bool r2(unsigned char a) { return a >= 7; }
__carry bool fwd(unsigned char a) { return r2(a); }
void use(unsigned char a) { if (r2(a)) x = 1; else x = 2; }
void unuse(unsigned char a) { if (!r2(a)) x = 3; }
unsigned char val(unsigned char a) { return r2(a); }
void loops(unsigned char a) { while (r2(a)) a--; do a++; while (!r2(a)); }
EOF
fn() { awk -v p="proc _$1" '$0 ~ p"([ ,]|$)" {on=1} on && !/^[ \t]*[.;]/ && !/^[ \t]*$/ && !/:$/ {print $1" "$2} /endproc/ {on=0}' $T/c.s45; }
for opt in "" "-fno-zpcall" "-Os"; do
    if ! $CC $opt -S $T/c.c -o $T/c.s45 > $T/c.log 2>&1; then fail "the code ($opt): does not compile"; continue; fi
    # a compare is the result: no 0 / 1 in A
    if fn ready | grep -q "cmp #5" && ! fn ready | grep -q "rol"; then pass "a >= 5: the compare's carry ($opt)"
    else fail "a >= 5 ($opt): $(fn ready | tr '\n' ';')"; fi
    if fn yes | grep -q "^sec" && fn none | grep -q "^clc"; then pass "return 1 / 0: sec / clc ($opt)"
    else fail "return 1 / 0 ($opt): $(fn yes | tr '\n' ';') / $(fn none | tr '\n' ';')"; fi
    if fn same | grep -q "^sec" && fn same | grep -q "^clc" && ! fn same | grep -q "php"; then pass "a == x: Z to C ($opt)"
    else fail "a == x ($opt): $(fn same | tr '\n' ';')"; fi
    # a __carry call returned by a __carry function: jmp (or jsr, rts), C kept
    if ! fn fwd | grep -q "rol\|cmp #1"; then pass "return r2(a): the callee's carry ($opt)"
    else fail "return r2(a) ($opt): $(fn fwd | tr '\n' ';')"; fi
    if fn use | grep -A1 "jsr _r2" | grep -q "bcs\|bcc"; then pass "if (r2(a)): a branch on C ($opt)"
    else fail "if (r2(a)) ($opt): $(fn use | tr '\n' ';')"; fi
    if fn unuse | grep -A1 "jsr _r2" | grep -q "bcs\|bcc"; then pass "if (!r2(a)): a branch on C ($opt)"
    else fail "if (!r2(a)) ($opt): $(fn unuse | tr '\n' ';')"; fi
    if [ "$(fn loops | grep -A1 "jsr _r2" | grep -c "bcs\|bcc")" = 2 ]; then pass "while (r2(a)), do ... while (!r2(a)): branches on C ($opt)"
    else fail "the loops ($opt): $(fn loops | tr '\n' ';')"; fi
    if fn val | grep -A2 "jsr _r2" | tr '\n' ' ' | grep -q "lda #0 rol"; then pass "its value: lda #0, rol ($opt)"
    else fail "its value ($opt): $(fn val | tr '\n' ';')"; fi
done

# With a stack frame (recursion): A through the epilogue (its frame
# clean-up adds), cmp #1 right before the rts
printf '__carry bool rec(unsigned char a) { unsigned char t[3]; t[0] = a; t[1] = a + 1; t[2] = a + 2; if (a == 0) return t[2] == 2; return rec(a - 1) && t[1] > 1; }\n' > $T/f.c
for opt in "" "-fno-zpcall"; do
    $CC $opt -S $T/f.c -o $T/f.s45 > $T/f.log 2>&1
    tail2=$(awk '/proc _rec/,/endproc/' $T/f.s45 | grep -v '^\s*[.;]' | grep -v '^\s*$' | grep -B2 '^[ \t]*rts' | tr -s ' \t' ' ' | tr '\n' ';')
    if grep -q "lda __zp_scratch; cmp #1; rts" <<< "$tail2"; then pass "a stack frame: cmp #1 after the epilogue ($opt)"
    else fail "a stack frame ($opt): $tail2"; fi
done

# The object: ret_carry in the function's attributes; cc45.carrycall.<callee>
# for a call that reads the carry
$CC -c $T/c.c -o $T/c.o45 > /dev/null 2>&1
if ./bin/nm45 -f $T/c.o45 | grep " _ready  " | grep -q "ret_carry" && ! ./bin/nm45 -f $T/c.o45 | grep " _use  " | grep -q "ret_carry"; then
    pass "nm45 -f: ret_carry on a __carry function only"
else fail "nm45 -f: $(./bin/nm45 -f $T/c.o45 | grep ' _ready  ')"; fi
if ./bin/nm45 $T/c.o45 | grep -q "cc45.carrycall._r2"; then pass "cc45.carrycall._r2 marks its calls"
else fail "no cc45.carrycall._r2 in the object"; fi

# ln45: the caller's declaration and the definition agree (each way), with
# link-time code generation and without (noinline: a callee inlined across
# files needs no convention)
cat > $T/main.c <<'EOF'
__carry bool ok(unsigned char a);
#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
void main() { RESULT(0) = ok(5) && !ok(4); RESULT(1) = 0xAA; }
EOF
printf '__attribute__((noinline)) __carry bool ok(unsigned char a) { return a >= 5; }\n' > $T/def.c
printf 'bool ok(unsigned char a);\nunsigned char use1(unsigned char a) { return ok(a) ? 1 : 2; }\n' > $T/bad1.c
printf '__attribute__((noinline)) bool plain(unsigned char a) { return a >= 5; }\n' > $T/plain.c
printf '__carry bool plain(unsigned char a);\nunsigned char use2(unsigned char a) { return plain(a) ? 1 : 2; }\n' > $T/bad2.c
for lto in "" "-fno-lto"; do
    tag="${lto:-lto}"
    for f in main def bad1 plain bad2; do $CC $lto -c $T/$f.c -o $T/$f.o45 > $T/$f.log 2>&1 || fail "$f.c ($tag): does not compile"; done
    if ./bin/ln45 -o $T/ok.prg $CRT0 $T/main.o45 $T/def.o45 $LIB > $T/l.log 2>&1; then pass "ln45: both __carry ($tag)"
    else fail "ln45: both __carry ($tag): $(tail -1 $T/l.log)"; fi
    if ! ./bin/ln45 -o $T/b1.prg $CRT0 $T/main.o45 $T/def.o45 $T/bad1.o45 $LIB > $T/l.log 2>&1 &&
       grep -qF "'use1' calls 'ok', which is defined __carry (its result is the carry), but 'use1''s file declares it without __carry" $T/l.log; then
        pass "ln45: a call reading A of a __carry function ($tag)"
    else fail "ln45: a call reading A of a __carry function ($tag): $(tail -1 $T/l.log)"; fi
    if ! ./bin/ln45 -o $T/b2.prg $CRT0 $T/main.o45 $T/def.o45 $T/plain.o45 $T/bad2.o45 $LIB > $T/l.log 2>&1 &&
       grep -qF "'use2' calls 'plain' as __carry (its file's declaration), but 'plain' is not defined __carry" $T/l.log; then
        pass "ln45: a call reading C of a function that is not __carry ($tag)"
    else fail "ln45: a call reading C of a function that is not __carry ($tag): $(tail -1 $T/l.log)"; fi
done

# A hand-written routine: no attributes, taken as the C declaration says;
# .func_flags ret_carry says it too; attributes without it: an error
cat > $T/asm1.s45 <<'EOF'
    .global _ok
    proc _ok
    lda $10
    cmp #5
    rts
    endproc
EOF
sed 's/^    proc _ok$/    proc _ok\n    .func_flags zp_call, ret_carry/' $T/asm1.s45 > $T/asm2.s45
sed 's/^    proc _ok$/    proc _ok\n    .func_flags zp_call/' $T/asm1.s45 > $T/asm3.s45
$CC -fno-lto -c $T/main.c -o $T/main.o45 > /dev/null 2>&1
for k in 1 2 3; do ./bin/ca45 -c $T/asm$k.s45 -o $T/asm$k.o45 > $T/a$k.log 2>&1 || fail "asm$k.s45 does not assemble: $(head -1 $T/a$k.log)"; done
if ./bin/ln45 -o $T/a1.prg $CRT0 $T/main.o45 $T/asm1.o45 $LIB > $T/l.log 2>&1; then pass "a hand-written routine without attributes"
else fail "a hand-written routine without attributes: $(tail -1 $T/l.log)"; fi
if ./bin/nm45 -f $T/asm2.o45 | grep -q "ret_carry" && ./bin/ln45 -o $T/a2.prg $CRT0 $T/main.o45 $T/asm2.o45 $LIB > $T/l.log 2>&1; then
    pass "a hand-written routine with .func_flags ret_carry"
else fail "a hand-written routine with .func_flags ret_carry: $(tail -1 $T/l.log)"; fi
if ! ./bin/ln45 -o $T/a3.prg $CRT0 $T/main.o45 $T/asm3.o45 $LIB > $T/l.log 2>&1 && grep -qF "but 'ok' is not defined __carry" $T/l.log; then
    pass "a hand-written routine with attributes but no ret_carry"
else fail "a hand-written routine with attributes but no ret_carry: $(tail -1 $T/l.log)"; fi

echo ""
echo "__carry tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
