#!/bin/bash
# ca45's messages on the assembly cc45 generates (#1067): shown (the trial
# assembly of loop rotation, #138, had sent them to /dev/null), once (ca45's
# passes each added them again), at the C source line and function
#
# ca45 can only warn here on what the user wrote (inline asm): a warning on
# cc45's own code is a code-generation bug (#1064's ldy #317)

CC="./bin/cc45"
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
SRC="$DIR/d.c"

passed=0
failed=0
pass() { echo "  PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

echo "--- Test: ca45's messages on cc45's assembly ---"

cat > "$SRC" <<'EOF'
volatile unsigned char x;
void f(void) {
    unsigned char i;
    for (i = 0; i < x; i++)
        asm("lda #300\n sta $d020");
}
void g(void) { asm("lda #500\n sta $d020"); }
int main(void) { f(); g(); return 0; }
EOF

for opt in -O2 -O0 -Os; do
    out=$($CC $opt -c "$SRC" -o "$DIR/d.o45" 2>&1)
    rc=$?
    n=$(echo "$out" | grep -c "/d.c:5: warning: 8-bit operand overflow (value 300 truncated to 44) \[cc45's assembly line [0-9]*, in _f\]$")
    if [ $rc -eq 0 ] && [ "$n" = 1 ]; then
        pass "$opt: the loop's inline asm (a trial assembly): once, at d.c:5, in _f"
    else
        fail "$opt: the loop's inline asm (rc $rc, $n times): $out"
    fi
    n=$(echo "$out" | grep -c "/d.c:7: warning: 8-bit operand overflow (value 500 truncated to 244) \[cc45's assembly line [0-9]*, in _g\]$")
    [ "$n" = 1 ] && pass "$opt: g's inline asm: once, at d.c:7, in _g" || fail "$opt: g's inline asm ($n times): $out"
done

# ca45 on its own (-c, as cc45 runs it): each message once
printf '    lda #300\n    sta $d020\n    rts\n' > "$DIR/a.s45"
n=$(./bin/ca45 -c "$DIR/a.s45" -o "$DIR/a.o45" 2>&1 >/dev/null | grep -c 'warning: 8-bit operand overflow')
[ "$n" = 1 ] && pass "ca45: a warning once" || fail "ca45: a warning $n times"

echo "Asm diagnostics tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
