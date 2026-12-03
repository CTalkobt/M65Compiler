#!/bin/bash
# A struct, union or enum tag as a type name (#807): the warning when a later
# declaration hides a tag that was used as a type, none for C's own uses of a
# tag and an ordinary identifier of one name (struct stat stat;)

CC="./bin/cc45 -O2"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/t.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: tags as type names (#807) ---"

cat > "$SRC" <<'END'
struct P { int x; };
P a;
int P;
struct R { int r; };
int R;
struct tm { int tm_year; };
int year(struct tm *tm) { return tm->tm_year; }
struct stat { int st_size; };
struct stat stat;
int g(void) {
    struct Q { int q; } q1;
    Q b;
    { int Q = 1; b.q = Q; }
    Q c;
    c.q = b.q + q1.q;
    return c.q;
}
int main(void) { return year(0) + stat.st_size + g() + a.x + P + R; }
END

out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1); rc=$?
[ $rc = 0 ] && pass "compiles (tags beside ordinary names)" || { fail "compiles (rc $rc)"; echo "$out"; }
warned() { echo "$out" | grep -q "t.c:$1:[0-9]*: warning: declaration of '$2' hides the type name"; }
warned 3 P && pass "a file-scope variable hiding a tag used as a type warns" || fail "no warning for int P (line 3)"
warned 13 Q && pass "a block's variable hiding a tag used as a type warns" || fail "no warning for int Q (line 13)"
warned 5 R && fail "warned for int R (its tag never used as a type)" || pass "no warning where the tag was never a type"
n=$(echo "$out" | grep -c "warning: declaration of")
[ "$n" = 2 ] && pass "two warnings in all" || fail "$n warnings, 2 expected"

# Once hidden at file scope, the name is the variable: P as a type is an error
cat > "$SRC" <<'END'
struct P { int x; };
int P;
P b;
int main(void) { return 0; }
END
$CC -c "$SRC" -o "$DIR/t.o45" >/dev/null 2>&1 && fail "P as a type after int P compiled" || pass "P as a type after int P is an error"

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
