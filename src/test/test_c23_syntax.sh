#!/bin/bash
# C23 literals and keywords (#799-#802): the errors of binary constants,
# digit separators, static_assert without a message and nullptr converted
# to an integer, in cc45 and in cp45's #if. (Their values at run time:
# src/test-resources/test_c23_syntax_xemu.c, make test-xemu.)

CC="$PWD/bin/cc45 -O2"
D="build/test_c23_syntax"
rm -rf "$D"; mkdir -p "$D"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

# error "<source>" "<text the error must contain>": the compile fails with it
error() {
    printf '%s\n' "$1" > "$D/e.c"
    local out rc
    out=$($CC -c "$D/e.c" -o "$D/e.o45" 2>&1); rc=$?
    if [ $rc -ne 0 ] && grep -qF -- "$2" <<< "$out"; then
        pass "$2"
    else
        fail "$2 (exit $rc: $(head -c 300 <<< "$out"))"
    fi
}

# ok "<source>" "<description>": it compiles without an error
ok() {
    printf '%s\n' "$1" > "$D/o.c"
    local out
    if out=$($CC -c "$D/o.c" -o "$D/o.o45" 2>&1) && ! grep -q "error" <<< "$out"; then
        pass "$2"
    else
        fail "$2 ($(head -c 300 <<< "$out"))"
    fi
}

echo "--- binary constants (#801) ---"
error 'int f(void) { return 0b102; }' "invalid digit '2' in binary constant"
error 'int f(void) { return 0B19; }' "invalid digit '9' in binary constant"
error 'int f(void) { return 0b; }' "binary constant '0b' has no digits"
printf '#if 0b12\n#endif\n' > "$D/if.c"
if $CC -c "$D/if.c" -o "$D/if.o45" 2>&1 | grep -qF "invalid digit '2' in binary constant"; then
    pass "#if: invalid digit '2' in binary constant"
else
    fail "#if: invalid digit '2' in binary constant"
fi
ok 'unsigned long f(void) { return 0b101 + 0B1u + 0b1L + 0b1UL; }' "binary constants with suffixes"

echo "--- digit separators (#802) ---"
error "int f(void) { return 1''000; }" "doubled digit separator in '1''000'"
error "int f(void) { return 1'; }" "digit separator at the end of a number"
error "int f(void) { return 1'u; }" "digit separator at the end of the digits (before the suffix)"
error "int f(void) { return 0x'FF; }" "digit separator after the prefix '0x'"
error "int f(void) { return 0b'1; }" "digit separator after the prefix '0b'"
error "double f(void) { return 1'.5; }" "digit separator next to the radix point"
error "double f(void) { return 1.'5; }" "digit separator next to the radix point"
error "double f(void) { return 1'e5; }" "digit separator next to the exponent"
error "double f(void) { return 1e'5; }" "digit separator next to the exponent"
error "double f(void) { return 0x1'p3; }" "digit separator next to the exponent"
for src in "1''0" "0x'10" "1'"; do
    printf '#if %s\n#endif\n' "$src" > "$D/if.c"
    if $CC -c "$D/if.c" -o "$D/if.o45" 2>&1 | grep -qE "#if: (doubled )?digit separator"; then
        pass "#if $src is an error"
    else
        fail "#if $src is an error"
    fi
done
ok "int f(void) { return 1'000 + 0xD0'20 + 0b1010'0101 + 0'17; } // it's a comment" "separators, a quote in a comment after them"
ok "#define T(x) ((x) * 2)
int f(void) { return T(1'0) + T(0xF'F); }" "separators in a macro's arguments"

echo "--- static_assert (#800) ---"
error 'static_assert(sizeof(int) == 3);' "Static assertion failed at 1:1: sizeof(int) == 3"
error 'static_assert(sizeof(int) == 3, "int is 3");' "Static assertion failed at 1:1: int is 3"
error '_Static_assert(2 + 2 == 5);' "Static assertion failed at 1:1: 2 + 2 == 5"
error 'void f(void) { static_assert(sizeof(long) == 2); }' "sizeof(long) == 2"
error 'struct s { int a; static_assert(sizeof(int) == 1); };' "Static assertion failed at 1:19: sizeof(int) == 1"
ok 'static_assert(1); struct s { char c; static_assert(sizeof(char) == 1, "c"); }; void f(void) { static_assert(sizeof(struct s) == 1); }' \
   "static_assert at file scope, in a struct body and a block"

echo "--- bool, true, false, nullptr (#799) ---"
error 'int x = nullptr;' "nullptr converted to 'int' without a cast"
error 'void f(void) { long y; y = nullptr; (void)y; }' "nullptr converted to 'long' without a cast"
error 'int g(int); void f(void) { g(nullptr); }' "nullptr converted to 'int' without a cast"
error 'char f(void) { return nullptr; }' "nullptr converted to 'char' without a cast"
ok 'typedef char *str; struct n { struct n *next; };
str f(void) { str a = nullptr; char *b = nullptr; struct n m = { nullptr }; void (*fp)(void) = nullptr;
  bool z = nullptr; int i = (int)nullptr; (void)b; (void)m; (void)fp; (void)z; (void)i; return a; }' \
   "nullptr to pointers, a typedef pointer, a function pointer, bool, (int) cast"
ok '#include <stdbool.h>
bool f(bool b) { return b ? true : false; }
#if !true || false
#error "true in #if"
#endif' "<stdbool.h> with the keywords, true / false in #if"

rm -rf "$D"
echo ""
echo "C23 syntax tests: $passed passed, $failed failed"
if [ $failed -ne 0 ]; then exit 1; fi
