#!/bin/bash
# default function arguments (#808): the errors, what is allowed, and that a
# call with all its arguments or through a function pointer is unchanged

CC="./bin/cc45 -O2"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/t.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: default function arguments (#808) ---"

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

err 'int f(int a = 1, int b); int main(void) { return f(1, 2); }' \
    "parameter 'b' needs a default value: the one before it has one" "a parameter without one after a default"
err 'int f(int a, int b = 2); int f(int a, int b = 2) { return a + b; } int main(void) { return f(1); }' \
    "a default value for parameter 2 of 'f' is given again" "a default given again"
err 'int f(int a, int b); int f(int a = 1, int b) { return a + b; } int main(void) { return f(1, 2); }' \
    "parameter 'b' needs a default value" "a gap left by a later declaration"
err 'int f(int a, int b = ); int main(void) { return 0; }' \
    "Expected a default value after '=' for parameter 'b'" "'=' with no value"
err 'int f(int a, int b = 2, ...); int main(void) { return 0; }' \
    "a function with '...' cannot have default arguments" "with '...'"
err 'int f(int a, int b = 2) { return a + b; } int main(void) { int (*p)(int, int) = f; return f() + p(1, 2); }' \
    "too few arguments to 'f'" "too few arguments for the parameters without a default"
err 'int f(int a, int b) { return a + b; } int main(void) { return f(1); }' \
    "too few arguments to 'f': 1 given, 2 expected" "too few arguments, no defaults: the call's error, not 'b' undeclared (#922)"
err 'int f(int a, int b) { return a + b; } int main(void) { return f(1, 2, 3); }' \
    "too many arguments to 'f': 3 given, 2 expected" "too many arguments to a prototyped function (#922)"

ok 'int f(int a, int b = 2, int c = 3) { return a + b + c; } int main(void) { return f(1) + f(1, 2) + f(1, 2, 3); }' \
   "calls with one, two and three arguments"
ok 'int f(int a, int b); int f(int a, int b = 9); int main(void) { return f(1); } int f(int a, int b) { return a + b; }' \
   "a default added by a later declaration"
ok 'struct S { int m(int a = 1) { return a; } static int s(int a, int b = 2) { return a + b; } };
    struct T : S { int t; };
    int main(void) { struct S s; struct T t; struct S *p = &s; return s.m() + p->m() + t.m() + S::s(1); }' \
   "methods (., ->, a base's, a static one)"
ok 'int g(int x = 4); int main(void) { int (*fp)(int) = g; return fp(1); } int g(int x) { return x; }' \
   "a function pointer to a function with defaults"

# the defaults are put in at the call: a call with them is the call written out
# (but for the source positions: a default's are its declaration's)
printf 'int h(int a, int b = 7);\nint u(void) { return h(1); }\n' > "$DIR/a.c"
printf 'int h(int a, int b);\nint u(void) { return h(1, (7)); }\n' > "$DIR/b.c"
CC45_DUMP_IR=1 $CC -c "$DIR/a.c" -o "$DIR/a.o45" 2> "$DIR/a.ir"
CC45_DUMP_IR=1 $CC -c "$DIR/b.c" -o "$DIR/b.o45" 2> "$DIR/b.ir"
if [ -s "$DIR/a.ir" ] && diff -q <(sed 's/ ;.*//; /^; Module/d' "$DIR/a.ir") <(sed 's/ ;.*//; /^; Module/d' "$DIR/b.ir") >/dev/null; then
    pass "a call with a default is the same code as the call written out"
else
    fail "a call with a default differs from the call written out"; diff <(sed 's/ ;.*//; /^; Module/d' "$DIR/a.ir") <(sed 's/ ;.*//; /^; Module/d' "$DIR/b.ir") | head -5
fi

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
