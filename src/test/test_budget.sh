#!/usr/bin/env bash
# test_budget.sh — __budget(cycles = n, bytes = n, exact) (#773): cc45's
# syntax on a function and on a block, ca45's check of the code emitted
# (.budget / .endbudget: the longest path's cycles at 40 MHz, the bytes the
# paths reach, a call into the same object), ln45's check of the budgets
# whose paths call into another object (OPT_BUDGET), loops (.loopbound:
# cc45's on a counted for loop, written by hand), -Rbudget's notes, and the
# errors for what is not checked (a loop with no bound, a call through a
# pointer, exact); stack, zp and total_bytes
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
# (a program: checked where its code is final, by ca45 or, with link-time
# code generation, by ln45; once either way)
for opts in "" "-O0" "-Os" "-ffunction-sections" "-fno-zpcall" "-fno-lto"; do
    if $BIN/cc45 $opts -Rbudget "$TMP/c.c" -o "$TMP/c.prg" 2> "$TMP/c.err"; then ok "cc45 $opts: budgets met"
    else bad "cc45 $opts: budgets met"; cat "$TMP/c.err"; continue; fi
    has "cc45 $opts: the function's note" "$TMP/c.err" "c.c:3:1: note: __budget(cycles = 100, bytes = 40): the longest path takes"
    has "cc45 $opts: the prototype's budget, on the definition" "$TMP/c.err" "c.c:7:1: note: __budget(cycles = 90)"
    has "cc45 $opts: the block's note" "$TMP/c.err" "c.c:10:5: note: __budget(cycles = 60)"
    has "cc45 $opts: the nested block's note" "$TMP/c.err" "c.c:13:9: note: __budget(bytes = 20)"
    n=$(grep -c "note: __budget" "$TMP/c.err")
    [ "$n" = 4 ] && ok "cc45 $opts: each budget reported once" || bad "cc45 $opts: each budget reported once ($n notes)"
done
# the call: the jsr, helper's longest path (bne not taken) and its rts, caller's own code
$BIN/cc45 -Rbudget -c -fno-lto "$TMP/c.c" -o "$TMP/c.o45" 2> "$TMP/c.err"
has "cc45 -c -fno-lto: ca45 checks, a call adds the callee's longest path" "$TMP/c.err" \
    "the longest path takes 44 cycles; its code is 10 bytes (line 4: 30, line 5: 14)"
$BIN/cc45 -Rbudget "$TMP/c.c" -o "$TMP/c.prg" 2> "$TMP/c.err"
has "cc45: ln45 checks the code made at link time" "$TMP/c.err" \
    "the longest path takes 44 cycles; its code is 10 bytes (line 4: 30, line 5: 14)"
$BIN/cc45 -Rbudget -c "$TMP/c.c" -o "$TMP/c.o45" 2> "$TMP/c.err"
hasnt "cc45 -c: with link-time code generation, nothing reported before the link" "$TMP/c.err" "__budget"
$BIN/cc45 "$TMP/c.c" -o "$TMP/c.prg" 2> "$TMP/c.err"
hasnt "cc45: no notes without -Rbudget" "$TMP/c.err" "note: __budget"

# --- cc45: exceeded, and what is not checked yet ---------------------------
cat > "$TMP/d.c" <<'EOF'
unsigned char a, b, c, tab[10];
unsigned int w;
void (*fp)(void);
__budget(cycles = 10) void tight(void) { a = b + c; if (a > 10) b = 0; }
__budget(bytes = 8) void big(void) { a = 1; b = 2; c = 3; w = 1234; }
__budget(cycles = 500) void looping(void) { for (unsigned char i = 0; i < b; i++) tab[i] = i; }
__budget(cycles = 500) void mul(void) { w = w * (unsigned)b; }
__budget(cycles = 99) void viaptr(void) { fp(); }
int main(void) { tight(); big(); looping(); mul(); viaptr(); return 0; }
EOF
if $BIN/cc45 -c -fno-lto "$TMP/d.c" -o "$TMP/d.o45" 2> "$TMP/d0.err"; then bad "cc45 -c -fno-lto: exceeded budgets fail to compile"
else ok "cc45 -c -fno-lto: exceeded budgets fail to compile"; fi
has "cc45 -c -fno-lto: cycles over" "$TMP/d0.err" "d.c:4:1: error: __budget(cycles = 10): the longest path takes"
if $BIN/cc45 "$TMP/d.c" -o "$TMP/d.prg" 2> "$TMP/d.err"; then bad "cc45: exceeded budgets fail"; else ok "cc45: exceeded budgets fail"; fi
has "cc45: cycles over" "$TMP/d.err" "d.c:4:1: error: __budget(cycles = 10): the longest path takes"
has "cc45: bytes over" "$TMP/d.err" "d.c:5:1: error: __budget(bytes = 8): its code is"
has "cc45: a loop with no bound" "$TMP/d.err" \
    "d.c:6:1: error: __budget(cycles = 500): a loop whose number of iterations is not known (cc45 knows it for a loop whose variable has a constant start, end and step; in assembly: .loopbound N) (line 6)"
hasnt "cc45: a library call is checked by ln45" "$TMP/d.err" "d.c:7:1"
hasnt "cc45 -c -fno-lto: a library call is left to ln45" "$TMP/d0.err" "d.c:7:1"
has "cc45: a call through a pointer" "$TMP/d.err" "d.c:8:1: error: __budget(cycles = 99): a jump or call through a pointer"

# --- ln45: calls into another object ---------------------------------------
# _f: jsr 5 + _ext's 10 (lda abs 5, rts 5), sta abs 4, rts 5: 24 cycles, 7
# bytes; _h's block: the jsr and _ext, 15 cycles, 3 bytes
xasm() {
    cat <<EOF
    .segment "code"
    .extern _ext
    proc _f
    .global _f
    .budget 0, $1, $2, 0, 10, 1, "x.c"
    jsr _ext
    sta \$1000
    rts
    endproc
    proc _h
    .global _h
    lda #0
    .budget 1, $3, 0, 0, 20, 5, "x.c"
    jsr _ext
    .endbudget 1
    sta \$1002
    rts
    endproc
EOF
}
printf '    .segment "code"\n    proc _ext\n    .global _ext\n    lda $1000\n    rts\n    endproc\n' > "$TMP/y.s45"
$BIN/ca45 -c "$TMP/y.s45" -o "$TMP/y.o45" > /dev/null
xasm 24 7 15 > "$TMP/x.s45"
if $BIN/ca45 -c -Rbudget "$TMP/x.s45" -o "$TMP/x.o45" > /dev/null 2> "$TMP/x.err"; then ok "ca45: a call into another object is left to ln45"
else bad "ca45: a call into another object is left to ln45"; cat "$TMP/x.err"; fi
hasnt "ca45: no note for a budget left to ln45" "$TMP/x.err" "note: __budget"
if $BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/xy.prg" "$TMP/x.o45" "$TMP/y.o45" > /dev/null 2> "$TMP/xy.err"; then ok "ln45: budgets met link"
else bad "ln45: budgets met link"; cat "$TMP/xy.err"; fi
has "ln45: the callee in another object" "$TMP/xy.err" \
    "x.c:10:1: note: __budget(cycles = 24, bytes = 7): the longest path takes 24 cycles; its code is 7 bytes"
has "ln45: a block calling into another object" "$TMP/xy.err" \
    "x.c:20:5: note: __budget(cycles = 15): the longest path takes 15 cycles; its code is 3 bytes"
$BIN/ln45 -prg -t 2000 -o "$TMP/xy.prg" "$TMP/x.o45" "$TMP/y.o45" > /dev/null 2> "$TMP/xy2.err"
hasnt "ln45: no notes without -Rbudget" "$TMP/xy2.err" "note: __budget"
xasm 23 6 14 > "$TMP/x2.s45"
$BIN/ca45 -c "$TMP/x2.s45" -o "$TMP/x2.o45" > /dev/null 2> "$TMP/x2.err"
if $BIN/ln45 -prg -t 2000 -o "$TMP/xy.prg" "$TMP/x2.o45" "$TMP/y.o45" > /dev/null 2> "$TMP/xy3.err"; then bad "ln45: budgets exceeded fail"
else ok "ln45: budgets exceeded fail"; fi
has "ln45: cycles over" "$TMP/xy3.err" "x.c:10:1: error: __budget(cycles = 23, bytes = 6): the longest path takes 24 cycles, 1 over"
has "ln45: bytes over" "$TMP/xy3.err" "x.c:10:1: error: __budget(cycles = 23, bytes = 6): its code is 7 bytes, 1 over"
has "ln45: a block's cycles over" "$TMP/xy3.err" "x.c:20:5: error: __budget(cycles = 14): the longest path takes 15 cycles, 1 over"

# C: a call into another file, and into code there that loops
cat > "$TMP/e.c" <<'EOF'
unsigned char a;
void spin(void);
unsigned char get(void);
__budget(cycles = 200) void fine(void) { a = get(); }
__budget(cycles = 200) void looped(void) {
    spin();
}
int main(void) { fine(); looped(); return 0; }
EOF
cat > "$TMP/f.c" <<'EOF'
unsigned char t[8];
unsigned char get(void) { return t[3]; }
void spin(void) { for (unsigned char i = 0; i < t[0]; i++) t[i] = i; }
EOF
for opt in "" "-O2" "-ffunction-sections" "-flto"; do
    $BIN/cc45 -c $opt -Rbudget "$TMP/e.c" -o "$TMP/e.o45" 2> "$TMP/e.err" || { bad "cc45 -c $opt: budgets left to ln45 compile"; cat "$TMP/e.err"; continue; }
    hasnt "cc45 -c $opt: nothing reported before the link" "$TMP/e.err" "__budget"
    $BIN/cc45 -c $opt "$TMP/f.c" -o "$TMP/f.o45"
    gc=""; [ "$opt" = "-ffunction-sections" ] && gc="--gc-inputs"
    if $BIN/ln45 -basic $gc -Rbudget -o "$TMP/ef.prg" "$TMP/e.o45" "$TMP/f.o45" lib/build/c45.lib > /dev/null 2> "$TMP/ef.err"
    then bad "ln45 $opt: a loop in the code called fails"; else ok "ln45 $opt: a loop in the code called fails"; fi
    has "ln45 $opt: a call into another file" "$TMP/ef.err" "e.c:4:1: note: __budget(cycles = 200): the longest path takes"
    has "ln45 $opt: the loop, in the routine called, and the call" "$TMP/ef.err" \
        "e.c:5:1: error: __budget(cycles = 200): a loop whose number of iterations is not known (cc45 knows it for a loop whose variable has a constant start, end and step; in assembly: .loopbound N) (in '_spin', called on line 6)"
done

# C: a call through the thunk ln45 makes (stack_call -> zp_call): its code followed too
$BIN/cc45 -c -fno-lto -fno-zpcall -O2 "$TMP/e.c" -o "$TMP/e.o45"
$BIN/cc45 -c -fno-lto -O2 "$TMP/f.c" -o "$TMP/f.o45"
$BIN/ln45 -basic -Rbudget -o "$TMP/ef.prg" "$TMP/e.o45" "$TMP/f.o45" lib/build/c45.lib > /dev/null 2> "$TMP/th.err"
has "ln45: a call through a convention thunk" "$TMP/th.err" "e.c:4:1: note: __budget(cycles = 200): the longest path takes"

# C: a call into the library, in a program cc45 links
cat > "$TMP/g.c" <<'EOF'
unsigned int a, b, c;
__budget(cycles = 2000) void mul(void) { c = a * b; }
__budget(cycles = 5) void mulover(void) { c = a * b; }
int main(void) { mul(); mulover(); return 0; }
EOF
if $BIN/cc45 -Rbudget "$TMP/g.c" -o "$TMP/g.prg" 2> "$TMP/g.err"; then bad "cc45: a library call over its budget fails"
else ok "cc45: a library call over its budget fails"; fi
has "cc45: a library call's time counted" "$TMP/g.err" "g.c:2:1: note: __budget(cycles = 2000): the longest path takes"
has "cc45: a library call's time over" "$TMP/g.err" "g.c:3:1: error: __budget(cycles = 5): the longest path takes"

# --- loops -----------------------------------------------------------------
# ca45, by hand: ldy #0 2, bra 4; then tya 1, cmp # 2, bcc 2 (taken 4), sta
# abs,y 4 (the way round, 12 with bcc taken, iny 1), rts 5: the test runs 11
# times, 10 ways round: 6 + 10 * 12 + (1 + 2 + 2 + 5) = 136
lasm() {
    cat <<EOF
    proc _f
    .budget 0, $1, 0, 0, 10, 1, "t.c"
    ldy #0
    bra cond
body:
    sta \$1000,y
    iny
cond:
$2
    tya
    cmp #10
    bcc body
    rts
$3
    endproc
EOF
}
lasm 136 "    .loopbound 11" "" > "$TMP/l1.s45"
lasm 136 "" "    .loopbound 11, cond" > "$TMP/l2.s45"
lasm 135 "    .loopbound 11" "" > "$TMP/l3.s45"
lasm 136 "" "" > "$TMP/l4.s45"
lasm 136 "    .loopbound 0" "" > "$TMP/l5.s45"
for f in l1 l2; do
    $BIN/ca45 -c -Rbudget "$TMP/$f.s45" -o "$TMP/$f.o45" > /dev/null 2> "$TMP/$f.err" || bad "ca45: a loop with .loopbound ($f)"
    has "ca45: a loop's time, its bound $([ $f = l1 ] && echo before it || echo with its label)" "$TMP/$f.err" \
        "t.c:10:1: note: __budget(cycles = 136): the longest path takes 136 cycles; its code is 14 bytes"
done
$BIN/ca45 -c "$TMP/l3.s45" -o "$TMP/l3.o45" > /dev/null 2> "$TMP/l3.err"
has "ca45: a loop over its budget" "$TMP/l3.err" "t.c:10:1: error: __budget(cycles = 135): the longest path takes 136 cycles, 1 over"
$BIN/ca45 -c "$TMP/l4.s45" -o "$TMP/l4.o45" > /dev/null 2> "$TMP/l4.err"
has "ca45: a loop with no bound" "$TMP/l4.err" "t.c:10:1: error: __budget(cycles = 136): a loop whose number of iterations is not known"
$BIN/ca45 -c "$TMP/l5.s45" -o "$TMP/l5.o45" > /dev/null 2> "$TMP/l5.err"
has "ca45: .loopbound 0" "$TMP/l5.err" "error: .loopbound takes a number of times, 1 or more"
# nested: ldx #0 2; outer test cpx # 2, bcs 2/4; ldy #0 2; inner test cpy #
# 2, bcs 2/4, iny 1, bra 4 (9 a way round); out of it 6, then inx 1, bra 4.
# The inner loop: 4 * 9 + 6 + 5 = 47; the outer's way round 6 + 47 = 53;
# out of it 2 + 4 + rts 5 = 11: 2 + 3 * 53 + 11 = 172
cat > "$TMP/l6.s45" <<'EOF'
    proc _n
    .budget 0, 172, 0, 0, 30, 1, "t.c"
    ldx #0
outer:
    cpx #3
    bcs done
    ldy #0
inner:
    cpy #4
    bcs next
    iny
    bra inner
next:
    inx
    bra outer
done:
    rts
    .loopbound 4, outer
    .loopbound 5, inner
    endproc
EOF
cat > "$TMP/l7.s45" <<'EOF'
    proc _irr
    .budget 0, 500, 0, 0, 40, 1, "t.c"
    lda $10
    beq mid
top:
    dex
mid:
    dey
    bne top
    rts
    .loopbound 5, top
    endproc
EOF
$BIN/ca45 -c -Rbudget "$TMP/l6.s45" -o "$TMP/l6.o45" > /dev/null 2> "$TMP/l6.err"
has "ca45: nested loops" "$TMP/l6.err" "t.c:30:1: note: __budget(cycles = 172): the longest path takes 172 cycles"
$BIN/ca45 -c "$TMP/l7.s45" -o "$TMP/l7.o45" > /dev/null 2> "$TMP/l6.err"
has "ca45: a loop entered in its middle" "$TMP/l6.err" \
    "t.c:40:1: error: __budget(cycles = 500): a loop entered other than at its first instruction: its time is not known"

# C: cc45 bounds counted for loops (nested, with a break), at each level; a
# while loop has no bound; an interrupt handler's own loops (the math
# unit's registers saved and restored) are bounded
cat > "$TMP/n.c" <<'EOF'
unsigned char grid[8][10], hits, k;
void (*vec)(void);
__budget(cycles = 30000) void scan(void) {
    unsigned char r, c;
    for (r = 0; r < 8; r++) {
        for (c = 0; c < 10; c++) {
            if (grid[r][c] == 0xFF) break;
            if (grid[r][c]) hits++;
        }
    }
}
__interrupt __budget(cycles = 500) void isr(void) { k++; }
int main(void) { vec = isr; scan(); return hits; }
EOF
cat > "$TMP/m.c" <<'EOF'
unsigned char grid[10], hits;
__budget(cycles = 1000) void many(void) {
    unsigned int i;
    for (i = 0; i < 300; i++) hits += 2;
}
__budget(cycles = 1000) void waiting(void) {
    unsigned char i = 8;
    while (i--) grid[i] = 0;
}
int main(void) { many(); waiting(); return hits; }
EOF
for opts in "-O0" "" "-Os" "-O3" "-fno-lto" "-fno-zpcall" "-ffunction-sections"; do
    $BIN/cc45 $opts -Rbudget "$TMP/n.c" -o "$TMP/n.prg" 2> "$TMP/n.err" || bad "cc45 $opts: loops within budget build"
    has "cc45 $opts: nested for loops with a break" "$TMP/n.err" "n.c:3:1: note: __budget(cycles = 30000): the longest path takes"
    has "cc45 $opts: an interrupt handler's loops" "$TMP/n.err" "n.c:12:13: note: __budget(cycles = 500): the longest path takes"
    $BIN/cc45 $opts -Rbudget "$TMP/m.c" -o "$TMP/m.prg" 2> "$TMP/m.err" && bad "cc45 $opts: loops over budget fail"
    has "cc45 $opts: 300 iterations over" "$TMP/m.err" "m.c:2:1: error: __budget(cycles = 1000): the longest path takes"
    hasnt "cc45 $opts: a while (i--) loop counted" "$TMP/m.err" "m.c:6:1: error"
done
# (the inner loop's way round is the longest, the break its way out; its
# test tya / cmp #10 a cpy #10, #776; the outer loop counted down, its row
# pointer stepped too, #1345)
$BIN/cc45 -O2 -fno-lto -c -Rbudget "$TMP/n.c" -o "$TMP/n.o45" 2> "$TMP/n.err"
has "cc45 -O2 -fno-lto: the loops' cycles" "$TMP/n.err" \
    "n.c:3:1: note: __budget(cycles = 30000): the longest path takes 2562 cycles; its code is 48 bytes (line 7: 986, line 8: 800, line 6: 736, line 5: 40)"

# a for loop that declares its variable (its start a constant truncated):
# ldy 2, bra 4; the condition runs 5 times: 4 ways round (tya 1, cmp 2,
# bcc 4, sta abs,y 4, iny 1: 12) and the way out (tya, cmp, bcc 2, rts 5:
# 10): 6 + 48 + 10 = 64
printf 'unsigned char tab[8];\n__budget(cycles = 500) void lp(void) { for (unsigned char i = 0; i < 4; i++) tab[i] = i; }\n' > "$TMP/lc.c"
$BIN/cc45 -O2 -fno-lto -c -Rbudget "$TMP/lc.c" -o "$TMP/lc.o45" 2> "$TMP/lc.err"
has "cc45: for (unsigned char i = 0; ...) counted" "$TMP/lc.err" \
    "lc.c:2:1: note: __budget(cycles = 500): the longest path takes 53 cycles; its code is 12 bytes"

# while and do loops that step their variable themselves: counted
cat > "$TMP/wl.c" <<'EOF'
unsigned char a[20];
__budget(cycles = 5000) void w1(void) { unsigned char i = 0; while (i < 10) { a[i] = 1; i++; } }
__budget(cycles = 5000) void w2(void) { unsigned char n = 10; while (n--) { a[n] = 2; } }
__budget(cycles = 5000) void w3(void) { int i = 0; do { a[i] = 3; i++; } while (i < 10); }
__budget(cycles = 5000) void w4(void) { unsigned char i = 0; do { a[i] = 4; } while (++i < 10); }
__budget(cycles = 5000) void w5(void) { unsigned char i = 0; while (i != 10) { if (a[i]) { i += 2; continue; } i += 2; } }
__budget(cycles = 5000) void w6(void) { int i = 0, j; while (i < 5) { j = 0; while (j < 3) { a[j] = i; j++; } i++; } }
__budget(cycles = 5000) void w7(void) { unsigned char i = 0; while (1) { a[i] = 1; if (++i == 7) break; } }
int main(void) { w1(); w2(); w3(); w4(); w5(); w6(); w7(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-ffunction-sections" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/wl.c" -o "$TMP/wl.prg" 2> "$TMP/wl.err"; then ok "cc45 $opt: while / do loops counted"
    else bad "cc45 $opt: while / do loops counted"; sed 's/^/    /' "$TMP/wl.err" | grep error | head -5; fi
    n=$(grep -c "wl.c:[2-8]:1: note: __budget(cycles = 5000): the longest path takes" "$TMP/wl.err")
    [ "$n" = 7 ] && ok "cc45 $opt: each while / do loop's budget met" || bad "cc45 $opt: each while / do loop's budget met ($n of 7)"
done
# while (n--), n = 10: the first test known to pass, the loop entered at its
# body (#1379): ldy 2; 10 ways round (dey 1, lda # 2, sta abs,y 4, tya 1,
# bne 4: 12), the last bne not taken (2) and rts 5: 2 + 118 + 5 = 125
$BIN/cc45 -O2 -fno-lto -c -Rbudget "$TMP/wl.c" -o "$TMP/wl.o45" 2> "$TMP/wl.err"
has "cc45: while (n--) counted" "$TMP/wl.err" \
    "wl.c:3:1: note: __budget(cycles = 5000): the longest path takes 125 cycles; its code is 12 bytes"
# not counted: steps that differ by the way round tested by != (a larger
# step can jump past it; by < they are counted, below), a step in a loop
# inside that can add nothing (a break before it), a start in a parameter
cat > "$TMP/wn.c" <<'EOF'
unsigned char a[20];
__budget(cycles = 5000) void u1(void) { unsigned char i = 0; while (i != 10) { if (a[i]) i += 2; else i++; } }
__budget(cycles = 5000) void u2(void) { unsigned char i = 0, j; while (i < 10) { for (j = 0; j < 2; j++) { if (a[j]) break; i++; } } }
__budget(cycles = 5000) void u3(unsigned char n) { while (n--) a[n] = 0; }
int main(void) { u1(); u2(); u3(3); return 0; }
EOF
$BIN/cc45 -Rbudget "$TMP/wn.c" -o "$TMP/wn.prg" 2> "$TMP/wn.err"
for l in 2 3 4; do
    has "cc45: a while loop not counted (line $l)" "$TMP/wn.err" "wn.c:$l:1: error: __budget(cycles = 5000): a loop whose number of iterations is not known"
done

# loops past the sign bit of an unsigned variable (#1165): counted, their
# values 0 to 2^bits - 1 (.loopbound: the test runs iterations + 1 times, a
# do loop's body its passes); still not counted when the variable wraps
cat > "$TMP/us.c" <<'EOF'
volatile unsigned char sink;
__budget(cycles = 20000) void v1(void) { for (unsigned char i = 0; i < 200; i++) sink = i; }
__budget(cycles = 20000) void v2(void) { for (unsigned int j = 0; j < 40000u; j += 1000) sink = 1; }
__budget(cycles = 20000) void v3(void) { for (unsigned char i = 250; i > 130; i--) sink = i; }
__budget(cycles = 20000) void v4(void) { unsigned char i = 0; while (i < 200) { sink = i; i++; } }
__budget(cycles = 20000) void v5(void) { unsigned char i = 0; do { sink = i; } while (++i != 220); }
__budget(cycles = 20000, exact) void v6(void) { for (unsigned char i = 0; i < 200; i++) sink = i; }
int main(void) { v1(); v2(); v3(); v4(); v5(); v6(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/us.c" -o "$TMP/us.prg" 2> "$TMP/us.err"; then ok "cc45 $opt: loops past the sign bit counted"
    else bad "cc45 $opt: loops past the sign bit counted"; sed 's/^/    /' "$TMP/us.err" | grep error | head -5; fi
    n=$(grep -c "us.c:[2-7]:1: note: __budget(cycles = 20000" "$TMP/us.err")
    [ "$n" = 6 ] && ok "cc45 $opt: each loop's budget met" || bad "cc45 $opt: each loop's budget met ($n of 6)"
done
$BIN/cc45 -O2 -fno-lto -S "$TMP/us.c" -o "$TMP/us.s45" 2> /dev/null
# (v2's j only counts: a do-while counted down to 0, its body the header,
# 40 passes, #1251)
for lb in '.loopbound 200, exact, "@for_body' '.loopbound 40, exact, "@for_body' '.loopbound 120, exact' \
          '.loopbound 200, exact, "@while_body' '.loopbound 220, exact, "@do_body'; do
    has "cc45: $lb" "$TMP/us.s45" "$lb"
done
has "cc45 exact: a loop to 200 padded" "$TMP/us.err" "us.c:7:1: note: __budget(cycles = 20000, exact): every path takes 20000 cycles"
# a countdown loop by i > n inside exact: one branch out (#1168)
cat > "$TMP/gt.c" <<'EOF'
unsigned char seen[256];
__budget(cycles = 12000, exact) void dn(void) { for (unsigned char i = 120; i > 10; i--) seen[i] = 2; }
__budget(cycles = 12000, exact) void up(void) { for (unsigned char i = 0; i <= 100; i++) seen[i] = 3; }
int main(void) { dn(); up(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/gt.c" -o "$TMP/gt.prg" 2> "$TMP/gt.err"; then ok "cc45 $opt exact: loops by i > n and i <= n"
    else bad "cc45 $opt exact: loops by i > n and i <= n"; sed 's/^/    /' "$TMP/gt.err" | grep error | head -3; fi
    n=$(grep -c "gt.c:[23]:1: note: __budget(cycles = 12000, exact): every path takes 12000 cycles" "$TMP/gt.err")
    [ "$n" = 2 ] && ok "cc45 $opt exact: each padded" || bad "cc45 $opt exact: each padded ($n of 2)"
done
# wrapping round before the end, a bound past the type, a step the wrong way,
# a signed char past its sign bit: not counted
cat > "$TMP/uw.c" <<'EOF'
volatile unsigned char sink;
__budget(cycles = 60000) void x1(void) { for (unsigned char i = 0; i != 255; i += 2) sink = i; }
__budget(cycles = 60000) void x2(void) { for (unsigned char i = 0; i <= 255; i++) sink = i; }
__budget(cycles = 60000) void x3(void) { unsigned char i = 0; while (i < 300) { sink = i; i++; } }
__budget(cycles = 60000) void x4(void) { for (unsigned char i = 10; i < 200; i--) sink = i; }
__budget(cycles = 60000) void x5(void) { for (signed char i = 0; i < 200; i++) sink = i; }
int main(void) { x1(); x2(); x3(); x4(); x5(); return 0; }
EOF
$BIN/cc45 -Rbudget "$TMP/uw.c" -o "$TMP/uw.prg" 2> "$TMP/uw.err"
for l in 2 3 4 5 6; do
    has "cc45: a loop that wraps not counted (line $l)" "$TMP/uw.err" "uw.c:$l:1: error: __budget(cycles = 60000): a loop whose number of iterations is not known"
done

# ln45 --gc-inputs compacts an object: its budgets' offsets move with the code
$BIN/cc45 -c -ffunction-sections -Rbudget "$TMP/n.c" -o "$TMP/n.o45" 2> /dev/null
$BIN/ln45 -basic -Rbudget -o "$TMP/n.prg" "$TMP/n.o45" lib/build/c45.lib > /dev/null 2> "$TMP/n1.err"
$BIN/ln45 -basic --gc-inputs -Rbudget -o "$TMP/n.prg" "$TMP/n.o45" lib/build/c45.lib > /dev/null 2> "$TMP/n2.err"
a=$(grep -o "n.c:12:13: note: .*" "$TMP/n1.err"); b=$(grep -o "n.c:12:13: note: .*" "$TMP/n2.err")
[ -n "$a" ] && [ "$a" = "$b" ] && ok "ln45 --gc-inputs: a budget where its code moved" || bad "ln45 --gc-inputs: a budget where its code moved ('$a' / '$b')"

# a loop in another file (no budget there: its bounds are in its object)
cat > "$TMP/p.c" <<'EOF'
unsigned char tbl[32];
void clear(void) { unsigned char i; for (i = 0; i < 32; i++) tbl[i] = 0; }
void fill(unsigned char n) { unsigned char i; for (i = 0; i < n; i++) tbl[i] = 1; }
EOF
cat > "$TMP/q.c" <<'EOF'
void clear(void);
void fill(unsigned char n);
__budget(cycles = 2000) void ok(void) { clear(); }
__budget(cycles = 2000) void bad(void) { fill(5); }
int main(void) { ok(); bad(); return 0; }
EOF
for opt in "-O0" "" "-fno-lto" "-ffunction-sections"; do
    $BIN/cc45 -c $opt -Rbudget "$TMP/q.c" -o "$TMP/q.o45" 2> /dev/null
    $BIN/cc45 -c $opt "$TMP/p.c" -o "$TMP/p.o45"
    gc=""; [ "$opt" = "-ffunction-sections" ] && gc="--gc-inputs"
    $BIN/ln45 -basic $gc -Rbudget -o "$TMP/pq.prg" "$TMP/q.o45" "$TMP/p.o45" lib/build/c45.lib > /dev/null 2> "$TMP/pq.err"
    has "ln45 $opt: a bounded loop in another file" "$TMP/pq.err" "q.c:3:1: note: __budget(cycles = 2000): the longest path takes"
    has "ln45 $opt: a loop bounded by a parameter" "$TMP/pq.err" \
        "q.c:4:1: error: __budget(cycles = 2000): a loop whose number of iterations is not known (cc45 knows it for a loop whose variable has a constant start, end and step; in assembly: .loopbound N) (in '_fill', called on line 4)"
done

# --- exact: padded to the limits -------------------------------------------
# the bytes of a routine's code, as one hex string
hexof() { $BIN/objdump45 -d "$1" | awk -F'\t' -v f="<$2>:" '$0 ~ f {on=1; next} /^$/ {on=0} on && /^    [0-9a-f]+:/ {gsub(/ /, "", $2); printf "%s", $2}'; }
# _z: lda zp 4, bne 2/4; not taken: lda (zp),z 7, rts 5 (the bra to it made
# an rts): 18; taken: lda abs 5, sta abs 4, inc 1, rts 5: 19 + 4 = 23. The
# not-taken way 5 short: a NOP and a bra *+2 (no NOP right before (zp),z,
# which would make it [zp],z), then 7 NOPs at the start: 30.
# _y: taken 4 + inc 1 + rts 5 = 10, not taken 2 + 7 + 1 + 5 = 15: the
# taken way 5 short: the bne turned round (beq) over 5 NOPs and a bra.
# _x: the not-taken way 1 short: the NOP after the (zp),z instruction.
# _m's blocks: sta abs (4 cycles, 3 bytes) padded to 11 cycles in 5 bytes
# (php plp), 10 in 12 (2 NOPs, a bra over 5 bytes of filler), 12 in 7 (two
# bra *+2)
cat > "$TMP/e.s45" <<'EOF'
    .code
    proc _z
    .global _z
    .budget 0, 30, 0, 1, 3, 1, "e.c"
    lda $10
    bne @t
    lda ($20),z
    bra @j
@t: lda $1000
    sta $1001
    inc a
@j: rts
    endproc
    proc _y
    .global _y
    .budget 0, 30, 0, 1, 4, 1, "e.c"
    lda $10
    bne @t
    lda ($20),z
@t: inc a
    rts
    endproc
    proc _x
    .global _x
    .budget 0, 30, 0, 1, 5, 1, "e.c"
    lda $10
    bne @t
    lda ($20),z
    bra @j
@t: lda $1000
    inc a
@j: rts
    endproc
    proc _m
    .global _m
    lda #0
    .budget 1, 11, 5, 1, 7, 5, "e.c"
    sta $1000
    .endbudget 1
    .budget 2, 10, 12, 1, 8, 5, "e.c"
    sta $1001
    .endbudget 2
    .budget 3, 12, 7, 1, 9, 5, "e.c"
    sta $1002
    .endbudget 3
    rts
    endproc
EOF
if $BIN/ca45 -c -Rbudget "$TMP/e.s45" -o "$TMP/e.o45" > /dev/null 2> "$TMP/e.err"; then ok "ca45: exact budgets padded"
else bad "ca45: exact budgets padded"; cat "$TMP/e.err"; fi
has "ca45 exact: a function's paths" "$TMP/e.err" "e.c:3:1: note: __budget(cycles = 30, exact): every path takes 30 cycles; its code is 25 bytes"
has "ca45 exact: a branch turned round" "$TMP/e.err" "e.c:4:1: note: __budget(cycles = 30, exact): every path takes 30 cycles"
has "ca45 exact: a NOP after (zp),z" "$TMP/e.err" "e.c:5:1: note: __budget(cycles = 30, exact): every path takes 30 cycles"
has "ca45 exact: more cycles than bytes" "$TMP/e.err" "e.c:7:5: note: __budget(cycles = 11, bytes = 5, exact): every path takes 11 cycles; its code is 5 bytes"
has "ca45 exact: more bytes than cycles" "$TMP/e.err" "e.c:8:5: note: __budget(cycles = 10, bytes = 12, exact): every path takes 10 cycles; its code is 12 bytes"
has "ca45 exact: bra *+2" "$TMP/e.err" "e.c:9:5: note: __budget(cycles = 12, bytes = 7, exact): every path takes 12 cycles; its code is 7 bytes"
z=$(hexof "$TMP/e.o45" _z); y=$(hexof "$TMP/e.o45" _y); x=$(hexof "$TMP/e.o45" _x); m=$(hexof "$TMP/e.o45" _m)
[ "$z" = "eaeaeaeaeaeaeaa510d006ea8000b22060ad00108d01101a60" ] && ok "ca45 exact: _z's code" || bad "ca45 exact: _z's code ($z)"
[[ "$y" == *a510f007eaeaeaeaea8002b2201a60 ]] && ok "ca45 exact: _y's branch turned round" || bad "ca45 exact: _y's branch turned round ($y)"
[[ "$x" == *a510d004b220ea60ad00101a60 ]] && ok "ca45 exact: _x's NOP after (zp),z" || bad "ca45 exact: _x's NOP after (zp),z ($x)"
[ "$m" = "a90008288d0010eaea8005eaeaeaeaea8d011080008000""8d021060" ] && ok "ca45 exact: _m's blocks" || bad "ca45 exact: _m's blocks ($m)"
# the limits not reachable
sed 's/\.budget 0, 30, 0, 1, 3, 1/.budget 0, 20, 0, 1, 3, 1/; s/\.budget 2, 10, 12, 1, 8, 5/.budget 2, 6, 12, 1, 8, 5/' "$TMP/e.s45" > "$TMP/e2.s45"
$BIN/ca45 -c "$TMP/e2.s45" -o "$TMP/e2.o45" > /dev/null 2> "$TMP/e2.err" && bad "ca45 exact: limits not reachable fail" || ok "ca45 exact: limits not reachable fail"
has "ca45 exact: the paths over" "$TMP/e2.err" "e.c:3:1: error: __budget(cycles = 20, exact): the longest path takes 23 cycles, 3 over"
has "ca45 exact: bytes in too few cycles" "$TMP/e2.err" \
    "e.c:8:5: error: __budget(cycles = 6, bytes = 12, exact): the code cannot be padded to its limits: 9 more bytes in only 2 more cycles"

# a loop in exact (.loopbound N, exact: its header runs exactly N times).
# _l: ldx # 2; the header (cpx #3) runs 4 times: 3 ways round, cpx 2, beq 2,
# lda abs,x 5, then bne taken 4 / inc abs 7 after it not taken 2, inx 1,
# bra 4: 18 / 23. The taken way 5 short: the bne turned round (beq) over 5
# NOPs and a bra: 25 both ways. The way out: cpx 2, beq 4, rts 5: 11. 2 +
# 75 + 11 = 88, 12 NOPs at the start: 100
cat > "$TMP/l.s45" <<'EOF'
    .code
    proc _l
    .global _l
    .budget 0, 100, 0, 1, 3, 1, "l.c"
    ldx #0
    .loopbound 4, exact
@c: cpx #3
    beq @o
    lda $1000,x
    bne @n
    inc $1004
@n: inx
    bra @c
@o: rts
    endproc
EOF
if $BIN/ca45 -c -Rbudget "$TMP/l.s45" -o "$TMP/l.o45" > /dev/null 2> "$TMP/l.err"; then ok "ca45: a loop in exact padded"
else bad "ca45: a loop in exact padded"; cat "$TMP/l.err"; fi
has "ca45 exact: a loop's ways round evened" "$TMP/l.err" "l.c:3:1: note: __budget(cycles = 100, exact): every path takes 100 cycles; its code is 37 bytes"
l=$(hexof "$TMP/l.o45" _l)
[ "$l" = "eaeaeaeaeaeaeaeaeaeaeaea""a200e003f012bd0010f007eaeaeaeaea8003ee0410e880ea60" ] && ok "ca45 exact: _l's code" || bad "ca45 exact: _l's code ($l)"
# a bound that is not exact; a loop with a second way out
sed 's/\.loopbound 4, exact/.loopbound 4/' "$TMP/l.s45" > "$TMP/l2.s45"
sed 's/^@n: inx/@n: bmi @o\n    inx/' "$TMP/l.s45" > "$TMP/l3.s45"
$BIN/ca45 -c "$TMP/l2.s45" -o "$TMP/l2.o45" > /dev/null 2> "$TMP/l2.err"
has "ca45 exact: a loop's bound, not its number of times" "$TMP/l2.err" \
    "l.c:3:1: error: __budget(cycles = 100, exact): a loop that can end early or whose step differs between passes: exact counts a loop whose only way out is its test and whose step is the same each time (in assembly: .loopbound N, exact)"
$BIN/ca45 -c "$TMP/l3.s45" -o "$TMP/l3.o45" > /dev/null 2> "$TMP/l3.err"
has "ca45 exact: a loop with two ways out" "$TMP/l3.err" \
    "l.c:3:1: error: __budget(cycles = 100, exact): a loop with another way out than its test: exact cannot count it"

# delay loops (19 cycles or more: php phx ldx #n, dex bne *-1, plx plp:
# 14 + 5n cycles in 9 bytes, the rest NOPs before it).
# _d: lda zp 4, rts 5: 191 to go: 2 NOPs and n = 35 (14 + 175 = 189).
# _e: the taken way (beq to the rts) the shorter by far (ca45's optimizer
# makes the eight lda a routine called twice first): the beq turned round
# (bne) over 4 NOPs and n = 8 (54 cycles) before the bra to the rts; then 3
# NOPs and n = 2 (24) at the start.
# _m's blocks: sta abs (4 cycles, 3 bytes) padded to 300 cycles in 14
# bytes (2 NOPs, n = 56: 14 + 280 = 294) and to 303 in 12 (n = 57)
cat > "$TMP/d.s45" <<'EOF'
    .code
    proc _d
    .global _d
    .budget 0, 200, 0, 1, 3, 1, "d.c"
    lda $10
    rts
    endproc
    proc _e
    .global _e
    .budget 0, 100, 0, 1, 4, 1, "d.c"
    lda $10
    beq @t
    lda $1000
    lda $1000
    lda $1000
    lda $1000
    lda $1000
    lda $1000
    lda $1000
    lda $1000
@t: rts
    endproc
    proc _m
    .global _m
    .budget 1, 300, 14, 1, 7, 5, "d.c"
    sta $1000
    .endbudget 1
    .budget 2, 303, 12, 1, 8, 5, "d.c"
    sta $1001
    .endbudget 2
    rts
    endproc
EOF
if $BIN/ca45 -c -Rbudget "$TMP/d.s45" -o "$TMP/d.o45" > /dev/null 2> "$TMP/d.err"; then ok "ca45: exact with delay loops"
else bad "ca45: exact with delay loops"; cat "$TMP/d.err"; fi
has "ca45 exact: a delay loop at the start" "$TMP/d.err" "d.c:3:1: note: __budget(cycles = 200, exact): every path takes 200 cycles; its code is 14 bytes"
has "ca45 exact: a delay loop on a way turned round" "$TMP/d.err" "d.c:4:1: note: __budget(cycles = 100, exact): every path takes 100 cycles"
has "ca45 exact: a delay loop in a mix" "$TMP/d.err" "d.c:7:5: note: __budget(cycles = 300, bytes = 14, exact): every path takes 300 cycles; its code is 14 bytes"
has "ca45 exact: a delay loop alone" "$TMP/d.err" "d.c:8:5: note: __budget(cycles = 303, bytes = 12, exact): every path takes 303 cycles; its code is 12 bytes"
d=$(hexof "$TMP/d.o45" _d); e=$(hexof "$TMP/d.o45" _e); m=$(hexof "$TMP/d.o45" _m)
[ "$d" = "eaea08daa223cad0fdfa28a51060" ] && ok "ca45 exact: _d's delay loop" || bad "ca45 exact: _d's delay loop ($d)"
[[ "$e" == eaeaea08daa202cad0fdfa28a510d00feaeaeaea08daa208cad0fdfa288006* ]] && ok "ca45 exact: _e's way turned round" || bad "ca45 exact: _e's way turned round ($e)"
[ "$m" = "eaea08daa238cad0fdfa288d001008daa239cad0fdfa288d011060" ] && ok "ca45 exact: _m's delay loops" || bad "ca45 exact: _m's delay loops ($m)"
# a gap over one loop's 1294 cycles: two loops, the cycles shared
printf '    .code\n    proc _g\n    .global _g\n    .budget 0, 3009, 0, 1, 3, 1, "g.c"\n    rts\n    endproc\n' > "$TMP/g.s45"
$BIN/ca45 -c -Rbudget "$TMP/g.s45" -o "$TMP/g.o45" > /dev/null 2> "$TMP/g.err"
has "ca45 exact: delay loops for a long gap" "$TMP/g.err" "g.c:3:1: note: __budget(cycles = 3009, exact): every path takes 3009 cycles; its code is 35 bytes"

# cc45: loops in exact (for, while, do, nested, a block, a call to a loop)
cat > "$TMP/xl.c" <<'EOF'
unsigned char a, b, tab[8];
__attribute__((noinline)) void clr(void) { for (unsigned char i = 0; i < 8; i++) tab[i] = 0; }
__budget(cycles = 500, exact) void lp(void) { for (unsigned char i = 0; i < 4; i++) tab[i] = i; }
__budget(cycles = 300, exact) void lq(void) { for (unsigned char i = 0; i < 4; i++) { if (tab[i]) a++; } }
__budget(cycles = 400, exact) void lw(void) { unsigned char n = 5; while (n--) { if (tab[n] & 1) b = n; else a = n; } }
__budget(cycles = 900, exact) void nest(void) { for (unsigned char i = 0; i < 3; i++) for (unsigned char j = 0; j < 4; j++) { if (tab[j] > i) a++; } }
__budget(cycles = 300, exact) void dw(void) { unsigned char i = 0; do { if (tab[i]) b++; } while (++i < 6); }
__budget(cycles = 300, exact) void cl(void) { clr(); if (a) b = 1; }
void blk(void) { a = 1; __budget(cycles = 200, exact) { for (unsigned char i = 0; i < 3; i++) if (tab[i]) b++; } a = 2; }
int main(void) { lp(); lq(); lw(); nest(); dw(); cl(); blk(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-ffunction-sections" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/xl.c" -o "$TMP/xl.prg" 2> "$TMP/xl.err"; then ok "cc45 $opt: loops in exact budgets"
    else bad "cc45 $opt: loops in exact budgets"; sed 's/^/    /' "$TMP/xl.err" | grep error | head -5; fi
    n=$(grep -c "xl.c:[0-9]*:[0-9]*: note: __budget(cycles = [0-9]*, exact): every path takes" "$TMP/xl.err")
    [ "$n" = 7 ] && ok "cc45 $opt: each loop's exact budget met" || bad "cc45 $opt: each loop's exact budget met ($n of 7)"
done
# lq at -O2 -fno-lto: 203 cycles at the start (4 NOPs, a delay loop of n =
# 37: 14 + 185), ldy # 2; rotated, its first test known to pass (#1272):
# 4 ways round (lda abs,y 5, the if evened to 11, iny 1, cpy # 2, bcc 4:
# 23), the last bcc not taken (2 less), rts 5: 203 + 2 + 90 + 5 = 300
$BIN/cc45 -O2 -fno-lto -c -Rbudget "$TMP/xl.c" -o "$TMP/xl.o45" 2> "$TMP/xl.err"
q=$(hexof "$TMP/xl.o45" _lq)
[ "$q" = "eaeaeaea08daa225cad0fdfa28a000b90200d007eaeaeaeaea8003ee0000c8c00490ec60" ] &&
    ok "cc45 exact: lq's loop padded" || bad "cc45 exact: lq's loop padded ($q)"

# cc45: the padding at each level (the code run: test_xemu.sh's
# test_budget_exact_xemu.c). With LTO, ln45 checks it: the filler after a
# return reaches it in the object (OPT_BUDGET's 'P' records)
cat > "$TMP/x.c" <<'EOF'
unsigned char v, w, t[4];
__budget(cycles = 60, exact) void ifelse(void) {
    if (v) w = 1;
    else { w = 2; t[0] = 3; }
}
__budget(cycles = 90, exact) void taken(void) {
    if (v == 7) { w = 3; t[0] = 2; t[1] = 3; t[2] = 4; }
}
__budget(cycles = 70, bytes = 100, exact) void sw(void) {
    switch (v) { case 1: w = 5; break; case 2: w = 9; t[3] = 1; break; default: w = 4; break; }
}
__budget(bytes = 32, exact) void slot(void) { w = v; }
void block(void) {
    __budget(cycles = 40, exact) {
        if (v & 1) w++;
    }
    w++;
}
int main(void) { ifelse(); taken(); sw(); slot(); block(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-ffunction-sections" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/x.c" -o "$TMP/x.prg" 2> "$TMP/x.err"; then ok "cc45 $opt: exact budgets met"
    else bad "cc45 $opt: exact budgets met"; sed 's/^/    /' "$TMP/x.err" | head; fi
    has "cc45 $opt: if / else" "$TMP/x.err" "x.c:2:1: note: __budget(cycles = 60, exact): every path takes 60 cycles"
    has "cc45 $opt: the taken way the shorter" "$TMP/x.err" "x.c:6:1: note: __budget(cycles = 90, exact): every path takes 90 cycles"
    has "cc45 $opt: switch, both limits" "$TMP/x.err" "x.c:9:1: note: __budget(cycles = 70, bytes = 100, exact): every path takes 70 cycles; its code is 100 bytes"
    has "cc45 $opt: filler after the return" "$TMP/x.err" "x.c:12:1: note: __budget(bytes = 32, exact): its code is 32 bytes"
    has "cc45 $opt: a block" "$TMP/x.err" "x.c:14:5: note: __budget(cycles = 40, exact): every path takes 40 cycles"
done
# exact blocks in exact blocks, one at the outer's start (#1159: the outer's
# start padding before the inner block's .budget, planned once the inner
# blocks are padded)
cat > "$TMP/xn.c" <<'EOF'
#define REG(a) (*(volatile unsigned char *)(a))
static unsigned char lines, flag;
void three(void) {
    __budget(cycles = 900, exact) {
        __budget(cycles = 400, exact) {
            __budget(cycles = 100, exact) { REG(0xD020) = 1; }
            if (flag) REG(0xD021) = 2;
        }
        REG(0xD020) = 3;
    }
}
__budget(cycles = 500, exact) void fn(void) {
    __budget(cycles = 200, exact) { if (flag) REG(0xD020) = 1; else { REG(0xD020) = 2; REG(0xD021) = 2; } }
    REG(0xD021) = 4;
}
void around(void) {
    unsigned char i;
    __budget(cycles = 5000, exact) {
        for (i = 0; i < 10; i++) {
            __budget(cycles = 300, exact) { REG(0xD020) = i; }
        }
    }
}
void line(void) {
    lines = 180;
    do {
        __budget(cycles = 2583, exact) {
            __budget(cycles = 648, exact) { REG(0xD020) = 2; }
            __budget(cycles = 648, exact) { REG(0xD020) = 3; }
            __budget(cycles = 648, exact) { REG(0xD020) = 2; }
            REG(0xD020) = 3; --lines;
        }
    } while (lines);
}
int main(void) { three(); fn(); around(); line(); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto" "-fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/xn.c" -o "$TMP/xn.prg" 2> "$TMP/xn.err"; then ok "cc45 $opt: nested exact budgets met"
    else bad "cc45 $opt: nested exact budgets met"; sed 's/^/    /' "$TMP/xn.err" | head; fi
    for want in "4:5: note: __budget(cycles = 900" "5:9: note: __budget(cycles = 400" "6:13: note: __budget(cycles = 100" \
                "12:1: note: __budget(cycles = 500" "13:5: note: __budget(cycles = 200" \
                "18:5: note: __budget(cycles = 5000" "20:13: note: __budget(cycles = 300" \
                "27:9: note: __budget(cycles = 2583" "28:13: note: __budget(cycles = 648" "30:13: note: __budget(cycles = 648"; do
        has "cc45 $opt nested: ${want%%: note*}" "$TMP/xn.err" "xn.c:$want, exact): every path takes"
    done
done
# what exact cannot pad
cat > "$TMP/xe.c" <<'EOF'
unsigned char a, b, tab[8];
unsigned int w;
__attribute__((noinline)) void var(void) { if (a) b = 1; }
__budget(cycles = 500, exact) void lp(void) { for (unsigned char i = 0; i < 4; i++) { if (tab[i]) break; tab[i] = i; } }
__budget(cycles = 500, exact) void cv(void) { var(); }
__budget(cycles = 500, exact) void ext(void) { w = w / b; }
__budget(cycles = 5, exact) void over(void) { a = b; }
__budget(bytes = 3, exact) void big(void) { a = b; }
int main(void) { lp(); cv(); ext(); over(); big(); return 0; }
EOF
for opt in "" "-fno-lto"; do
    $BIN/cc45 $opt "$TMP/xe.c" -o "$TMP/xe.prg" 2> "$TMP/xe.err" && bad "cc45 $opt: exact not met fails" || ok "cc45 $opt: exact not met fails"
    has "cc45 $opt exact: a loop with a break" "$TMP/xe.err" "xe.c:4:1: error: __budget(cycles = 500, exact): a loop that can end early or whose step differs between passes: exact counts a loop whose only way out is its test and whose step is the same each time (in assembly: .loopbound N, exact) (line 4)"
    has "cc45 $opt exact: a tail call whose time varies" "$TMP/xe.err" \
        "xe.c:5:1: error: __budget(cycles = 500, exact): a jump to code outside the function whose paths take 14 to 18 cycles: exact cannot pad it (line 3)"
    has "cc45 $opt exact: a library call whose time is not known" "$TMP/xe.err" \
        "xe.c:6:1: error: __budget(cycles = 500, exact): calls '__divu16', whose time is not known (a loop whose number of iterations is not known) (line 6)"
    has "cc45 $opt exact: cycles over" "$TMP/xe.err" "xe.c:7:1: error: __budget(cycles = 5, exact): the longest path takes 14 cycles, 9 over"
    has "cc45 $opt exact: bytes over" "$TMP/xe.err" "xe.c:8:1: error: __budget(bytes = 3, exact): its code is 7 bytes, 4 over"
done

# --- exact: calls into another object, their times (#1185) -----------------
# Each object records its exported routines' times (OPT_CALLTIME); cc45 gives
# ca45 the standard library's (multiplies) and those of -Wl, objects, ca45
# takes --call-times=FILE; ln45's check after the link agrees
cat > "$TMP/em.c" <<'EOF'
unsigned char a, b; unsigned int c, d; unsigned long e, f;
void m16(void) { __budget(cycles = 300, exact) { c = c * d; } }
void m32(void) { __budget(cycles = 400, exact) { e = e * f; } }
__budget(cycles = 500, exact) void m8(void) { if (a) c = c * d; else b = a; }
void main(void) { m8(); m16(); m32(); }
EOF
for opt in "" "-O0" "-Os" "-fno-lto" "-fno-zpcall" "-fzpcall" "-fmul-call"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/em.c" -o "$TMP/em.prg" 2> "$TMP/em.err"; then ok "cc45 $opt: exact with library multiplies"
    else bad "cc45 $opt: exact with library multiplies"; sed 's/^/    /' "$TMP/em.err" | head; fi
    has "cc45 $opt: 16-bit multiply padded" "$TMP/em.err" "em.c:2:18: note: __budget(cycles = 300, exact): every path takes 300 cycles"
    has "cc45 $opt: 32-bit multiply padded" "$TMP/em.err" "em.c:3:18: note: __budget(cycles = 400, exact): every path takes 400 cycles"
    has "cc45 $opt: a multiply on one way of an if" "$TMP/em.err" "em.c:4:1: note: __budget(cycles = 500, exact): every path takes 500 cycles"
done
# the library records __mul16's time; a divide's: why not
python3 -I - "lib/build/c45_stack.lib" > "$TMP/lt.txt" <<'EOF'
import re, sys
d = open(sys.argv[1], 'rb').read()
for m in re.finditer(rb'T(__mul16)\x00(.{8})', d, re.S): print('T', m.group(1).decode(), int.from_bytes(m.group(2)[:4], 'little'), int.from_bytes(m.group(2)[4:], 'little'))
for m in re.finditer(rb'U(__divu16)\x00([^\x00]*)', d): print('U', m.group(1).decode(), m.group(2).decode())
EOF
has "library: __mul16's time" "$TMP/lt.txt" "T __mul16 39 39"
has "library: __divu16's time not known, why" "$TMP/lt.txt" "U __divu16 a loop whose number of iterations is not known"

# a function in another file: its object named (-Wl, in one step; --call-times
# compiling alone, then ln45, with link-time code generation of both)
cat > "$TMP/eb.c" <<'EOF'
unsigned char g(unsigned char x) { return x + 1; }
unsigned char h(unsigned char x) { if (x) return 1; return x + 3; }
EOF
cat > "$TMP/ea.c" <<'EOF'
unsigned char g(unsigned char);
unsigned char h(unsigned char);
unsigned char v, w;
void main(void) { __budget(cycles = 200, exact) { v = g(w); } }
void k(void) { __budget(cycles = 300, exact) { v = h(w); } }
EOF
head -4 "$TMP/ea.c" > "$TMP/ea1.c"
for opt in "" "-fzpcall" "-O0"; do
    $BIN/cc45 $opt -c "$TMP/eb.c" -o "$TMP/eb.o45" || bad "cc45 $opt: eb.c compiles"
    if $BIN/cc45 $opt -Rbudget "$TMP/ea1.c" -Wl,"$TMP/eb.o45" -o "$TMP/ea.prg" 2> "$TMP/ea.err"; then ok "cc45 $opt: exact calling another file's function (-Wl,)"
    else bad "cc45 $opt: exact calling another file's function (-Wl,)"; sed 's/^/    /' "$TMP/ea.err" | head; fi
    has "cc45 $opt: another file's function padded" "$TMP/ea.err" "ea1.c:4:19: note: __budget(cycles = 200, exact): every path takes 200 cycles"
    if $BIN/cc45 $opt -c --call-times="$TMP/eb.o45" "$TMP/ea1.c" -o "$TMP/ea1.o45" 2> "$TMP/ea.err" &&
       $BIN/ln45 -basic -Rbudget -o "$TMP/ea.prg" "$TMP/ea1.o45" "$TMP/eb.o45" "lib/build/$([ "$opt" = -fzpcall ] && echo c45 || echo c45_stack).lib" 2>> "$TMP/ea.err"
    then ok "cc45 $opt --call-times, ln45: exact calling another file's function"
    else bad "cc45 $opt --call-times, ln45: exact calling another file's function"; sed 's/^/    /' "$TMP/ea.err" | head; fi
    has "ln45 $opt: another file's function padded" "$TMP/ea.err" "ea1.c:4:19: note: __budget(cycles = 200, exact): every path takes 200 cycles"
    # not named: the error says how
    $BIN/cc45 $opt -c "$TMP/ea1.c" -o "$TMP/ea1.o45" 2> "$TMP/ea.err" && bad "cc45 $opt: another file's function not named fails" ||
        has "cc45 $opt: another file's function not named" "$TMP/ea.err" \
            "ea1.c:4:19: error: __budget(cycles = 200, exact): calls '_g', which is in another file or the library, and ca45 is not given its time: exact pads a call into another object only when it is (ca45 --call-times=FILE) (line 4)"
    # a time that varies
    $BIN/cc45 $opt "$TMP/ea.c" -Wl,"$TMP/eb.o45" -o "$TMP/ea.prg" 2> "$TMP/ea.err" && bad "cc45 $opt: a callee whose time varies fails" ||
        grep -qE "ea.c:5:16: error: __budget\(cycles = 300, exact\): a call to '_h', a routine whose paths take [0-9]+ to [0-9]+ cycles: exact cannot pad it \(line 5\)" "$TMP/ea.err" &&
        ok "cc45 $opt: a callee whose time varies" || { bad "cc45 $opt: a callee whose time varies"; cat "$TMP/ea.err"; }
done
$BIN/cc45 -c --call-times="$TMP/none.o45" "$TMP/ea1.c" -o "$TMP/ea1.o45" 2> "$TMP/ea.err" && bad "cc45: --call-times of a missing file fails" ||
    has "cc45: --call-times of a missing file" "$TMP/ea.err" "--call-times=$TMP/none.o45: cannot be read"

# ca45, by hand: a tail jump into another object takes its time, then returns
cat > "$TMP/tb.s45" <<'EOF'
    .segment "code"
    proc _q
    .global _q
    lda $1000
    sta $1001
    rts
    endproc
EOF
cat > "$TMP/ta.s45" <<'EOF'
    .segment "code"
    .extern _q
    proc _p
    .global _p
    .budget 0, 60, 0, 1, 3, 1, "t.c"
    lda #1
    jmp _q
    endproc
EOF
$BIN/ca45 -c "$TMP/tb.s45" -o "$TMP/tb.o45" > /dev/null || bad "ca45: tb.s45 assembles"
if $BIN/ca45 -c --call-times="$TMP/tb.o45" "$TMP/ta.s45" -o "$TMP/ta.o45" > /dev/null 2> "$TMP/ta.err" &&
   $BIN/ln45 -prg -t 0x2001 -Rbudget -o "$TMP/ta.prg" "$TMP/ta.o45" "$TMP/tb.o45" 2>> "$TMP/ta.err"
then ok "ca45 --call-times: a tail jump into another object"; else bad "ca45 --call-times: a tail jump into another object"; cat "$TMP/ta.err"; fi
has "ln45: a tail jump into another object padded" "$TMP/ta.err" "t.c:3:1: note: __budget(cycles = 60, exact): every path takes 60 cycles"
$BIN/ca45 -c --call-times="$TMP/ta.s45" "$TMP/ta.s45" -o "$TMP/ta.o45" > /dev/null 2> "$TMP/ta.err" && bad "ca45: --call-times of a source fails" ||
    has "ca45: --call-times of a source" "$TMP/ta.err" "--call-times=$TMP/ta.s45: neither an object nor a library"

# --- a budget's code as its limit prefers (#1166) ---------------------------
# bytes = n only: as -Os (multiplies as calls), cycles = n only: as -O2 (inline
# multiplies, loops rotated where no larger), the function's or a block's;
# both limits, or none: the file's. -fmul-call / -fno-mul-call and
# -frotate-loops / -fno-rotate-loops still decide outright
cat > "$TMP/bp.c" <<'EOF'
unsigned int a[8], b[8], r;
__budget(bytes = 200) void sz(void) { unsigned char i; for (i = 0; i < 8; i++) r += a[i] * b[i]; }
__budget(cycles = 3000) void sp(void) { unsigned char i; for (i = 0; i < 8; i++) r += a[i] * b[i]; }
__budget(cycles = 3000, bytes = 200) void both(void) { unsigned char i; for (i = 0; i < 8; i++) r += a[i] * b[i]; }
void plain(void) { unsigned char i; for (i = 0; i < 8; i++) r += a[i] * b[i]; }
void blk(void) { unsigned char i; __budget(bytes = 200) { for (i = 0; i < 8; i++) r += a[i] * b[i]; } }
void cblk(void) { unsigned char i; __budget(cycles = 3000) { for (i = 0; i < 8; i++) r += a[i] * b[i]; } for (i = 0; i < 8; i++) r += a[i] * b[i]; }
int main(void) { sz(); sp(); both(); plain(); blk(); cblk(); return 0; }
EOF
# (each function's calls of __mul16 / __mul32: "name n ...", in the object's order)
mulcalls() {
    $BIN/objdump45 -d "$1" | awk '/^[0-9a-fA-F]+ <_/{f=substr($2, 3, length($2) - 4); if (!(f in c)) { c[f] = 0; o[++n] = f } }
        /jsr.*__mul(16|32)/{c[f]++} END{for (i = 1; i <= n; i++) if (o[i] != "main") printf "%s %d ", o[i], c[o[i]]}'
}
while IFS='|' read -r opt want; do
    if $BIN/cc45 $opt -fno-lto -c "$TMP/bp.c" -o "$TMP/bp.o45" 2> "$TMP/bp.err"; then
        got=$(mulcalls "$TMP/bp.o45")
        [ "$got" = "$want" ] && ok "cc45 $opt: multiplies as each budget prefers" || bad "cc45 $opt: multiplies as each budget prefers (got '$got', want '$want')"
    else bad "cc45 $opt: bp.c"; sed 's/^/    /' "$TMP/bp.err" | head -5; fi
done <<'EOF'
-O2|sz 1 sp 0 both 0 plain 0 blk 1 cblk 0 
-Os|sz 1 sp 0 both 1 plain 1 blk 1 cblk 1 
-Os -fmul-call|sz 1 sp 1 both 1 plain 1 blk 1 cblk 2 
-O2 -fno-mul-call|sz 0 sp 0 both 0 plain 0 blk 0 cblk 0 
EOF
# (and through LTO: the cycles function's code as -O2's)
$BIN/cc45 -O2 -Rbudget "$TMP/bp.c" -o "$TMP/bp.prg" 2> "$TMP/bp2.err"
$BIN/cc45 -Os -Rbudget "$TMP/bp.c" -o "$TMP/bp.prg" 2> "$TMP/bps.err"
a1=$(grep 'bp.c:3:1: note' "$TMP/bp2.err"); a2=$(grep 'bp.c:3:1: note' "$TMP/bps.err")
[ -n "$a1" ] && [ "$a1" = "$a2" ] && ok "cc45 -Os (LTO): a cycles budget's code as -O2's" || bad "cc45 -Os (LTO): a cycles budget's code as -O2's ('$a2', -O2: '$a1')"
# loop rotation at -Os: a cycles block's loop rotated, not the loop after it;
# a bytes block in a cycles function: its loop not, the function's other loop
# (n from k, at most 40: a first test not known to pass, so a rotated loop is
# entered by a branch to its test, #1379)
cat > "$TMP/br.c" <<'EOF'
unsigned int a[8], r;
unsigned char k = 40;
void blk(void) { unsigned char n = k; __assume(n <= 40); __budget(cycles = 3000) { while (n) { r += a[n & 7]; n--; } } n = k; __assume(n <= 40); while (n) { r += a[n & 7]; n--; } }
__budget(cycles = 9000) void nest(void) { unsigned char n = k; __assume(n <= 40); __budget(bytes = 200) { while (n) { r += a[n & 7]; n--; } } n = k; __assume(n <= 40); while (n) { r += a[n & 7]; n--; } }
int main(void) { blk(); nest(); return 0; }
EOF
# (the line after each budget's tag and after each budget's end: a rotated
# loop is entered by a branch to its test)
rot() { awk '/^ *\.(end)?budget [12]/{getline x; sub(/^ +/, "", x); split(x, w, " "); printf "%s ", w[1]}' "$1"; }
while IFS='|' read -r opt want; do
    $BIN/cc45 $opt -fno-lto -S "$TMP/br.c" -o "$TMP/br.s" 2> "$TMP/br.err"
    got=$(rot "$TMP/br.s")
    [ "$got" = "$want" ] && ok "cc45 $opt: loops rotated as each budget prefers" || bad "cc45 $opt: loops rotated as each budget prefers (got '$got', want '$want')"
done <<'EOF'
-Os|bra lda .loop lda 
-Os -fno-rotate-loops|.loop lda .loop lda 
EOF
$BIN/cc45 -Os -fno-lto -S "$TMP/br.c" -o "$TMP/br.s" 2> /dev/null
awk '/proc _nest/{f=1} f && /\.endbudget 2/{getline; getline; getline; print; exit}' "$TMP/br.s" | grep -q 'bra @while_cond' \
    && ok "cc45 -Os: the cycles function's loop after a bytes block rotated" || bad "cc45 -Os: the cycles function's loop after a bytes block rotated"
# ca45: a byte only read in a loop kept in a register only where no larger
# with -Os or in a bytes budget; as -O2 in a cycles budget
gen() {
    printf '    .segment "code"\n    proc %s\n    .var cc45.fp = 0\n%s\n    .loop_vars 1, $30, $32\n    .loop 0\n@entry:\n    lda #0\n    sta $30\n    lda #7\n    sta $32\n%s\n' "$1" "$2" "$3"
    printf '    .loop 1\n@cond:\n    lda $30\n    cmp #40\n    bcc @body\n    bra @end\n    .loop 1\n@body:\n    ldy $30\n    lda $32\n    sta _a,y\n    lda $32\n    sta _b,y\n    inc $30\n    bra @cond\n    .loop 0\n@end:\n%s\n    rts\n    .loopbound 41, exact, "@cond"\n    endproc\n' "$4"
}
{ printf '    .segment "bss"\n_a: .res 64\n_b: .res 64\n'
  gen _plain "" "" ""
  gen _cyc '    .budget 0, 9000, 0, 0, 3, 1, "x.c"' "" ""
  gen _byt '    .budget 0, 0, 900, 0, 3, 1, "x.c"' "" ""
  gen _blk "" '    .budget 1, 9000, 0, 0, 4, 1, "x.c"' '    .endbudget 1'
} > "$TMP/lr.s"
# (the procs whose byte $32 stayed in memory, by the remark's line)
inmem() { grep -o 'asm:[0-9]*: \[loop-regs\] loop 1: \$32 kept in memory (only read' "$1" | cut -d: -f2 | tr '\n' ' '; }
$BIN/ca45 -O -Roptimizer "$TMP/lr.s" -o "$TMP/lr.prg" > "$TMP/lr2.err" 2>&1
$BIN/ca45 -Os -Roptimizer "$TMP/lr.s" -o "$TMP/lr.prg" > "$TMP/lrs.err" 2>&1
procline() { grep -n "proc $1\$" "$TMP/lr.s" | cut -d: -f1; }
p_plain=$(procline _plain); p_byt=$(procline _byt)
got2=$(inmem "$TMP/lr2.err"); gots=$(inmem "$TMP/lrs.err")
# (the remark is on the proc's first code statement: its line, after the proc's)
first() { local p=$1 l; for l in $2; do [ "$l" -gt "$p" ] && [ "$l" -lt $((p + 12)) ] && { echo yes; return; }; done; echo no; }
[ "$(echo $got2 | wc -w)" = 1 ] && [ "$(first $p_byt "$got2")" = yes ] && ok "ca45: a bytes budget's loop byte as -Os's" || bad "ca45: a bytes budget's loop byte as -Os's (lines '$got2', proc at $p_byt)"
[ "$(echo $gots | wc -w)" = 2 ] && [ "$(first $p_plain "$gots")" = yes ] && [ "$(first $p_byt "$gots")" = yes ] \
    && ok "ca45 -Os: a cycles budget's loop byte (the function's, a block's) as -O2's" || bad "ca45 -Os: a cycles budget's loop byte as -O2's (lines '$gots')"

# --- loops counted from __assume's facts (#768) -----------------------------
# a bound or a start in a variable whose interval a fact gives: counted at
# each end of it, the most, never exact; no fact, or one ended by a write
# before the loop: not counted
cat > "$TMP/af.c" <<'EOF'
unsigned char buf[64];
unsigned int s;
__budget(cycles = 9000) void w1(unsigned char n) { __assume(n <= 40); while (n--) buf[n] = 1; }
__budget(cycles = 9000) void w2(unsigned char n) { unsigned char i = 0; __assume(n < 30); while (i < n) { buf[i] = 2; i++; } }
__budget(cycles = 9000) void w3(unsigned char n) { __assume(n >= 1 && n <= 20); unsigned char i = n; do { s += i; } while (--i); }
__budget(cycles = 9000) void w4(unsigned char a, unsigned char b) { __assume(a <= 10 && b <= 50); for (unsigned char i = a; i < b; i++) buf[i] = 3; }
__budget(cycles = 9000) void w5(unsigned char n) { __assume(n <= 40); for (unsigned char i = 0; i < n; i++) buf[i] = i; }
int main(void) { w1(3); w2(3); w3(3); w4(1, 5); w5(2); return 0; }
EOF
for opt in "-O0" "" "-Os" "-fno-lto"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/af.c" -o "$TMP/af.prg" 2> "$TMP/af.err"; then ok "cc45 $opt: loops counted from __assume"
    else bad "cc45 $opt: loops counted from __assume"; sed 's/^/    /' "$TMP/af.err" | grep error | head -3; fi
    n=$(grep -c "af.c:[3-7]:1: note: __budget(cycles = 9000): the longest path takes" "$TMP/af.err")
    [ "$n" = 5 ] && ok "cc45 $opt: each checked" || bad "cc45 $opt: each checked ($n of 5)"
done
$BIN/cc45 -O2 -fno-lto -S "$TMP/af.c" -o "$TMP/af.s45" 2> /dev/null
for lb in '.loopbound 41, "@while_cond' '.loopbound 30, "@while_cond' '.loopbound 20, "@do_body' '.loopbound 51, "@for_cond' '.loopbound 41, "@for_cond'; do
    has "cc45: $lb (from a fact, not exact)" "$TMP/af.s45" "$lb"
done
cat > "$TMP/an.c" <<'EOF'
unsigned char buf[64];
__budget(cycles = 9000) void nofact(unsigned char n) { for (unsigned char i = 0; i < n; i++) buf[i] = i; }
__budget(cycles = 9000) void gone(unsigned char n) { __assume(n <= 40); n = buf[0]; for (unsigned char i = 0; i < n; i++) buf[i] = i; }
__budget(cycles = 9000) void inloop(unsigned char n) { __assume(n <= 40); for (unsigned char i = 0; i < n; i++) { buf[i] = i; n = buf[i + 1]; } }
int main(void) { nofact(1); gone(1); inloop(1); return 0; }
EOF
$BIN/cc45 -O2 -fno-lto -c "$TMP/an.c" -o "$TMP/an.o45" 2> "$TMP/an.err" && bad "cc45: loops without a fact fail" || ok "cc45: loops without a fact fail"
for l in 2 3 4; do
    has "cc45: line $l not counted" "$TMP/an.err" "an.c:$l:1: error: __budget(cycles = 9000): a loop whose number of iterations is not known"
done

# --- a rotated while (n--) loop through ca45's counted-loop rewrite (#1174)
# bra Lc / Lb: dec n / body / Lc: lda n / bne Lb becomes ld n / beq out /
# Lb: body / de<r> / bne Lb (#1140): the loop starts at Lb now, which runs
# once less than the test did; its .loopbound moved there (and the rewrite's
# exit label kept through exact's padding)
cat > "$TMP/rl.c" <<'EOF'
unsigned char k, sink;
__budget(cycles = 20000) unsigned char a(void) { unsigned char c = 0, n = 40; while (n--) c++; return c; }
__budget(cycles = 20000) unsigned char b(void) { unsigned char c = 0, n = k; __assume(n <= 40); while (n--) c++; return c; }
#pragma cc45 optimize(rotate-loops)
__budget(cycles = 2000, exact) void e(void) { unsigned char c = 0, n = 40; while (n--) c++; sink = c; }
int main(void) { e(); return a() + b(); }
EOF
for opt in "" "-fno-lto" "-Os" "-O3" "-frotate-loops" "-fno-lto -frotate-loops"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/rl.c" -o "$TMP/rl.prg" 2> "$TMP/rl.err"; then ok "cc45 $opt: rotated while (n--) loops counted"
    else bad "cc45 $opt: rotated while (n--) loops counted"; sed 's/^/    /' "$TMP/rl.err" | grep error | head -3; fi
    n=$(grep -cE "rl.c:[23]:1: note: __budget\(cycles = 20000\): the longest path takes|rl.c:5:1: note: __budget\(cycles = 2000, exact\): every path takes 2000 cycles" "$TMP/rl.err")
    [ "$n" = 3 ] && ok "cc45 $opt: each checked" || bad "cc45 $opt: each checked ($n of 3)"
done
$BIN/cc45 -O2 -fno-lto -frotate-loops -S "$TMP/rl.c" -o "$TMP/rl.s45" 2> /dev/null
$BIN/ca45 -c -Roptimizer "$TMP/rl.s45" -o "$TMP/rl.o45" 2> "$TMP/rl.opt"
# (a and e start from 40, a first test known to pass: the IR enters them at
# their body and moves their bound there itself, #1379; b's through ca45)
n=$(grep -c "\[loop-regs\] .loopbound 41 @while_cond[0-9]* -> 40 @while_body[0-9]* (the loop's first instruction now, #1174)" "$TMP/rl.opt")
[ "$n" = 1 ] && ok "ca45: each bound moved to the loop's start, one less" || bad "ca45: each bound moved ($n of 1)"

# --- loops whose step differs between ways round (#773) -------------------
# counted at the smallest step, every pass taking it (the most passes); the
# values at the largest step must fit too; never exact. a: 0, 3 … 198 and the
# test that ends it (68); b: a do loop from 90 down by 1 or 3 while i > 2,
# the next pass starting from the value its test read (88: 90 … 3); s: a for
# loop that skips one when c (101)
cat > "$TMP/vs.c" <<'EOF'
unsigned char buf[256];
volatile unsigned char c;
__budget(cycles = 30000) void a(void) { unsigned char i; for (i = 0; i < 200; ) { buf[i] = 1; if (c) i += 3; else i += 5; } }
__budget(cycles = 30000) void b(void) { signed char i = 90; do { buf[i] = 1; if (c) i -= 3; else i--; } while (i > 2); }
__budget(cycles = 30000) void s(void) { for (unsigned char i = 0; i < 100; i++) { buf[i] = 2; if (c) i++; } }
int main(void) { a(); b(); s(); return 0; }
EOF
for opt in "-O0" "-O2" "-Os" "-O2 -fno-lto" "-O2 -fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/vs.c" -o "$TMP/vs.prg" 2> "$TMP/vs.err"; then ok "cc45 $opt: loops whose step differs counted"
    else bad "cc45 $opt: loops whose step differs counted"; sed 's/^/    /' "$TMP/vs.err" | grep error | head -5; fi
    n=$(grep -c "vs.c:[3-5]:1: note: __budget(cycles = 30000): the longest path takes" "$TMP/vs.err")
    [ "$n" = 3 ] && ok "cc45 $opt: each checked" || bad "cc45 $opt: each checked ($n of 3)"
done
$BIN/cc45 -O2 -fno-lto -S "$TMP/vs.c" -o "$TMP/vs.s45" 2> /dev/null
for lb in '.loopbound 67, "@for_body' '.loopbound 88, "@do_body' '.loopbound 100, "@for_body'; do
    has "cc45: $lb (not exact)" "$TMP/vs.s45" "$lb"
done
# not counted: a wrap at the largest step (249 + 9), != (a larger step can
# jump past it), a signed value below 0 (90 down by 3 while i > 0 ends at
# -2); exact: the number of passes is not fixed
for t in "unsigned char i; for (i = 0; i < 250; ) { buf[i] = 1; if (c) i += 9; else i++; }" \
         "unsigned char i; for (i = 0; i != 100; ) { buf[i] = 1; if (c) i += 2; else i++; }" \
         "signed char i = 90; do { buf[i] = 1; if (c) i -= 3; else i--; } while (i > 0);"; do
    printf 'unsigned char buf[256];\nvolatile unsigned char c;\n__budget(cycles = 30000) void f(void) { %s }\nint main(void) { f(); return 0; }\n' "$t" > "$TMP/vn.c"
    if $BIN/cc45 -O2 -fno-lto -c "$TMP/vn.c" -o "$TMP/vn.o45" 2> "$TMP/vn.err"; then bad "cc45: not counted: $t"
    else has "cc45: not counted: $t" "$TMP/vn.err" "vn.c:3:1: error: __budget(cycles = 30000): a loop whose number of iterations is not known"; fi
done
printf 'unsigned char buf[256];\nvolatile unsigned char c;\n__budget(cycles = 3000, exact) void f(void) { unsigned char i; for (i = 0; i < 20; ) { buf[i] = 1; if (c) i += 2; else i++; } }\nint main(void) { f(); return 0; }\n' > "$TMP/vx.c"
if $BIN/cc45 -O2 -fno-lto -c "$TMP/vx.c" -o "$TMP/vx.o45" 2> "$TMP/vx.err"; then bad "cc45 exact: a loop whose step differs"
else has "cc45 exact: a loop whose step differs" "$TMP/vx.err" "vx.c:3:1: error: __budget(cycles = 3000, exact): a loop that can end early or whose step differs between passes"; fi

# --- loops whose variable a loop inside steps (#773) ----------------------
# the loop inside taken as one step: what it adds each time round times the
# times round its count allows (exact: all; else 0 to all), plus what its
# last pass adds on the way out. h: +4 a pass (16, exact); k: the loop inside
# may break, then i++ (1 to 4 a pass: 61); n2: two deep, +6 (21, exact)
cat > "$TMP/il.c" <<'EOF'
unsigned char buf[256];
volatile unsigned char c;
__budget(cycles = 30000) void h(void) { unsigned char i = 0; while (i < 60) { unsigned char j; for (j = 0; j < 4; j++) { buf[i] = j; i++; } } }
__budget(cycles = 30000) void k(void) { unsigned char i = 0; while (i < 60) { unsigned char j; for (j = 0; j < 3; j++) { if (c) break; i++; } i++; } }
__budget(cycles = 60000) void n2(void) { unsigned char i = 0; while (i < 120) { unsigned char j, q; for (j = 0; j < 2; j++) for (q = 0; q < 3; q++) i++; } }
__budget(cycles = 9000, exact) void e(void) { unsigned char i = 0; while (i < 60) { unsigned char j; for (j = 0; j < 4; j++) { buf[i] = j; i++; } } }
int main(void) { h(); k(); n2(); e(); return 0; }
EOF
for opt in "-O0" "-O2" "-Os" "-O2 -fno-lto" "-O2 -fno-zpcall"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/il.c" -o "$TMP/il.prg" 2> "$TMP/il.err"; then ok "cc45 $opt: loops stepped by a loop inside counted"
    else bad "cc45 $opt: loops stepped by a loop inside counted"; sed 's/^/    /' "$TMP/il.err" | grep error | head -5; fi
    n=$(grep -cE "il.c:[3-5]:1: note: __budget\(cycles = [0-9]+\): the longest path takes|il.c:6:1: note: __budget\(cycles = 9000, exact\): every path takes 9000 cycles" "$TMP/il.err")
    [ "$n" = 4 ] && ok "cc45 $opt: each checked" || bad "cc45 $opt: each checked ($n of 4)"
done
# (the loops inside kept: -O2 unrolls n2's 2 x 3 nest, then i += 6 a pass, #1345)
$BIN/cc45 -O2 -fno-lto -fno-loop-unroll-small -S "$TMP/il.c" -o "$TMP/il.s45" 2> /dev/null
for lb in '.loopbound 16, exact, "@while_cond' '.loopbound 60, "@while_body' '.loopbound 21, exact, "@while_cond'; do
    has "cc45: $lb" "$TMP/il.s45" "$lb"
done

# --- exact: a budget that begins with its loop (#1178) ----------------------
# at -O0 a block's first instruction is its loop's header: the start's
# padding goes before the header's label, run once on the way in (not each
# time round, the budget then over by the iterations times the padding);
# labels before it, a function's entry for its callers, stay before the
# padding
cat > "$TMP/eb.c" <<'EOF'
unsigned char c;
void f(void) { unsigned char n = 40; __budget(cycles = 2000, exact) { while (n--) c++; } }
void g(void) { __budget(cycles = 800, exact) { unsigned char q = 0; do { c++; } while (++q != 30); } }
void h(unsigned char m) {
    __budget(cycles = 3000, exact) {
        for (unsigned char j = 0; j < 20; j++) { __budget(cycles = 100, exact) { c += m; } }
    }
}
__budget(cycles = 900, exact) void k(void) { for (unsigned char i = 0; i < 30; i++) c++; }
int main(void) { f(); g(); h(3); k(); return 0; }
EOF
for opt in "-O0" "-O0 -fno-lto" "-O1" "" "-fno-lto" "-Os" "-O3"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/eb.c" -o "$TMP/eb.prg" 2> "$TMP/eb.err"; then ok "cc45 $opt: exact budgets beginning with a loop met"
    else bad "cc45 $opt: exact budgets beginning with a loop met"; sed 's/^/    /' "$TMP/eb.err" | grep error | head -3; fi
    n=$(grep -cE "eb.c:[0-9]+:[0-9]+: note: __budget\(cycles = ([0-9]+), exact\): every path takes \1 cycles" "$TMP/eb.err")
    [ "$n" = 5 ] && ok "cc45 $opt: each padded to its limit" || bad "cc45 $opt: each padded to its limit ($n of 5)"
done

# --- stack = n, zp = n (#773) ----------------------------------------------
# stack: the most bytes below the stack pointer the budget starts with (its
# pushes, a call's return address and its callee's most). _s1: pha 1, phw 3,
# jsr 2 + _g2's (phx phy 2, jsr 2 + _g3's 0: 4): 9. _s2: a loop pushing 4
# times (its bound), then one pulling (no bound needed): 4. _s3: the frame's
# tsx txa sec sbc #20 ... tax txs, its slow way 10 phw #0 (.loopbound): 20
# either way; the epilogue's tay txs tys back to the frame pointer.
# zp: the base-page bytes read or written, the callees' too: _s1 $20 and
# (zp),y's 2 ($40-$41); _s3 $FD-$FE; _s4 ldq's 4, inw's 2, [zp],z's 4, bbr's 1
sz() {
    cat <<EOF
    .segment "code"
    proc _g3
    .global _g3
    lda \$20
    sta (\$40),y
    rts
    endproc
    proc _g2
    .global _g2
    phx
    phy
    jsr _g3
    ply
    plx
    rts
    endproc
    proc _s1
    .global _s1
    .budget 0, 0, 0, 0, 10, 1, "t.c", $1, $2
    pha
    phw #\$1234
    jsr _g2
    pla
    pla
    pla
    rts
    endproc
    proc _s2
    .global _s2
    .budget 0, 0, 0, 0, 20, 1, "t.c", $3, 1
    ldx #4
    .loopbound 4, exact
@l: pha
    dex
    bne @l
    ldx #4
@m: pla
    dex
    bne @m
    rts
    endproc
    proc _s3
    .global _s3
    .budget 0, 0, 0, 0, 30, 1, "t.c", $4, $5
    tsx
    txa
    sec
    sbc #20
    bcc @slow
    tax
    txs
    bra @done
@slow:
    ldz #10
    .loopbound 10, exact
@p: phw #0
    dez
    bne @p
@done:
    lda \$FD
    clc
    adc #19
    tax
    lda \$FE
    adc #0
    tay
    txs
    tys
    rts
    endproc
    proc _s4
    .global _s4
    .budget 0, 0, 0, 0, 40, 1, "t.c", 1, $6
    ldq \$50
    inw \$60
    lda [\$70],z
    bbr0 \$80, @x
@x: rts
    endproc
EOF
}
sz 9 3 4 20 2 11 > "$TMP/sz.s45"
if $BIN/ca45 -c -Rbudget "$TMP/sz.s45" -o "$TMP/sz.o45" > /dev/null 2> "$TMP/sz.err"; then ok "ca45: stack and zp budgets met"
else bad "ca45: stack and zp budgets met"; cat "$TMP/sz.err"; fi
has "ca45 stack: pushes, a call's return address, its callees'" "$TMP/sz.err" \
    "t.c:10:1: note: __budget(stack = 9, zp = 3): its stack use is 9 bytes; it uses 3 base-page bytes (\$20, \$40-\$41)"
has "ca45 stack: a loop that pushes, times its bound" "$TMP/sz.err" \
    "t.c:20:1: note: __budget(stack = 4, zp = 1): its stack use is 4 bytes; it uses 0 base-page bytes"
has "ca45 stack: a frame (tsx ... txs, or phw in a loop)" "$TMP/sz.err" \
    "t.c:30:1: note: __budget(stack = 20, zp = 2): its stack use is 20 bytes; it uses 2 base-page bytes (\$FD-\$FE)"
has "ca45 zp: quads, words, [zp],z, bbr" "$TMP/sz.err" \
    "t.c:40:1: note: __budget(stack = 1, zp = 11): its stack use is 0 bytes; it uses 11 base-page bytes (\$50-\$53, \$60-\$61, \$70-\$73, \$80)"
sz 8 2 3 19 2 10 > "$TMP/sz2.s45"
$BIN/ca45 -c "$TMP/sz2.s45" -o "$TMP/sz2.o45" > /dev/null 2> "$TMP/sz2.err" && bad "ca45: stack and zp over fail" || ok "ca45: stack and zp over fail"
has "ca45: stack over" "$TMP/sz2.err" "t.c:10:1: error: __budget(stack = 8, zp = 2): its stack use is 9 bytes, 1 over"
has "ca45: zp over" "$TMP/sz2.err" "t.c:10:1: error: __budget(stack = 8, zp = 2): it uses 3 base-page bytes (\$20, \$40-\$41), 1 over"
has "ca45: a loop's stack over" "$TMP/sz2.err" "t.c:20:1: error: __budget(stack = 3, zp = 1): its stack use is 4 bytes, 1 over"
has "ca45: a frame's stack over" "$TMP/sz2.err" "t.c:30:1: error: __budget(stack = 19, zp = 2): its stack use is 20 bytes, 1 over"
has "ca45: the zp ranges over" "$TMP/sz2.err" "t.c:40:1: error: __budget(stack = 1, zp = 10): it uses 11 base-page bytes (\$50-\$53, \$60-\$61, \$70-\$73, \$80), 1 over"
# what they cannot count; a loop that pushes nothing needs no bound (_e6)
cat > "$TMP/se.s45" <<'EOF'
    .segment "code"
    proc _e1
    .global _e1
    .budget 0, 0, 0, 0, 10, 1, "t.c", 9, 0
@l: pha
    dex
    bne @l
    rts
    endproc
    proc _e2
    .global _e2
    .budget 0, 0, 0, 0, 20, 1, "t.c", 9, 0
    ldx #$F0
    txs
    rts
    endproc
    proc _e3
    .global _e3
    .budget 0, 0, 0, 0, 30, 1, "t.c", 9, 9
    jmp ($1234)
    endproc
    proc _e4
    .global _e4
    .budget 0, 0, 0, 0, 40, 1, "t.c", 9, 0
    jsr _e4
    inx
    rts
    endproc
    proc _e5
    .global _e5
    .budget 0, 0, 0, 0, 50, 1, "t.c", 0, 9
    lda $10,x
    rts
    endproc
    proc _e6
    .global _e6
    .budget 0, 0, 0, 0, 60, 1, "t.c", 9, 0
@w: dex
    bne @w
    rts
    endproc
EOF
$BIN/ca45 -c "$TMP/se.s45" -o "$TMP/se.o45" > /dev/null 2> "$TMP/se.err" && bad "ca45: stack and zp not known fail" || ok "ca45: stack and zp not known fail"
has "ca45 stack: a loop that pushes, no bound" "$TMP/se.err" \
    "t.c:10:1: error: __budget(stack = 9): a loop that pushes more than it pulls, whose number of iterations is not known (in assembly: .loopbound N): its stack use is not known"
has "ca45 stack: the stack pointer set" "$TMP/se.err" "t.c:20:1: error: __budget(stack = 9): the stack pointer set (txs): its stack use is not known"
has "ca45 stack: a jump through a pointer" "$TMP/se.err" \
    "t.c:30:1: error: __budget(stack = 9, zp = 9): a jump or call through a pointer: its stack use is not known"
has "ca45 stack: recursion" "$TMP/se.err" "t.c:40:1: error: __budget(stack = 9): a recursive call: its stack use is not known"
has "ca45 zp: an indexed base-page access" "$TMP/se.err" \
    "t.c:50:1: error: __budget(zp = 9): a base-page access indexed by X: the base-page bytes it uses are not known"
hasnt "ca45 stack: a loop pushing nothing, no bound needed" "$TMP/se.err" "t.c:60:1"
# ln45: a call into another object, and a helper returning after the list
# that follows its jsr (__sac_args'): the list skipped, not run as code
cat > "$TMP/sx.s45" <<'EOF'
    .segment "code"
    proc _sx
    .global _sx
    .budget 0, 0, 0, 0, 70, 1, "t.c", 5, 4
    .extern __sac_args
    .extern _sy
    jsr __sac_args
    .byte 1
    .word $1234
    .byte 0
    pha
    jsr _sy
    pla
    rts
    endproc
EOF
cat > "$TMP/sy.s45" <<'EOF'
    .segment "code"
    proc __sac_args
    .global __sac_args
    phx
    lda $0A
    plx
    rts
    endproc
    proc _sy
    .global _sy
    phy
    lda $20
    sta $21
    ply
    rts
    endproc
EOF
$BIN/ca45 -c "$TMP/sy.s45" -o "$TMP/sy.o45" > /dev/null
if $BIN/ca45 -c -Rbudget "$TMP/sx.s45" -o "$TMP/sx.o45" > /dev/null 2> "$TMP/sx.err"; then ok "ca45: stack and zp across objects left to ln45"
else bad "ca45: stack and zp across objects left to ln45"; cat "$TMP/sx.err"; fi
hasnt "ca45: no note for a budget left to ln45" "$TMP/sx.err" "t.c:70:1"
# (__sac_args: 2 + its phx; then pha 1 + jsr 2 + _sy's phy 1: 4; zp $0A, $20, $21: 3)
if $BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/sxy.prg" "$TMP/sx.o45" "$TMP/sy.o45" > /dev/null 2> "$TMP/sxy.err"; then ok "ln45: stack and zp budgets met link"
else bad "ln45: stack and zp budgets met link"; cat "$TMP/sxy.err"; fi
has "ln45: stack and zp through the linked program, a call's list skipped" "$TMP/sxy.err" \
    "t.c:70:1: note: __budget(stack = 5, zp = 4): its stack use is 4 bytes; it uses 3 base-page bytes (\$0A, \$20-\$21)"
# cc45: a function's and a block's, with cycles, exact, an __interrupt
# handler, in both conventions
cat > "$TMP/sc.c" <<'EOF'
unsigned char c, t[8];
void leaf(void) { c++; }
__budget(stack = 64, zp = 64) __interrupt void isr(void) { c++; }
__budget(cycles = 400, stack = 8, exact) void ex(void) { if (c) t[0] = 1; }
__budget(stack = 16, zp = 16) void lp(unsigned char n) { while (n--) leaf(); }
__budget(cycles = 2000, stack = 16) void cy(void) { for (unsigned char i = 0; i < 8; i++) t[i] = i; leaf(); }
void blk(void) { __budget(stack = 8, zp = 8) { leaf(); t[1] = c; } }
int main(void) { isr(); ex(); lp(3); cy(); blk(); return 0; }
EOF
for opt in "" "-fno-lto" "-O0" "-Os" "-fno-zpcall" "-fno-zpcall -fno-lto"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/sc.c" -o "$TMP/sc.prg" 2> "$TMP/sc.err"; then ok "cc45 $opt: stack and zp budgets met"
    else bad "cc45 $opt: stack and zp budgets met"; sed 's/^/    /' "$TMP/sc.err" | grep error | head -3; fi
    n=$(grep -cE "sc.c:[0-9]+:[0-9]+: note: __budget\(.*stack = [0-9]+.*\): .*its stack use is [0-9]+ bytes" "$TMP/sc.err")
    # (5, or more where blk's block is also inlined into main: each copy's)
    [ "$n" -ge 5 ] && ok "cc45 $opt: each one's stack counted" || bad "cc45 $opt: each one's stack counted ($n of 5)"
    grep -qE "sc.c:4:1: note: __budget\(cycles = 400, stack = 8, exact\): every path takes 400 cycles; its code is [0-9]+ bytes; its stack use is 2 bytes" "$TMP/sc.err" &&
        ok "cc45 $opt: exact's padding counted (its delay loop's php phx)" || bad "cc45 $opt: exact's padding counted (its delay loop's php phx)"
done
sed -i 's/stack = 64, zp = 64/stack = 4/' "$TMP/sc.c"
$BIN/cc45 "$TMP/sc.c" -o "$TMP/sc.prg" 2> "$TMP/sc2.err" && bad "cc45: an __interrupt handler's stack over fails" || ok "cc45: an __interrupt handler's stack over fails"
has "cc45: an __interrupt handler's saves counted" "$TMP/sc2.err" "sc.c:3:1: error: __budget(stack = 4): its stack use is"

# --- a call's list: __sac_args' and __zp_args' time (#1181) ----------------
# Their loops run once a list entry and once an argument byte, the list after
# the jsr fixing both: the checker follows the helper's one path through the
# call's list. Against copies of the library's with .loopbound counts (a
# list of chars: each entry's longest way round is the one taken)
helper() {   # $1 the library's source, $2 its name, $3 the copy's name, $4 the entries
    sed -e "s/$2/$3/g" -e "s/^@param:/    .loopbound $(($4 + 1))\n@param:/" -e "s/^@byte:/    .loopbound 1\n@byte:/" \
        -e '/cc45.icallinfo/d' "$1"
}
helper lib/stdlib_asm/sac_args.s45 __sac_args sac_copy 3 > "$TMP/hs.s45"
helper lib/stdlib_asm/zp_args.s45 __zp_args zp_copy 3 > "$TMP/hz.s45"
cat > "$TMP/hl.s45" <<'EOF'
    .segment "code"
    .extern __sac_args
    .extern __zp_args
    .extern sac_copy
    .extern zp_copy
    proc _ls
    .global _ls
    .budget 0, 2000, 0, 0, 10, 1, "t.c"
    jsr __sac_args
    .byte 1
    .word $1234
    .byte 1
    .word $1236
    .byte 1
    .word $1238
    .byte 0
    inx
    rts
    endproc
    proc _cs
    .global _cs
    .budget 0, 2000, 0, 0, 20, 1, "t.c"
    jsr sac_copy
    inx
    rts
    endproc
    proc _lz
    .global _lz
    .budget 0, 2000, 0, 0, 30, 1, "t.c"
    jsr __zp_args
    .byte 1
    .word $1234
    .byte 1
    .word $1236
    .byte 1
    .word $1238
    .byte 0
    inx
    rts
    endproc
    proc _cz
    .global _cz
    .budget 0, 2000, 0, 0, 40, 1, "t.c"
    jsr zp_copy
    inx
    rts
    endproc
EOF
for f in hs hz hl; do $BIN/ca45 -c "$TMP/$f.s45" -o "$TMP/$f.o45" > /dev/null 2> "$TMP/$f.err" || { bad "ca45: $f.s45"; cat "$TMP/$f.err"; }; done
$BIN/ca45 -c lib/stdlib_asm/sac_args.s45 -o "$TMP/sa.o45" > /dev/null
$BIN/ca45 -c lib/stdlib_asm/zp_args.s45 -o "$TMP/za.o45" > /dev/null
if $BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/hl.prg" "$TMP/hl.o45" "$TMP/hs.o45" "$TMP/hz.o45" "$TMP/sa.o45" "$TMP/za.o45" > /dev/null 2> "$TMP/hl.err"
then ok "ln45: a call to __sac_args / __zp_args has a time"; else bad "ln45: a call to __sac_args / __zp_args has a time"; cat "$TMP/hl.err"; fi
cyc() { sed -n "s/^t.c:$1:1: note: __budget(cycles = 2000): the longest path takes \([0-9]*\) cycles.*/\1/p" "$TMP/hl.err"; }
for p in "10 20 __sac_args" "30 40 __zp_args"; do
    set -- $p
    a=$(cyc $1); b=$(cyc $2)
    [ -n "$a" ] && [ "$a" = "$b" ] && ok "$3's time through its list ($a cycles), as its copy's with .loopbound" ||
        bad "$3's time through its list ('$a'), as its copy's with .loopbound ('$b')"
done
# an entry of each size: the time grows with the bytes copied
sed -e '0,/\.byte 1/s//.byte 4/' "$TMP/hl.s45" > "$TMP/hm.s45"
$BIN/ca45 -c "$TMP/hm.s45" -o "$TMP/hm.o45" > /dev/null
$BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/hm.prg" "$TMP/hm.o45" "$TMP/hs.o45" "$TMP/hz.o45" "$TMP/sa.o45" "$TMP/za.o45" > /dev/null 2> "$TMP/hm.err"
m=$(sed -n 's/^t.c:10:1: note: __budget(cycles = 2000): the longest path takes \([0-9]*\) cycles.*/\1/p' "$TMP/hm.err")
[ -n "$m" ] && [ "$m" -gt "$(cyc 10)" ] && ok "__sac_args: a long's entry takes longer than a char's ($m)" ||
    bad "__sac_args: a long's entry takes longer than a char's ('$m')"
# a helper that does not return past its list: its time not known
cat > "$TMP/hf.s45" <<'EOF'
    .segment "code"
    proc __sac_args
    .global __sac_args
    rts
    endproc
EOF
sed -n '1,/endproc/p' "$TMP/hl.s45" | grep -v "__zp_args\|_copy" > "$TMP/hg.s45"
$BIN/ca45 -c "$TMP/hf.s45" -o "$TMP/hf.o45" > /dev/null
$BIN/ca45 -c "$TMP/hg.s45" -o "$TMP/hg.o45" > /dev/null
$BIN/ln45 -prg -t 2000 -o "$TMP/hg.prg" "$TMP/hg.o45" "$TMP/hf.o45" > /dev/null 2> "$TMP/hg.err" &&
    bad "ln45: a list helper that does not return past its list fails" || ok "ln45: a list helper that does not return past its list fails"
has "ln45: a list helper that does not return past its list" "$TMP/hg.err" \
    "t.c:10:1: error: __budget(cycles = 2000): a call's list: the helper does not return past it: its time is not known"
# cc45: a function in the stack convention (-fno-zpcall: __sac_args) and one
# whose parameters the ZP convention copies (__zp_args), with cycles
cat > "$TMP/la.c" <<'EOF'
static volatile unsigned char sink;
__attribute__((noinline)) static void clobber(void) { sink++; }
__budget(cycles = 3000) unsigned f(unsigned char c, unsigned w, unsigned long l) { return c + w + (unsigned)l; }
__budget(cycles = 3000) __attribute__((noinline)) unsigned sk(unsigned a, unsigned early, unsigned char b, unsigned long c) {
    unsigned e = early * 3;
    clobber();
    return a + b + (unsigned)c + e;
}
int main(void) { unsigned (*p)(unsigned char, unsigned, unsigned long) = f; return p(4, 5, 6) + sk(1, 2, 3, 4); }
EOF
for opt in "" "-fno-lto" "-Os" "-fno-zpcall" "-fno-zpcall -fno-lto" "-fno-zpcall -Os"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/la.c" -o "$TMP/la.prg" 2> "$TMP/la.err"; then ok "cc45 $opt: cycles through __sac_args / __zp_args"
    else bad "cc45 $opt: cycles through __sac_args / __zp_args"; grep error "$TMP/la.err" | head -3; fi
    n=$(grep -cE "la.c:[34]:1: note: __budget\(cycles = 3000\): the longest path takes [0-9]+ cycles" "$TMP/la.err")
    [ "$n" -eq 2 ] && ok "cc45 $opt: both budgets' times" || bad "cc45 $opt: both budgets' times ($n)"
done
$BIN/cc45 -fno-zpcall -Rbudget "$TMP/la.c" -o "$TMP/la.prg" 2> "$TMP/la.err"
grep -qE "la.c:3:1: note: .*\(entry: [0-9]{3}," "$TMP/la.err" && ok "cc45 -fno-zpcall: __sac_args' time in the entry's" ||
    bad "cc45 -fno-zpcall: __sac_args' time in the entry's"
sed -i 's/cycles = 3000) unsigned f/cycles = 300) unsigned f/' "$TMP/la.c"
$BIN/cc45 -fno-zpcall "$TMP/la.c" -o "$TMP/la.prg" 2> "$TMP/la2.err" && bad "cc45 -fno-zpcall: __sac_args' time over fails" ||
    ok "cc45 -fno-zpcall: __sac_args' time over fails"
grep -qE "la.c:3:1: error: __budget\(cycles = 300\): the longest path takes [0-9]+ cycles, [0-9]+ over" "$TMP/la2.err" &&
    ok "cc45 -fno-zpcall: __sac_args' time over" || { bad "cc45 -fno-zpcall: __sac_args' time over"; cat "$TMP/la2.err"; }

# --- total_bytes = n (#773) -----------------------------------------------
# The budget's code and every routine it reaches, shared or not, each once; a
# call outside the program (the ROM's) adds none. _f: jsr, jsr, jsr, inx, rts
# 11; _k 5 (its call of _g: counted once); _g 4. _h's block: jsr _k, sta 6
cat > "$TMP/tb.s45" <<'EOF'
    .segment "code"
    proc _g
    .global _g
    lda $1000
    rts
    endproc
    proc _k
    .global _k
    jsr _g
    inx
    rts
    endproc
    proc _f
    .global _f
    .budget 0, 0, 0, 0, 10, 1, "t.c", 0, 0, 20
    jsr _g
    jsr _k
    jsr $FFD2
    inx
    rts
    endproc
    proc _h
    .global _h
    lda #0
    .budget 1, 0, 0, 0, 20, 5, "t.c", 0, 0, 15
    jsr _k
    sta $1001
    .endbudget 1
    jsr _f
    rts
    endproc
EOF
if $BIN/ca45 -c -Rbudget "$TMP/tb.s45" -o "$TMP/tb.o45" > /dev/null 2> "$TMP/tb.err"; then ok "ca45: total_bytes met"
else bad "ca45: total_bytes met"; cat "$TMP/tb.err"; fi
has "ca45 total_bytes: a function's, a routine shared counted once, the ROM's none" "$TMP/tb.err" \
    "t.c:10:1: note: __budget(total_bytes = 20): its code and the routines it calls are 20 bytes (its own 11; _k 5, _g 4)"
has "ca45 total_bytes: a block's" "$TMP/tb.err" \
    "t.c:20:5: note: __budget(total_bytes = 15): its code and the routines it calls are 15 bytes (its own 6; _k 5, _g 4)"
sed -e 's/, 20$/, 19/' -e 's/0, 0, 15$/0, 0, 14/' "$TMP/tb.s45" > "$TMP/tb2.s45"
$BIN/ca45 -c "$TMP/tb2.s45" -o "$TMP/tb2.o45" > /dev/null 2> "$TMP/tb2.err" && bad "ca45: total_bytes over fails" || ok "ca45: total_bytes over fails"
has "ca45 total_bytes over" "$TMP/tb2.err" \
    "t.c:10:1: error: __budget(total_bytes = 19): its code and the routines it calls are 20 bytes, 1 over (its own 11; _k 5, _g 4)"
has "ca45 total_bytes over: a block's" "$TMP/tb2.err" \
    "t.c:20:5: error: __budget(total_bytes = 14): its code and the routines it calls are 15 bytes, 1 over"
# ln45: routines in another object, the list after a jsr __sac_args counted
# in the call's bytes (_sx: jsr 3, list 4, pha, jsr 3, pla, rts: 13)
sed -e 's/\.budget 0, 0, 0, 0, 70, 1, "t.c", 5, 4/.budget 0, 0, 0, 0, 70, 1, "t.c", 0, 0, 25/' "$TMP/sx.s45" > "$TMP/tx.s45"
$BIN/ca45 -c -Rbudget "$TMP/tx.s45" -o "$TMP/tx.o45" > /dev/null 2> "$TMP/tx.err" || { bad "ca45: total_bytes across objects"; cat "$TMP/tx.err"; }
hasnt "ca45: total_bytes across objects left to ln45" "$TMP/tx.err" "t.c:70:1"
if $BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/txy.prg" "$TMP/tx.o45" "$TMP/sy.o45" > /dev/null 2> "$TMP/txy.err"; then ok "ln45: total_bytes met links"
else bad "ln45: total_bytes met links"; cat "$TMP/txy.err"; fi
has "ln45 total_bytes: another object's routines, a call's list in its bytes" "$TMP/txy.err" \
    "t.c:70:1: note: __budget(total_bytes = 25): its code and the routines it calls are 25 bytes (its own 13; _sy 7, __sac_args 5)"
# (bytes = n: the list's bytes in the code's too; _ls: jsr 3, list 10, inx, rts)
$BIN/ln45 -prg -t 2000 -Rbudget -o "$TMP/hl.prg" "$TMP/hl.o45" "$TMP/hs.o45" "$TMP/hz.o45" "$TMP/sa.o45" "$TMP/za.o45" > /dev/null 2> "$TMP/hl.err"
grep -qE "^t.c:10:1: note: __budget\(cycles = 2000\): the longest path takes [0-9]+ cycles; its code is 15 bytes" "$TMP/hl.err" &&
    ok "bytes: a call's list counted in the code's bytes" || { bad "bytes: a call's list counted in the code's bytes"; grep "t.c:10:" "$TMP/hl.err"; }
# cc45: a library routine, a helper's list, putchar (the ROM's code: none), a
# block; a call through a pointer an error
cat > "$TMP/tt.c" <<'EOF'
#include <string.h>
#include <stdio.h>
unsigned char buf[16], c;
unsigned w;
static void leaf(void) { c++; }
__budget(total_bytes = 2000) void copier(unsigned n) { memcpy(buf, buf + 8, 8); w = n * w; leaf(); }
void blk(void) { __budget(total_bytes = 2000) { leaf(); w = w / c; } }
__budget(total_bytes = 400) void pr(void) { putchar('x'); }
int main(void) { copier(3); blk(); pr(); return 0; }
EOF
for opt in "" "-fno-lto" "-O0" "-Os" "-fno-zpcall" "-fno-zpcall -fno-lto"; do
    if $BIN/cc45 $opt -Rbudget "$TMP/tt.c" -o "$TMP/tt.prg" 2> "$TMP/tt.err"; then ok "cc45 $opt: total_bytes met"
    else bad "cc45 $opt: total_bytes met"; grep error "$TMP/tt.err" | head -3; fi
    grep -qE "tt.c:6:1: note: __budget\(total_bytes = 2000\): its code and the routines it calls are [0-9]+ bytes \(its own [0-9]+; .*_memcpy [0-9]+" "$TMP/tt.err" &&
        ok "cc45 $opt: total_bytes: a library routine's bytes" || { bad "cc45 $opt: total_bytes: a library routine's bytes"; grep "tt.c:6:1" "$TMP/tt.err"; }
    grep -qE "tt.c:7:18: note: __budget\(total_bytes = 2000\): its code and the routines it calls are [0-9]+ bytes \(its own [0-9]+; __divu16 [0-9]+" "$TMP/tt.err" &&
        ok "cc45 $opt: total_bytes: a block's" || { bad "cc45 $opt: total_bytes: a block's"; grep "tt.c:7:" "$TMP/tt.err"; }
    grep -qE "tt.c:8:1: note: __budget\(total_bytes = 400\): its code and the routines it calls are [0-9]+ bytes .*__chrout" "$TMP/tt.err" &&
        ok "cc45 $opt: total_bytes: putchar, its ROM call none" || { bad "cc45 $opt: total_bytes: putchar, its ROM call none"; grep "tt.c:8:" "$TMP/tt.err"; }
done
$BIN/cc45 -fno-zpcall -Rbudget "$TMP/tt.c" -o "$TMP/tt.prg" 2> "$TMP/tt.err"
grep -qE "tt.c:6:1: note: .*__sac_args [0-9]+" "$TMP/tt.err" && ok "cc45 -fno-zpcall: total_bytes: __sac_args counted" ||
    bad "cc45 -fno-zpcall: total_bytes: __sac_args counted"
sed -i 's/total_bytes = 400/total_bytes = 20/' "$TMP/tt.c"
$BIN/cc45 "$TMP/tt.c" -o "$TMP/tt.prg" 2> "$TMP/tt2.err" && bad "cc45: total_bytes over fails" || ok "cc45: total_bytes over fails"
grep -qE "tt.c:8:1: error: __budget\(total_bytes = 20\): its code and the routines it calls are [0-9]+ bytes, [0-9]+ over" "$TMP/tt2.err" &&
    ok "cc45: total_bytes over" || { bad "cc45: total_bytes over"; cat "$TMP/tt2.err"; }
cat > "$TMP/tp.c" <<'EOF'
unsigned char c;
static void leaf(void) { c++; }
void (*fp)(void) = leaf;
__budget(total_bytes = 400) void viap(void) { fp(); }
int main(void) { viap(); return 0; }
EOF
$BIN/cc45 "$TMP/tp.c" -o "$TMP/tp.prg" 2> "$TMP/tp.err" && bad "cc45: total_bytes through a pointer fails" || ok "cc45: total_bytes through a pointer fails"
has "cc45: total_bytes through a pointer" "$TMP/tp.err" \
    "tp.c:4:1: error: __budget(total_bytes = 400): a jump or call through a pointer: its size is not known"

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
__budget(stack = 0) void f(void) {}|stack = 1 to 65535, not 0
__budget(zp = 257) void f(void) {}|zp = 1 to 256, not 257
__budget(stack = 4, stack = 8) void f(void) {}|'stack' given twice
__budget(stack = 8, zp = 4, exact) void f(void) {}|exact pads to cycles = n and bytes = n; stack, zp and total_bytes are always the most
__budget(total_bytes = 0) void f(void) {}|total_bytes = 1 to 16777215, not 0
__budget(total_bytes = 8, exact) void f(void) {}|exact pads to cycles = n and bytes = n
__budget(bytes = 8, total_bytes = 8, total_bytes = 9) void f(void) {}|'total_bytes' given twice
EOF

echo ""
echo "test_budget: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
