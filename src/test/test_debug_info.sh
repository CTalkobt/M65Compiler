#!/bin/bash
# test_debug_info.sh — debug information (#202): in objects (stage 1:
# cc45's .dbg_var / .dbg_type directives, ca45's OPT_DEBUG_TYPES /
# OPT_DEBUG_VARS records, objdump45 -g; the program's code is the same with
# them) and the program's debug file (stage 2: ln45 -g / cc45 -g,
# <program>.dbg; test_xemu.sh checks its addresses against a running program)
cd "$(dirname "$0")/../.." || exit 1
T=build/test/debug_info
mkdir -p $T
passed=0
failed=0
pass() { passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

cat > $T/prog.c <<'EOF'
struct pt { int x; signed char y; unsigned flag : 1; struct pt *next; };
union u { long l; unsigned char b[4]; };
int counter;
static signed long total;
char name[8] = "lamb";
union u word;
float ratio;
int add(int x, int y) { int result = x + y; counter += result; return result; }
int sum(struct pt *p) { static int calls; int s = 0; calls++; while (p) { s += p->x; p = p->next; } return s; }
static int __attribute__((noinline)) first(struct pt q) { return q.x; }
int main(void) {
    struct pt a, b;
    a.x = add(1, 2); a.next = &b; b.x = 4; b.next = 0;
    total = sum(&a) + first(a);
    return (int)total;
}
EOF

# the records, both conventions: types, globals and statics, locals and
# parameters with a location each (no compiler temporaries)
for mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r name flags <<< "$mode"
    if ! ./bin/cc45 -O2 $flags -c $T/prog.c -o $T/prog_$name.o45 >/dev/null 2>&1; then
        fail "$name: cc45 -c"; continue
    fi
    ./bin/objdump45 -g $T/prog_$name.o45 > $T/g_$name.txt
    g=$T/g_$name.txt
    grep -qE '^    struct pt \(7 bytes\)' $g && grep -qE 'flag +\+3\.0\.1 +u16' $g &&
        grep -qE 'next +\+5 +\*struct:pt' $g && grep -qE '^    union u \(4 bytes\)' $g &&
        grep -qE 'b +\+0 +\[4\]char' $g && pass || fail "$name: types: $(sed -n '/Types:/,/Variables/p' $g)"
    grep -qE 'global +- +counter +u16 +seg:bss\+[0-9]+' $g && grep -qE 'static +- +total +s32 +seg:bss' $g &&
        grep -qE 'global +- +name +\[8\]char +seg:data' $g && grep -qE 'global +- +ratio +f40 +seg:bss' $g &&
        grep -qE 'static +_sum +calls +u16 +seg:bss' $g && pass || fail "$name: globals and statics"
    grep -qE 'param +_add +x +u16 +(zp:\$10|seg:bss)' $g && grep -qE 'param +_sum +p +\*struct:pt +(zp|seg)' $g &&
        grep -qE 'param +_first__prog +q +&struct:pt' $g && grep -qE 'local +_main +a +struct:pt +seg:bss' $g &&
        grep -qE 'local +_main +b +struct:pt +seg:bss' $g && pass || fail "$name: locals and parameters: $(sed -n '/Variables/,$p' $g)"
    ! grep -qE ' __[a-z]' <(sed -n '/Variables/,$p' $g) && pass || fail "$name: a compiler temporary is listed"
done

# ca45: a location of each kind; a long layout over several records
cat > $T/hand.s45 <<'EOF'
    .extern ext
    CONST = $1234
    .code
f:  rts
    .data
d0: .byte 0
d1: .word 0
    .bss
b0: .res 4
    .dbg_var "global - here u16 sym:d1"
    .dbg_var "global - there u8 sym:b0+2"
    .dbg_var "global - far u16 sym:ext+3"
    .dbg_var "global - fixed u16 sym:CONST"
    .dbg_var "global - gone u16 sym:nowhere"
    .dbg_var "local f n u8 zp:$30"
EOF
long="struct big 120"
for i in $(seq 0 39); do long="$long member_number_$i@$((i * 3)):u16"; done
echo "    .dbg_type \"$long\"" >> $T/hand.s45
if ./bin/ca45 -c $T/hand.s45 -o $T/hand.o45 >/dev/null 2>&1; then
    ./bin/objdump45 -g $T/hand.o45 > $T/hand.txt
    grep -qE 'here +u16 +seg:data\+1$' $T/hand.txt && grep -qE 'there +u8 +seg:bss\+2$' $T/hand.txt &&
        grep -qE 'far +u16 +imp:ext\+3$' $T/hand.txt && grep -qE 'fixed +u16 +abs:\$1234$' $T/hand.txt &&
        grep -qE 'gone +u16 +none$' $T/hand.txt && grep -qE 'f +n +u8 +zp:\$30$' $T/hand.txt &&
        pass || fail "ca45 locations: $(sed -n '/Variables/,$p' $T/hand.txt)"
    [ "$(grep -c 'member_number_' $T/hand.txt)" -eq 40 ] && grep -qE 'member_number_39 +\+117 +u16' $T/hand.txt &&
        [ "$(./bin/objdump45 -f $T/hand.o45 | grep -c 'option: DEBUG_TYPES')" -ge 2 ] &&
        pass || fail "a long layout over several records"
else
    fail "ca45 -c with .dbg_var / .dbg_type"
fi
printf '    .code\n    .dbg_var 5\n' > $T/bad.s45
./bin/ca45 -c $T/bad.s45 -o $T/bad.o45 2>&1 | grep -q "dbg_var needs a string" && pass || fail ".dbg_var without a string"

# the program is the same without them: the code of the linked program
# against one assembled from the same source with the directives taken out
# (cc45 --save-temps writes temp_<pid>.s45 in the current directory: $T's)
rm -f $T/temp_*.s45
(cd $T && ../../../bin/cc45 -O2 -c prog.c -o p1.o45 --save-temps >/dev/null 2>&1)
asm=$(ls -t $T/temp_*.s45 2>/dev/null | grep -v '\.trial' | head -1)
if [ -n "$asm" ]; then
    mv "$asm" $T/p1.s45
    grep -v '\.dbg_' $T/p1.s45 > $T/p0.s45
    ./bin/ca45 -c $T/p1.s45 -o $T/a1.o45 >/dev/null 2>&1 && ./bin/ca45 -c $T/p0.s45 -o $T/a0.o45 >/dev/null 2>&1 &&
        ./bin/ln45 -basic -o $T/a1.prg $T/a1.o45 lib/build/c45.lib >/dev/null 2>&1 &&
        ./bin/ln45 -basic -o $T/a0.prg $T/a0.o45 lib/build/c45.lib >/dev/null 2>&1 &&
        cmp -s $T/a1.prg $T/a0.prg && pass || fail "the program changes with the debug directives"
else
    fail "cc45 --save-temps kept no assembly"
fi

# the files given that are there, relative to $T (the examples/ ones only when the git
# submodule examples/ is checked out, #934; a skipped one is said)
examples_or_skip() {
    local f
    for f in "$@"; do
        if [ -f "$T/$f" ]; then echo "$f"     # (relative to $T, where cc45 runs)
        else echo "SKIP: $f (examples/ is empty: git submodule update --init examples)" >&2; fi
    done
}

# nor without the line info: ca45's passes look past .loc (a larger file:
# the examples, whose code has many places a .loc line falls in)
for src in $(examples_or_skip prog.c ../../../examples/c/forth/main.c ../../../examples/mega65/c/rogue/main.c); do
    rm -f $T/temp_*.s45
    (cd $T && ../../../bin/cc45 -O2 -I../../../lib/include -I$(dirname $src) -c $src -o l.o45 --save-temps >/dev/null 2>&1)
    asm=$(ls -t $T/temp_*.s45 2>/dev/null | grep -v '\.trial' | head -1)
    [ -n "$asm" ] || { fail "$src: cc45 --save-temps kept no assembly"; continue; }
    mv "$asm" $T/l1.s45
    grep -v '^[[:space:]]*\.loc[[:space:]]' $T/l1.s45 > $T/l0.s45
    ./bin/ca45 -c $T/l1.s45 -o $T/l1.o45 >/dev/null 2>&1 && ./bin/ca45 -c $T/l0.s45 -o $T/l0.o45 >/dev/null 2>&1 &&
        ./bin/ln45 -basic -o $T/l1.prg $T/l1.o45 lib/build/c45.lib >/dev/null 2>&1 &&
        ./bin/ln45 -basic -o $T/l0.prg $T/l0.o45 lib/build/c45.lib >/dev/null 2>&1 &&
        cmp -s $T/l1.prg $T/l0.prg && pass || fail "$(basename $(dirname $src))/$(basename $src): the code changes with the .loc lines"
done

# -Rcodegen: why each instruction ("  ; [CONST -> v3(...)]" comments) and
# the same object (the text passes look past the comments)
for src in $(examples_or_skip prog.c ../../../examples/c/forth/main.c ../../../examples/c/game_of_life/main.c); do
    rm -f $T/temp_*.s45
    (cd $T && ../../../bin/cc45 -O2 -I../../../lib/include -I$(dirname $src) -c $src -o r0.o45 >/dev/null 2>&1 &&
              ../../../bin/cc45 -O2 -Rcodegen -I../../../lib/include -I$(dirname $src) -c $src -o r1.o45 --save-temps >/dev/null 2>&1)
    asm=$(ls -t $T/temp_*.s45 2>/dev/null | grep -v '\.trial' | head -1)
    if [ -n "$asm" ] && grep -q '  ; \[CONST ' "$asm" && cmp -s $T/r0.o45 $T/r1.o45; then
        pass
    else
        fail "$(basename $(dirname $src))/$(basename $src): -Rcodegen annotates nothing or changes the code"
    fi
done

# a file whose functions have no variables (main() { puts(...); }): its
# functions in the .dbg all the same (only line info in the object), so a
# debugger can break on main
printf '#include <stdio.h>\nint main(void) {\n    puts("hi");\n    return 0;\n}\n' > $T/novars.c
./bin/cc45 -O2 -g $T/novars.c -o $T/novars.prg >/dev/null 2>&1 &&
    python3 -c "
import json, sys
d = json.load(open(sys.argv[1]))
sys.exit(0 if any(f['name'] == '_main' for f in d['functions']) else 1)" $T/novars.dbg && pass ||
    fail "a file without variables has no functions in its .dbg"

# an inlined call is its statement's line: line 5 (r = add(1, 2), add's
# body inlined in its place) has the code, add's line 2 none
printf 'int counter;\nstatic int add(int x, int y) { return x + y + counter; }\nint main(void) {\n    int r;\n    r = add(1, 2);\n    counter = r;\n    return r;\n}\n' > $T/inl.c
./bin/cc45 -O2 -c $T/inl.c -o $T/inl.o45 >/dev/null 2>&1 && ! ./bin/objdump45 -d $T/inl.o45 | grep -q "jsr.*_add" &&
    ./bin/ln45 -basic -g -o $T/inl.prg $T/inl.o45 lib/build/c45.lib >/dev/null 2>&1 &&
    python3 -c "
import json, sys
d = json.load(open(sys.argv[1]))
f = [i for i, n in enumerate(d['files']) if n.endswith('inl.c')][0]
at = {}
for l in d['lines']:
    if l[1] == f: at.setdefault(l[2], l[0])
sys.exit(0 if 5 in at and 2 not in at else 1)" $T/inl.dbg && pass || fail "an inlined call's code is not its line's"

# --- the program's debug file: ln45 -g / cc45 -g (stage 2) ---------------
jq() {   # $1 the file, $2 a Python expression over d (the JSON): true or not
    python3 -c "import json, sys; d = json.load(open(sys.argv[1])); sys.exit(0 if ($2) else 1)" "$1" 2>/dev/null
}
# ln45 -g next to the program; cc45 -g in a one-step build
if ./bin/ln45 -basic -g -o $T/prog.prg $T/prog_zp.o45 lib/build/c45.lib >/dev/null 2>&1 && [ -f $T/prog.dbg ] &&
   jq $T/prog.dbg "d['format'] == 'cc45-debug' and d['version'] == 1 and d['zp_page'] and
       {'_add', '_sum', '_main', '_first__prog'} <= {f['name'] for f in d['functions']} and
       any(v['name'] == 'counter' and v['location'] and 'addr' in v['location'] for v in d['variables']) and
       d['types']['struct:pt']['size'] == 7"; then pass; else fail "ln45 -g: $T/prog.dbg"; fi
rm -f $T/one.dbg
./bin/cc45 -O2 -g $T/prog.c -o $T/one.prg >/dev/null 2>&1 && [ -f $T/one.dbg ] && pass || fail "cc45 -g wrote no one.dbg"
./bin/cc45 -O2 $T/prog.c -o $T/two.prg >/dev/null 2>&1 && [ ! -f $T/two.dbg ] && pass || fail "a .dbg without -g"

# a dropped function (-ffunction-sections): not in the file, nor its variables
printf 'int used(int v) { static int seen; seen += v; return seen; }\nint unused(int v) { static int kept; kept += v; return kept * 3; }\nint main(void) { return used(4); }\n' > $T/gc.c
./bin/cc45 -O2 -ffunction-sections -g $T/gc.c -o $T/gc.prg >/dev/null 2>&1 &&
    jq $T/gc.dbg "'_used' in [f['name'] for f in d['functions']] and '_unused' not in [f['name'] for f in d['functions']] and
        any(v['name'] == 'seen' and v['location'] for v in d['variables']) and
        not any(v['scope'] == '_unused' for v in d['variables'])" && pass || fail "a dropped function in the debug file"

# a code overlay's functions and lines carry its name
printf '#pragma cc45 overlay(over)\nint far_add(int a, int b) { int c = a + b; return c * 2; }\n' > $T/ov.c
printf 'int far_add(int a, int b);\nint main(void) { return far_add(1, 2); }\n' > $T/ovmain.c
./bin/cc45 -O2 -c $T/ov.c -o $T/ov.o45 >/dev/null 2>&1 && ./bin/cc45 -O2 -c $T/ovmain.c -o $T/ovmain.o45 >/dev/null 2>&1 &&
    ./bin/ln45 -basic -g -o $T/ovp.prg $T/ovmain.o45 $T/ov.o45 lib/build/c45.lib >/dev/null 2>&1 &&
    jq $T/ovp.dbg "d['overlays'][0]['name'] == 'over' and
        [f['overlay'] for f in d['functions'] if f['name'] == '_far_add'] == ['over'] and
        any(len(l) > 3 and l[3] == 'over' for l in d['lines'])" && pass || fail "an overlay in the debug file"

# two files' different layouts of one struct name are kept apart
printf 'struct pt { int x; };\nstruct pt one;\nint get1(void) { return one.x; }\n' > $T/s1.c
printf 'struct pt { char a, b, c; };\nstruct pt two;\nint get1(void);\nint main(void) { return two.c + get1(); }\n' > $T/s2.c
./bin/cc45 -O2 -c $T/s1.c -o $T/s1.o45 >/dev/null 2>&1 && ./bin/cc45 -O2 -c $T/s2.c -o $T/s2.o45 >/dev/null 2>&1 &&
    ./bin/ln45 -basic -g -o $T/sp.prg $T/s2.o45 $T/s1.o45 lib/build/c45.lib >/dev/null 2>&1 &&
    jq $T/sp.dbg "[v['type'] for v in d['variables'] if v['name'] == 'two'] == ['struct:pt'] and
        [v['type'] for v in d['variables'] if v['name'] == 'one'] == ['struct:pt@1'] and
        d['types']['struct:pt']['size'] == 3 and d['types']['struct:pt@1']['size'] == 2" &&
    pass || fail "two layouts of one struct name"

# objdump45 -d of a program with a .dbg and no map: its functions and lines
rm -f $T/prog.map
./bin/objdump45 -d $T/prog.prg | grep -q "<_sum>:" && ./bin/objdump45 -d $T/prog.prg | grep -q "prog.c:9" &&
    pass || fail "objdump45 -d does not use the .dbg"

# --- basic45 -g: compiled BASIC (#1201) -------------------------------------
# the line table names the source lines (an #include'd file's too), the procs
# are functions (entered by a GOSUB), the variables have their source names
# and BASIC's types; the program is the same without -g
mkdir -p $T/bas
printf 'proc show(v)\n  print "value"; v\n  total = total + v\nendproc\n' > $T/bas/inc.bas
printf '#include "inc.bas"\n  score%% = 5\n  player$ = "ann"\n  dim grid(3, 4)\n  rate = 1.5\n  for i = 1 to 3\n    call show(i)\n  next\n  grid(1, 2) = rate\n  print player$; score%%; total\n  end\n' > $T/bas/prog.bas
B=../../../../bin/basic45
rm -f $T/bas/*.dbg
if (cd $T/bas && $B --compile -O2 -g prog.bas -o g.prg >/dev/null 2>&1) && [ -f $T/bas/g.dbg ]; then
    # (prog.bas's and inc.bas's lines; show holds inc.bas's body, none of prog.bas)
    jq $T/bas/g.dbg "(lambda p, i: {l[2] for l in d['lines'] if l[1] == p} >= {2, 3, 5, 6, 7, 9, 10} and
        {l[2] for l in d['lines'] if l[1] == i} >= {2, 3, 4} and
        any(x['name'] == 'show' and x.get('entry') == 'gosub' and
            all(x['start'] <= l[0] < x['end'] for l in d['lines'] if l[1] == i and l[2] in (2, 3)) and
            not any(x['start'] <= l[0] < x['end'] for l in d['lines'] if l[1] == p) for x in d['functions']) and
        '_main' in [x['name'] for x in d['functions']])(d['files'].index('prog.bas'),
        [k for k, n in enumerate(d['files']) if n.endswith('inc.bas')][0])" &&
        pass || fail "basic45 --compile -g: the lines and functions of $T/bas/g.dbg"
    jq $T/bas/g.dbg "{(v['name'], v['type']) for v in d['variables'] if v['scope'] is None and v['location']} >=
        {('score%', 's16'), ('player\$', 'bstr'), ('grid()', 'barr:f40'), ('rate', 'f40'), ('total', 'f40'), ('v', 's16')}" &&
        pass || fail "basic45 --compile -g: the variables of $T/bas/g.dbg"
else
    fail "basic45 --compile -g wrote no g.dbg"
fi
(cd $T/bas && $B --compile -O2 prog.bas -o n.prg >/dev/null 2>&1) && [ ! -f $T/bas/n.dbg ] && cmp -s $T/bas/g.prg $T/bas/n.prg &&
    pass || fail "basic45 --compile: the program changes with -g (or a .dbg without it)"
# --keep-names: the names as written; --bank=4: the strings and arrays there
(cd $T/bas && $B --compile -O2 -g --keep-names --bank=4 prog.bas -o k.prg >/dev/null 2>&1) &&
    jq $T/bas/k.dbg "{(v['name'], v['type']) for v in d['variables'] if v['scope'] is None} >=
        {('score%', 's16'), ('player\$', 'bstr@4'), ('grid()', 'barr@4:f40')}" &&
    pass || fail "basic45 --compile -g --keep-names --bank=4: $T/bas/k.dbg"
# a compiled proc in an interpreted program: its lines, itself and its variables
printf 'start: n = 5\n  call tri(n) to t\n  print "sum ="; t\n  end\nproc tri(m) compiled\n  zsum = 0\n  for j = 1 to m : zsum = zsum + j : next\n  return zsum\nendproc\n' > $T/bas/mix.bas
(cd $T/bas && $B -O2 mix.bas -o mixn.prg >/dev/null 2>&1) && [ ! -f $T/bas/mixn.dbg ] &&
    (cd $T/bas && $B -O2 -g mix.bas -o mix.prg >/dev/null 2>&1) && cmp -s $T/bas/mix.prg $T/bas/mixn.prg &&
    jq $T/bas/mix.dbg "{l[2] for l in d['lines'] if d['files'][l[1]] == 'mix.bas'} >= {6, 7, 8} and
        not any(d['files'][l[1]] == 'mix.bas' and l[2] < 5 for l in d['lines']) and
        any(f['name'] == 'tri' and f.get('entry') == 'gosub' for f in d['functions']) and
        {(v['name'], v['type']) for v in d['variables'] if v['scope'] is None} >= {('zsum', 'f40'), ('m', 'f40')}" &&
    pass || fail "basic45 -g, a compiled proc: $T/bas/mix.dbg"
# --link: the C code's debug information
printf 'unsigned int twice(unsigned char a) {\n    unsigned int r = a * 2;\n    return r;\n}\n' > $T/bas/twice.c
printf '  sys {twice}, 21 : rreg lo, hi\n  print lo + 256 * hi\n' > $T/bas/link.bas
(cd $T/bas && $B -O2 -g --link twice.c link.bas -o link.prg >/dev/null 2>&1) &&
    jq $T/bas/link.dbg "'_twice' in [f['name'] for f in d['functions']] and any(f.endswith('twice.c') for f in d['files'])" &&
    pass || fail "basic45 -g --link: $T/bas/link.dbg"
# -g with nothing linked (a BASIC program for the interpreter): a warning, no .dbg
printf '  print "hi"\n' > $T/bas/plain.bas
(cd $T/bas && $B -g plain.bas -o plain.prg 2>&1 | grep -q "warning: -g needs --compile") && [ -f $T/bas/plain.prg ] &&
    [ ! -f $T/bas/plain.dbg ] &&
    pass || fail "basic45 -g without a link: no warning, or a .dbg"

echo "debug info tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
