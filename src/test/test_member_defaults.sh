#!/bin/bash
# default member initializers (#810): the errors, what is allowed, and that
# a global's defaults are the data an explicit initializer gives

CC="./bin/cc45 -O2"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/t.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: default member initializers (#810) ---"

# err: the program and the message it must give
err() {
    printf '%s\n' "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    if [ $? -ne 0 ] && echo "$out" | grep -q "error: .*$2"; then pass "$3"; else fail "$3"; echo "$out" | grep error | head -3; fi
}
ok() {
    printf '%s\n' "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    [ $? -eq 0 ] && pass "$2" || { fail "$2"; echo "$out" | grep error | head -3; }
}

err 'union U { int a = 1; }; int main(void) { return 0; }' \
    "a union member cannot have a default value ('a')" "a union member"
err 'int n; struct S { int a = n; }; int main(void) { return 0; }' \
    "the default value of member 'a' must be a constant expression" "a value that is not a constant"
err 'struct S { int a = ; }; int main(void) { return 0; }' \
    "Expected a default value after '=' for member 'a'" "'=' with no value"
err 'struct S { int a[2] = 1; }; int main(void) { return 0; }' \
    "an array member's default value must be a string ('a')" "an array member"
err 'struct T { int q = 1; }; struct S { struct T t = 1; }; int main(void) { return 0; }' \
    "a struct or union member cannot have a default value ('t')" "a struct member"
err 'struct S { int a = "s"; }; int main(void) { return 0; }' \
    "the default value of member 'a' cannot be a string" "a string for an integer"
err 'struct S { int n; char d[] = "a"; }; int main(void) { return 0; }' \
    "a flexible array member cannot have a default value ('d')" "a flexible array member"

ok 'enum E { A, B }; struct S { int a = 1, b = 2 * 3; long l = 70000L; float f = 0.5; char *s = "x";
    char t[4] = "ab"; unsigned bf : 2 = 3; enum E e = B; signed c = -1; }; struct S g; int main(void) { struct S l; return l.a; }' \
   "defaults of several types"
ok 'struct B { int x = 1; }; struct D : B { int y = 2; }; struct D d; int main(void) { struct D e = { .y = 3 }; return e.x + d.y; }' \
   "a derived struct"

# a global's default values are the bytes its explicit initializer would give
data_of() {
    printf '%s\n' "$1" > "$DIR/d.c"
    $CC -S "$DIR/d.c" -o "$DIR/d.s45" 2>/dev/null && sed -n '/^_g:/,/^$/p' "$DIR/d.s45" | grep -v '^\s*\.dbg'
}
a=$(data_of 'struct B { int x = 4, y; char c = 2; }; struct B g[2] = { [1] = { .x = 9 } };')
b=$(data_of 'struct B { int x, y; char c; }; struct B g[2] = { { 4, 0, 2 }, { 9, 0, 2 } };')
if [ -n "$a" ] && [ "$a" = "$b" ]; then pass "a global's defaults are the data written out"
else fail "a global's defaults differ from the data written out"; echo "$a"; echo "$b"; fi

# a compound literal keeps its designators (they were lost in a declaration's initializer)
printf 'struct P { int x, y; };\nint f(void) { struct P a = (struct P){ .y = 5 }; return a.x; }\n' > "$DIR/c.c"
if $CC -S "$DIR/c.c" -o "$DIR/c.s45" 2>/dev/null && grep -A1 '__init_' "$DIR/c.s45" | grep -q '\.byte 0, 0, 5, 0'; then
    pass "a compound literal's designators"
else fail "a compound literal's designators"; grep -A1 '__init_' "$DIR/c.s45" | head -3; fi

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
