#!/bin/bash
# auto type deduction (#811): the types auto and typeof(expression) give
# (checked at compile time), the errors, and auto with a type keeping its C
# meaning

CC="./bin/cc45 -O2"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/t.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: auto (#811) ---"

HEAD='struct N { int v; signed char c; long l; char name[6]; struct N *next; };
struct D : N { char extra; };
long lf(int a);
signed char sf(void);
unsigned char *pf(void);
char buf[10];
int grid[2][3];
#define SIGNED(x) ((typeof(x))-1 < 0)'

# ok: body (in a function with struct N n, struct N *np, struct D d, signed
# char s8, unsigned char u8, int i, float fl) that must compile
ok() {
    printf '%s\nint f(struct N n, struct N *np, struct D d, signed char s8, unsigned char u8, int i, float fl) { %s return 0; }\n' "$HEAD" "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    [ $? -eq 0 ] && pass "$2" || { fail "$2"; echo "$out" | grep error | head -3; }
}
err() {
    printf '%s\nint f(struct N n, struct N *np, struct D d, signed char s8, unsigned char u8, int i, float fl) { %s return 0; }\n' "$HEAD" "$1" > "$SRC"
    local out; out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
    if [ $? -ne 0 ] && echo "$out" | grep -q "error: .*$2"; then pass "$3"; else fail "$3"; echo "$out" | grep error | head -3; fi
}
A='_Static_assert'

ok "auto a = lf(1); $A(sizeof(a) == 4, \"\"); auto b = sf(); $A(sizeof(b) == 1 && SIGNED(b), \"\"); (void)a; (void)b;" \
   "a call's result (long, signed char)"
ok "auto p = pf(); $A(sizeof(*p) == 1 && !SIGNED(*p), \"\"); (void)p;" "a call returning a pointer"
ok "auto c = n.c; auto l = np->l; auto nm = n.name; auto nx = np->next->next; $A(sizeof(c) == 1 && SIGNED(c) && sizeof(l) == 4 && sizeof(nm) == 2 && sizeof(nm[0]) == 1 && sizeof(*nx) == sizeof(struct N), \"\"); (void)c; (void)l; (void)nm; (void)nx;" \
   "members (., ->, an array member, a chain)"
ok "auto v = d.v; auto e = d.extra; $A(sizeof(v) == 2 && sizeof(e) == 1, \"\"); (void)v; (void)e;" "a member of a base struct"
ok "auto x = s8 * 2; auto y = u8 + u8; auto z = s8 + 1L; $A(sizeof(x) == 2 && SIGNED(x) && sizeof(y) == 2 && !SIGNED(y) && sizeof(z) == 4 && SIGNED(z), \"\"); (void)x; (void)y; (void)z;" \
   "the integer promotions and the usual arithmetic conversions"
ok "auto f2 = fl * 2; auto g = i + 1.0; $A(sizeof(f2) == 5 && sizeof(g) == 5, \"\"); (void)f2; (void)g;" "float"
ok "auto p = buf; auto q = &buf[3]; auto r = p + 2; auto dd = q - p; auto s = \"abc\"; $A(sizeof(p) == 2 && sizeof(*q) == 1 && sizeof(r) == 2 && sizeof(dd) == 2 && SIGNED(dd) && sizeof(s) == 2, \"\"); (void)r; (void)dd; (void)s;" \
   "arrays and strings decay; pointer arithmetic; a pointer difference"
ok "auto row = grid[1]; auto el = grid[1][2]; $A(sizeof(row) == 2 && sizeof(el) == 2, \"\"); (void)row; (void)el;" "a row of a 2-D array decays"
ok "auto t = i ? lf(1) : 2; auto cmp = i < 3; auto sz = sizeof(n); auto neg = -s8; auto inc = i++; $A(sizeof(t) == 4 && sizeof(cmp) == 2 && sizeof(sz) == 2 && SIGNED(neg) && sizeof(inc) == 2, \"\"); (void)t; (void)cmp; (void)sz; (void)neg; (void)inc;" \
   "?:, a comparison, sizeof, unary minus, ++"
ok "auto se = ({ long w = 5; w; }); auto cm = (i, s8); $A(sizeof(se) == 4 && sizeof(cm) == 1, \"\"); (void)se; (void)cm;" "a statement expression, a comma"
ok "const auto cp = np; cp->v = 1; static auto sv = 300000; $A(sizeof(sv) == 4, \"\"); (void)sv;" "const auto on a pointer (the pointer const), static auto"
ok "__auto_type ga = lf(2); $A(sizeof(ga) == 4, \"\"); (void)ga;" "GCC __auto_type"
ok "for (auto k = 0L; k < 3; k++) { $A(sizeof(k) == 4, \"\"); }" "a for loop's declaration"
ok "auto int ai = 3; auto char ac = 'x'; $A(sizeof(ai) == 2 && sizeof(ac) == 1, \"\"); (void)ai; (void)ac;" "auto with a type is C's storage class"
ok "typeof(lf(1)) tl; typeof(n.name) tn; typeof(s8 * 2) tw; typeof(buf) tb; $A(sizeof(tl) == 4 && sizeof(tn) == 6 && SIGNED(tw) && sizeof(tb) == 10 && sizeof(typeof(np->l)) == 4, \"\"); (void)tl; (void)tn; (void)tw; (void)tb;" \
   "typeof(expression) has the real type"

err "auto x;" "'auto' needs an initializer to take the type of 'x' from" "auto without an initializer"
err "auto *p = &i; (void)p;" "'auto' declares 'p' with the initializer's type: no '\\*' or '\\[\\]' with it" "auto *p"
err "auto a = {1}; (void)a;" "'auto' takes the type of 'a' from an expression, not a braced list" "a braced initializer"
err "auto g = grid; (void)g;" "the type of 'g' cannot be worked out from its initializer" "a 2-D array (a pointer to an array)"
err "auto fp = lf; (void)fp;" "the type of 'fp' cannot be worked out from its initializer" "a function's address"

cat > "$SRC" <<'END'
auto gi = 5;
auto gl = 70000;
static auto gs = "hi";
int main(void) { _Static_assert(sizeof(gi) == 2 && sizeof(gl) == 4 && sizeof(gs) == 2, ""); return gi + gs[0]; }
END
out=$($CC -c "$SRC" -o "$DIR/t.o45" 2>&1)
[ $? -eq 0 ] && pass "file scope" || { fail "file scope"; echo "$out" | grep error | head -3; }

echo "Results: $passed passed, $failed failed"
[ $failed = 0 ]
