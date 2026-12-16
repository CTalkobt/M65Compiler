#!/usr/bin/env bash
# test_budget.sh — __budget(cycles = n, bytes = n, exact) (#773): cc45's
# syntax on a function and on a block, ca45's check of the code emitted
# (.budget / .endbudget: the longest path's cycles at 40 MHz, the bytes the
# paths reach, a call into the same object), -Rbudget's notes, and the errors
# for what phase 1 does not check yet (a loop, a call to another file, a call
# through a pointer, exact)
cd "$(dirname "$0")/../.." || exit 1
BIN=./bin
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
passed=0
failed=0
ok() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }
# has <name> <file> <text>: the file has the text (a fixed string)
has() { if grep -qF -- "$3" "$2"; then ok "$1"; else bad "$1 (no '$3')"; sed 's/^/    /' "$2" | head -20; fi; }
hasnt() { if grep -qF -- "$3" "$2"; then bad "$1 ('$3')"; sed 's/^/    /' "$2" | head -20; else ok "$1"; fi; }

# --- ca45: the arithmetic, on code written by hand ------------------------
# _g: lda abs 5 + rts 5 = 10. _f: lda # 2, bne 2 (not taken) / 4 (taken),
# jsr 5 + _g's 10, sta abs 4, rts 5: 28 not taken, 15 taken; 11 bytes.
# _h's block: two sta abs, 8 cycles, 6 bytes (not the lda before it, not
# the store and rts after it)
asm() {
    cat <<EOF
    .segment "code"
    proc _g
    .global _g
    lda \$1000
    rts
    endproc
    proc _f
    .global _f
    .budget 0, $1, $2, 0, 10, 1, "t.c"
    lda #1
    bne @x
    jsr _g
@x: sta \$1000
    rts
    endproc
    proc _h
    .global _h
    lda #0
    .budget 1, $3, 0, 0, 20, 5, "t.c"
    sta \$1000
    sta \$1001
    .endbudget 1
    sta \$1002
    rts
    endproc
EOF
}
asm 28 11 8 > "$TMP/a.s45"
if $BIN/ca45 -c -Rbudget "$TMP/a.s45" -o "$TMP/a.o45" > /dev/null 2> "$TMP/a.err"; then ok "ca45: budgets met assemble"
else bad "ca45: budgets met assemble"; cat "$TMP/a.err"; fi
has "ca45: the longest path (a branch not taken, a call into the object)" "$TMP/a.err" \
    "t.c:10:1: note: __budget(cycles = 28, bytes = 11): the longest path takes 28 cycles; its code is 11 bytes"
has "ca45: a block, from .budget to .endbudget" "$TMP/a.err" \
    "t.c:20:5: note: __budget(cycles = 8): the longest path takes 8 cycles; its code is 6 bytes"
asm 27 10 7 > "$TMP/b.s45"
if $BIN/ca45 -c "$TMP/b.s45" -o "$TMP/b.o45" > /dev/null 2> "$TMP/b.err"; then bad "ca45: budgets exceeded fail"
else ok "ca45: budgets exceeded fail"; fi
has "ca45: cycles over" "$TMP/b.err" "error: __budget(cycles = 27, bytes = 10): the longest path takes 28 cycles, 1 over"
has "ca45: bytes over" "$TMP/b.err" "error: __budget(cycles = 27, bytes = 10): its code is 11 bytes, 1 over"
has "ca45: a block's cycles over" "$TMP/b.err" "t.c:20:5: error: __budget(cycles = 7): the longest path takes 8 cycles, 1 over"
[ -e "$TMP/b.o45" ] && bad "ca45: no object when a budget is exceeded" || ok "ca45: no object when a budget is exceeded"

# --- cc45: a function's and a block's -------------------------------------
cat > "$TMP/c.c" <<'EOF'
unsigned char a, b, c;
void helper(void) { a++; if (a == 7) c = 1; }
__budget(cycles = 100, bytes = 40) void caller(void) {
    helper();
    b = a;
}
__budget(cycles = 90) void proto(void);
void proto(void) { a = 1; }
void frame(void) {
    __budget(cycles = 60) {
        if (a) { b = 1; return; }
        c = 2;
        __budget(bytes = 20) { a = 3; }
    }
    b = 9;
}
int main(void) { caller(); proto(); frame(); return 0; }
EOF
for opts in "" "-O0" "-Os" "-ffunction-sections" "-fno-zpcall"; do
    if $BIN/cc45 $opts -Rbudget -c "$TMP/c.c" -o "$TMP/c.o45" 2> "$TMP/c.err"; then ok "cc45 $opts: budgets met"
    else bad "cc45 $opts: budgets met"; cat "$TMP/c.err"; continue; fi
    has "cc45 $opts: the function's note" "$TMP/c.err" "c.c:3:1: note: __budget(cycles = 100, bytes = 40): the longest path takes"
    has "cc45 $opts: the prototype's budget, on the definition" "$TMP/c.err" "c.c:7:1: note: __budget(cycles = 90)"
    has "cc45 $opts: the block's note" "$TMP/c.err" "c.c:10:5: note: __budget(cycles = 60)"
    has "cc45 $opts: the nested block's note" "$TMP/c.err" "c.c:13:9: note: __budget(bytes = 20)"
done
$BIN/cc45 -Rbudget -c "$TMP/c.c" -o "$TMP/c.o45" 2> "$TMP/c.err"
# the call: the jsr, helper's longest path (bne not taken) and its rts, caller's own code
has "cc45: a call adds the callee's longest path" "$TMP/c.err" "the longest path takes 44 cycles; its code is 10 bytes (line 4: 30, line 5: 14)"
$BIN/cc45 -c "$TMP/c.c" -o "$TMP/c.o45" 2> "$TMP/c.err"
hasnt "cc45: no notes without -Rbudget" "$TMP/c.err" "note: __budget"
if $BIN/cc45 -flto -Rbudget "$TMP/c.c" -o "$TMP/c.prg" 2> "$TMP/l.err"; then ok "cc45 -flto: links"; else bad "cc45 -flto: links"; cat "$TMP/l.err"; fi
has "cc45 -flto: checked again on the code made at link time" "$TMP/l.err" "note: __budget(cycles = 100, bytes = 40)"

# --- cc45: exceeded, and what phase 1 does not check ----------------------
cat > "$TMP/d.c" <<'EOF'
unsigned char a, b, c, tab[10];
unsigned int w;
void (*fp)(void);
__budget(cycles = 10) void tight(void) { a = b + c; if (a > 10) b = 0; }
__budget(bytes = 8) void big(void) { a = 1; b = 2; c = 3; w = 1234; }
__budget(cycles = 500) void looping(void) { for (unsigned char i = 0; i < 10; i++) tab[i] = i; }
__budget(cycles = 500) void mul(void) { w = w * (unsigned)b; }
__budget(cycles = 99) void viaptr(void) { fp(); }
__budget(cycles = 50, exact) void ex(void) { a = 0; }
int main(void) { tight(); big(); looping(); mul(); viaptr(); ex(); return 0; }
EOF
if $BIN/cc45 -c "$TMP/d.c" -o "$TMP/d.o45" 2> "$TMP/d.err"; then bad "cc45: exceeded budgets fail"; else ok "cc45: exceeded budgets fail"; fi
has "cc45: cycles over" "$TMP/d.err" "d.c:4:1: error: __budget(cycles = 10): the longest path takes"
has "cc45: bytes over" "$TMP/d.err" "d.c:5:1: error: __budget(bytes = 8): its code is"
has "cc45: a loop" "$TMP/d.err" "d.c:6:1: error: __budget(cycles = 500): a loop: loops in a budget are not supported yet (#773)"
has "cc45: a library call" "$TMP/d.err" "d.c:7:1: error: __budget(cycles = 500): calls '__mul16', which is in another file or the library"
has "cc45: a call through a pointer" "$TMP/d.err" "d.c:8:1: error: __budget(cycles = 99): a jump or call through a pointer"
has "cc45: exact" "$TMP/d.err" "d.c:9:1: error: __budget(cycles = 50, exact): 'exact' is not supported yet (#773)"

# --- cc45: the syntax's errors --------------------------------------------
n=0
while IFS='|' read -r src want; do
    n=$((n + 1))
    printf '%s\n' "$src" > "$TMP/p$n.c"
    $BIN/cc45 -c "$TMP/p$n.c" -o "$TMP/p$n.o45" > "$TMP/p$n.err" 2>&1 && bad "syntax: '$src' rejected" || has "syntax: '$src'" "$TMP/p$n.err" "$want"
done <<'EOF'
__budget(300) void f(void) {}|__budget's limits are named
__budget(cycles = 1, speed = 2) void f(void) {}|unknown limit 'speed'
__budget(cycles = 0) void f(void) {}|cycles = 1 to 16777215, not 0
__budget(cycles = 5) __budget(bytes = 5) void f(void) {}|two __budget(...) on one declaration or block
__budget() void f(void) {}|__budget needs a limit
int n; __budget(cycles = n) void f(void) {}|cycles = a constant expression
__budget(cycles = 5) int x;|__budget(...) applies to a function or to a block in one
int a; void f(void) { __budget(cycles = 5) a = 1; }|__budget(...) in a function applies to a block: { ... }
EOF

echo ""
echo "test_budget: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
