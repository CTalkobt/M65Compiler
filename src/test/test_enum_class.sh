#!/bin/bash
# enum class (#812): the conversions and operators refused without a cast,
# what is allowed, and a plain enum's bit-fields beside the underlying-type
# syntax (enum E : 3 is a bit-field's width, enum E : char an underlying type)

CC="./bin/cc45 -O2"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/t.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: enum class (#812) ---"

HEAD='enum class Dir : char { Up, Down };
enum class Key { Up, Fire };
enum Plain { P_A, P_B };
static int takes_int(int v) { return v; }
static Dir takes_dir(Dir d) { return d; }'

# error: body (in a function with Dir d, int i) and the message it must give
err() {
    printf '%s\nint f(Dir d, int i) { %s return 0; }\nint main(void) { return f(Dir::Up, 0); }\n' "$HEAD" "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    if [ $? -ne 0 ] && echo "$out" | grep -q "error: .*$2"; then pass "$3"; else fail "$3"; echo "$out" | grep error | head -3; fi
}
ok() {
    printf '%s\nint f(Dir d, int i) { %s return 0; }\nint main(void) { return f(Dir::Up, 0); }\n' "$HEAD" "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    [ $? -eq 0 ] && pass "$2" || { fail "$2"; echo "$out" | grep error | head -3; }
}

err "i = d;"                    "'enum class Dir' converted to 'int' without a cast" "enum class to int (assignment)"
err "int j = Dir::Down; (void)j;" "'enum class Dir' converted to 'int' without a cast" "enum class to int (initializer)"
err "d = 1;"                    "a value converted to 'enum class Dir' without a cast" "int to enum class"
err "Dir e = Key::Up; (void)e;" "'enum class Key' converted to 'enum class Dir' without a cast" "one enum class to another"
err "i = d + 1;"                "operator '+' on 'enum class Dir'" "arithmetic"
err "if (d == 1) i = 2;"        "'==' compares 'enum class Dir' with another type" "comparison with an integer"
err "if (d == Key::Up) i = 2;"  "'==' compares 'enum class Dir' with another type" "comparison with another enum class"
err "d += 1;"                   "operator '+=' on 'enum class Dir'" "compound assignment"
err "i = -d;"                   "operator '-' on 'enum class Dir'" "unary minus"
err "d++;"                      "operator '++' on 'enum class Dir'" "increment"
err "if (d) i = 1;"             "'enum class Dir' as a condition" "a condition (if)"
err "i = d ? 1 : 2;"            "'enum class Dir' as a condition" "a condition (?:)"
err "takes_int(d);"             "'enum class Dir' converted to 'int' without a cast" "an argument for an int parameter"
err "takes_dir(i);"             "a value converted to 'enum class Dir' without a cast" "an int argument for an enum class parameter"
err "return d;"                 "'enum class Dir' converted to 'int' without a cast" "returned as int"
err "i = Up;"                   "Up" "an enumerator unqualified"
err "d = Dir::Left;"            "'Left' is not an enumerator of enum class 'Dir'" "an enumerator it does not have"

ok  "i = (int)d + (int)Key::Fire; d = (Dir)i; if (d == Dir::Down && d != Dir::Up) i = 1;" "casts and comparisons"
ok  "switch (d) { case Dir::Up: i = 1; break; case Dir::Down: i = 2; break; }" "a switch with E::A labels"
ok  "Dir *p = &d; *p = Dir::Down; d = takes_dir(*p);" "a pointer, a parameter and a result"
ok  "i = P_A + Plain::P_B;" "a plain enum's enumerators still convert"

cat > "$SRC" <<'END'
enum Plain { P_A, P_B };
struct S { enum Plain f : 3; enum Plain : 2; enum Plain g : 1; };
enum class Bad : float { X };
int main(void) { return 0; }
END
out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
echo "$out" | grep -q "t.c:3:.*error: an enum's underlying type must be an integer type ('float' given)" &&
    pass "a float underlying type is refused" || { fail "float underlying type"; echo "$out" | head -5; }
echo "$out" | grep -q "t.c:2:" && fail "an enum bit-field (enum Plain : 2) misread" || pass "enum Plain : 2 is still a bit-field"

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
