#!/usr/bin/env bash
# test_lto.sh — link-time code generation (#1051, #1052): cc45 writes the
# module's IR in the object (OPT_IR, on from -O1); ln45 generates its code
# again from it with the base-page blocks chosen for the program linked.
# That choice is --zp-plan-out's greedy pass, so a program built with LTO is
# byte for byte the two-pass plan build (-fno-lto, ln45 --zp-plan-out, then
# cc45 -fzp-plan): the check that the IR record holds everything (a field the
# serializer misses makes some program differ) and that the choice is the plan's.
#   - the xemu test programs, both conventions, built both ways (a fixed third
#     of them; --all: every one); at -Os a ninth of them and the __inline_var
#     ones (ca45's -Os choices in the record's assembler options, #1206)
#   - a mixed link: an LTO object, a -fno-lto one, an LTO library member; -O0
#   - ln45 --no-lto; a record of another toolchain build (a warning, the
#     machine code linked); a damaged record (an error); nm45 on an LTO object
#   - calls between the conventions (B6): no thunk when the caller has IR
cd "$(dirname "$0")/../.." || exit 1
BIN=./bin
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
passed=0
failed=0
ok() { echo "SUCCESS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }

# --- the test programs both ways ------------------------------------------
all=0
[ "$1" = "--all" ] && all=1
export BIN TMP
one() {   # source, convention[, level]: SAME / DIFF / NOPLAN (the plan build's first link fails) / (both fail: nothing)
          # / CONV (different: the plan build bridges a call with a thunk, which LTO makes directly, B6)
    local src=$1 conv=$2 opt=${3:--O2} fl=""
    local b; b=$(basename "$src" .c)_$conv${3:+_$3}
    [ "$conv" = stack ] && fl="-fno-zpcall"
    $BIN/cc45 $opt $fl "$src" -o "$TMP/$b.l.prg" >/dev/null 2>&1; local rl=$?
    $BIN/cc45 $opt -fno-lto $fl "$src" -o "$TMP/$b.0.prg" "-Wl,--zp-plan-out=$TMP/$b.plan" >/dev/null 2>&1
    $BIN/cc45 $opt -fno-lto $fl "-fzp-plan=$TMP/$b.plan" "$src" -o "$TMP/$b.p.prg" -Wl,-v >"$TMP/$b.p.log" 2>&1; local rp=$?
    if [ $rl -ne 0 ] && [ $rp -ne 0 ]; then return 0; fi
    if [ ! -s "$TMP/$b.plan" ]; then echo "NOPLAN $b"
    elif [ $rl -ne $rp ]; then echo "EXIT $b (LTO $rl, plan $rp)"
    elif cmp -s "$TMP/$b.l.prg" "$TMP/$b.p.prg"; then echo "SAME $b"
    elif grep -q 'calling convention mismatch' "$TMP/$b.p.log"; then echo "CONV $b"
    else echo "DIFF $b"; fi
    rm -f "$TMP/$b.l.prg" "$TMP/$b.0.prg" "$TMP/$b.p.prg" "$TMP/$b.plan" "$TMP/$b.p.log"
}
export -f one
ls src/test-resources/*_xemu.c | awk -v all=$all 'all || NR % 3 == 0' |
    while read -r f; do echo "$f zp"; echo "$f stack"; done |
    xargs -P "${TEST_JOBS:-$(nproc)}" -L1 bash -c 'one "$0" "$1"' > "$TMP/progs.txt"
same=$(grep -c '^SAME' "$TMP/progs.txt")
conv=$(grep -c '^CONV' "$TMP/progs.txt")
if [ "$same" -gt 100 ] && ! grep -qv '^SAME\|^NOPLAN\|^CONV' "$TMP/progs.txt"; then
    ok "LTO: $same test programs byte-identical to the two-pass base-page plan build ($conv without the plan build's thunks)"
else
    bad "LTO: programs that differ from the plan build ($same identical): $(grep -v '^SAME\|^NOPLAN\|^CONV' "$TMP/progs.txt" | head -5 | tr '\n' ' ')"
fi
# -Os (#1206): ca45's choices of code size over speed (loop registers) made
# alike in ln45's assembly of the code generated at the link
{ ls src/test-resources/*_xemu.c | awk -v all=$all 'all || NR % 9 == 4'
  echo src/test-resources/test_inline_imm_xemu.c; echo src/test-resources/test_inline_var_xemu.c; } | sort -u |
    while read -r f; do echo "$f zp -Os"; echo "$f stack -Os"; done |
    xargs -P "${TEST_JOBS:-$(nproc)}" -L1 bash -c 'one "$0" "$1" "$2"' > "$TMP/progs_os.txt"
same=$(grep -c '^SAME' "$TMP/progs_os.txt")
if [ "$same" -gt 30 ] && grep -q '^SAME test_inline_imm_xemu_zp_-Os$' "$TMP/progs_os.txt" &&
   grep -q '^SAME test_inline_var_xemu_stack_-Os$' "$TMP/progs_os.txt" && ! grep -qv '^SAME\|^NOPLAN\|^CONV' "$TMP/progs_os.txt"; then
    ok "LTO -Os (#1206): $same test programs byte-identical to the -fno-lto plan build"
else
    bad "LTO -Os (#1206): programs that differ from the plan build ($same identical): $(grep -v '^SAME\|^NOPLAN\|^CONV' "$TMP/progs_os.txt" | head -5 | tr '\n' ' ')"
fi

# --- a mixed link ------------------------------------------------------------
# (zp_plan_warn's two files: many functions with base-page blocks)
D=src/test-resources/zp_plan_warn
$BIN/cc45 -O2 -fno-lto -c $D/p1.c -o "$TMP/p1.o45" 2>/dev/null &&
$BIN/cc45 -O2 -fno-lto -c $D/shared.c -o "$TMP/sh.o45" 2>/dev/null &&
$BIN/cc45 -O2 -c $D/p1.c -o "$TMP/p1l.o45" 2>/dev/null &&
$BIN/cc45 -O2 -c $D/shared.c -o "$TMP/shl.o45" 2>/dev/null &&
$BIN/cc45 -O0 -c $D/shared.c -o "$TMP/sh0.o45" 2>/dev/null &&
$BIN/ar45 c "$TMP/shl.lib" "$TMP/shl.o45" >/dev/null &&
$BIN/ln45 -basic -o "$TMP/m_n.prg" "$TMP/p1.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>&1 &&
$BIN/ln45 -v -basic -o "$TMP/m_a.prg" "$TMP/p1l.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_a.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_b.prg" "$TMP/p1.o45" "$TMP/shl.lib" lib/build/c45.lib >/dev/null 2>"$TMP/m_b.log" &&
$BIN/ln45 -v --no-lto -basic -o "$TMP/m_c.prg" "$TMP/p1l.o45" "$TMP/shl.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_c.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_d.prg" "$TMP/p1l.o45" "$TMP/sh0.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_d.log" &&
$BIN/ln45 -v -basic -o "$TMP/m_e.prg" "$TMP/p1l.o45" "$TMP/shl.o45" lib/build/c45.lib >/dev/null 2>"$TMP/m_e.log"
if [ $? -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/m_c.prg" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_a.log" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_b.log" &&
   grep -q "link-time code generation: 1 object" "$TMP/m_d.log" &&
   grep -q "link-time code generation: 2 object" "$TMP/m_e.log" &&
   ! grep -q "link-time code generation" "$TMP/m_c.log" &&
   ! grep -q "OPT_IR\|IR45" "$TMP/sh0.o45" && grep -q "IR45" "$TMP/shl.o45" &&
   [ "$(stat -c %s "$TMP/m_e.prg")" -lt "$(stat -c %s "$TMP/m_n.prg")" ]; then
    ok "ln45: LTO objects, -fno-lto and -O0 ones and an LTO library member link together; --no-lto links the machine code; the program is smaller"
else
    bad "ln45: mixed link: $(cat "$TMP"/m_*.log | grep -i 'lto\|error' | head -3)"
fi
if $BIN/cc45 -O0 -flto -c $D/shared.c -o "$TMP/w.o45" 2>&1 | grep -q "warning: -flto has no effect at -O0" &&
   $BIN/cc45 -O2 -fzp-locals-max=8 -c $D/shared.c -o "$TMP/w.o45" 2>&1 |
       grep -q "warning: -fzp-locals-max has no effect with LTO" &&
   [ -z "$($BIN/cc45 -O2 -fno-lto -fzp-locals-max=8 -c $D/shared.c -o "$TMP/w.o45" 2>&1)" ]; then
    ok "cc45: -flto at -O0 and -fzp-locals-max with LTO warn"
else
    bad "cc45: the LTO option warnings"
fi

# --- a record of another build, a damaged one --------------------------------
# (the IR stream starts "IR45", a format byte, the string count, then the first
# string: the build id; one of its digits changed / the magic changed)
patch() {   # in, out, what
    python3 - "$1" "$2" "$3" <<'PYEOF'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
i = d.find(b'IR45')
if sys.argv[3] == 'magic':
    d[i + 3] = ord('6')
else:
    j = i + 4 + 1          # after the magic and the format (one byte)
    while d[j] & 0x80: j += 1
    j += 1                 # after the string count
    while d[j] & 0x80: j += 1
    j += 1                 # after the build id's length: its first character
    d[j] = ord('1') if d[j] != ord('1') else ord('2')
open(sys.argv[2], 'wb').write(d)
PYEOF
}
patch "$TMP/p1l.o45" "$TMP/p1o.o45" id
patch "$TMP/p1l.o45" "$TMP/p1d.o45" magic
$BIN/ln45 -basic -o "$TMP/o.prg" "$TMP/p1o.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/o.log"
ro=$?
$BIN/ln45 -basic -o "$TMP/d.prg" "$TMP/p1d.o45" "$TMP/sh.o45" lib/build/c45.lib >/dev/null 2>"$TMP/d.log"
rd=$?
if [ $ro -eq 0 ] && cmp -s "$TMP/m_n.prg" "$TMP/o.prg" &&   # (its machine code: the -fno-lto build's)
   grep -q "1 object (.*p1o.o45) carries IR from another build of the toolchain" "$TMP/o.log" &&
   [ $rd -ne 0 ] && grep -q "p1d.o45: the IR record cannot be read: not an IR record" "$TMP/d.log"; then
    ok "ln45: a record of another toolchain build links the machine code (a warning); a damaged one is an error"
else
    bad "ln45: other build ($ro) / damaged record ($rd): $(cat "$TMP/o.log" "$TMP/d.log" | head -3)"
fi

# --- calls between conventions (B6, #1055) ----------------------------------
# lto_conv: zp.c (ZP) and stack.c (-fno-zpcall) call each other ten times.
# Both with IR: every call in the callee's convention, no thunk (--no-thunks
# links); the report lists them. stack.c without IR: its three calls into zp.c
# keep their thunks (--no-thunks fails), main's seven need none
C=src/test-resources/lto_conv
conv_run() {   # prg -> the results at $C0C0 (xemu), or "" without xemu
    command -v xemu-xmega65 >/dev/null || return 0
    rm -f "$TMP/conv.mem"
    timeout 20 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/conv.mem" -prg "$1" \
        </dev/null >/dev/null 2>&1
    od -An -tx1 -j $((0xC0C0)) -N 7 "$TMP/conv.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //'
}
LIB=lib/build/c45.lib
if $BIN/cc45 -O2 -c $C/zp.c -o "$TMP/cz.o45" && $BIN/cc45 -O2 -fno-zpcall -c $C/stack.c -o "$TMP/cs.o45" &&
   $BIN/cc45 -O2 -fno-lto -fno-zpcall -c $C/stack.c -o "$TMP/cs0.o45"; then
    if $BIN/ln45 -basic --no-thunks --lto-report="$TMP/conv.rep" -o "$TMP/conv.prg" "$TMP/cz.o45" "$TMP/cs.o45" $LIB \
            > "$TMP/conv.log" 2>&1 &&
       grep -q "^# calls made in the callee's calling convention (no thunk): 10$" "$TMP/conv.rep" &&
       grep -q '^call _s_back -> _z_add  (ZP convention)$' "$TMP/conv.rep" &&
       grep -q '^call _main -> _s_long  (stack convention)$' "$TMP/conv.rep"; then
        ok "B6: both objects with IR: the ten calls in the callee's convention, no thunk (--no-thunks links)"
    else
        bad "B6: both with IR: $(cat "$TMP/conv.log" | head -3) $(grep '^#\|^call' "$TMP/conv.rep" 2>/dev/null | tail -3)"
    fi
    r=$(conv_run "$TMP/conv.prg")
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 01 aa" ]; then ok "B6: lto_conv's results${r:+ (xemu)}"
    else bad "B6: lto_conv's results: $r"; fi
    $BIN/ln45 -basic --no-thunks -o "$TMP/conv0.prg" "$TMP/cz.o45" "$TMP/cs0.o45" $LIB > "$TMP/conv0.log" 2>&1
    r0=$?
    if [ $r0 -ne 0 ] && grep -q "calling convention mismatch: '_s_back' calls '_z_add'" "$TMP/conv0.log" &&
       ! grep -q "'_main' calls" "$TMP/conv0.log" &&
       $BIN/ln45 -basic --lto-report="$TMP/conv0.rep" -o "$TMP/conv0.prg" "$TMP/cz.o45" "$TMP/cs0.o45" $LIB \
            > /dev/null 2>&1 &&
       grep -q "^# calls made in the callee's calling convention (no thunk): 7$" "$TMP/conv0.rep"; then
        ok "B6: stack.c without IR keeps its calls' thunks; main's seven calls need none"
    else
        bad "B6: mixed link (--no-thunks exit $r0): $(head -3 "$TMP/conv0.log")"
    fi
    r=$(conv_run "$TMP/conv0.prg")
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 01 aa" ]; then ok "B6: the mixed link's results${r:+ (xemu)}"
    else bad "B6: the mixed link's results: $r"; fi
else
    bad "B6: lto_conv does not compile"
fi

# --- inlining across files (B7, #1056) ------------------------------------------
# lto_inline: main.c calls lib.c's functions. cc45's rule for inlining in its
# own file (Function::inlineCandidate, -fmax-inline-ir-size) applies across
# files at link time: clampc, twice, count, pick, widen are inlined into main;
# get_shelf_x (a global struct's member, @_shelf+3) too; get_hidden (a
# file-static), get_hidden_field (a file-static struct's member, @_closet+2,
# #1084), next_id (a static local) and weak_one (weak) are not. With -fno-inline-small-functions on main.c nothing is. Both conventions,
# and a ZP callee inlined into stack-convention code
C=src/test-resources/lto_inline
inl_run() {   # prg -> the results at $C0C0 (xemu), or "" without xemu
    command -v xemu-xmega65 >/dev/null || return 0
    rm -f "$TMP/inl.mem"
    timeout 20 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/inl.mem" -prg "$1" \
        </dev/null >/dev/null 2>&1
    od -An -tx1 -j $((0xC0C0)) -N 9 "$TMP/inl.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //'
}
for im in "zp||" "stack|-fno-zpcall|-fno-zpcall" "mixed||-fno-zpcall"; do
    IFS='|' read -r iname lflags mflags <<< "$im"
    if $BIN/cc45 -O2 $lflags -c $C/lib.c -o "$TMP/il.o45" && $BIN/cc45 -O2 $mflags -c $C/main.c -o "$TMP/im.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/inl.rep" -o "$TMP/inl.prg" "$TMP/il.o45" "$TMP/im.o45" $LIB > "$TMP/inl.log" 2>&1 &&
       grep -q '^# calls inlined from another object: 7$' "$TMP/inl.rep" &&
       grep -q '^inline _clampc into _main$' "$TMP/inl.rep" && grep -q '^inline _widen into _main$' "$TMP/inl.rep" &&
       grep -q '^inline _get_shelf_x into _main$' "$TMP/inl.rep" &&
       ! grep -q '^inline _\(get_hidden\|get_hidden_field\|next_id\|weak_one\) ' "$TMP/inl.rep"; then
        ok "B7 ($iname): six small functions of lib.c inlined into main.c's code, the other four not (#1084: a static struct's member)"
    else
        bad "B7 ($iname): $(head -3 "$TMP/inl.log") $(sed -n '/inlined from/,$p' "$TMP/inl.rep" 2>/dev/null | head -4)"
    fi
    r=$(inl_run "$TMP/inl.prg")
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 01 01 01 aa" ]; then ok "B7 ($iname): lto_inline's results${r:+ (xemu)}"
    else bad "B7 ($iname): lto_inline's results: $r"; fi
done
if $BIN/cc45 -O2 -c $C/lib.c -o "$TMP/il.o45" && $BIN/cc45 -O2 -fno-inline-small-functions -c $C/main.c -o "$TMP/im0.o45" &&
   $BIN/ln45 -basic --lto-report="$TMP/inl0.rep" -o "$TMP/inl0.prg" "$TMP/il.o45" "$TMP/im0.o45" $LIB > /dev/null 2>&1 &&
   grep -q '^# calls inlined from another object: 0$' "$TMP/inl0.rep"; then
    ok "B7: main.c with -fno-inline-small-functions: nothing inlined into it"
else
    bad "B7: -fno-inline-small-functions: $(sed -n '/inlined from/,$p' "$TMP/inl0.rep" 2>/dev/null | head -3)"
fi

# -Os (#1086): ln45 inlines into an -Os object only where its code is no
# larger (measured, both ways). lto_inline_os: wait_frame's 17 calls stay
# calls (the report says so, 153 bytes more inlined); the program is no larger
# than without LTO; at -O2 they are inlined. lto_inline at -Os: what makes the
# code smaller is still inlined, the program smaller than without LTO, its
# results right
C=src/test-resources/lto_inline_os
if $BIN/cc45 -Os -c $C/lib.c -o "$TMP/os_l.o45" && $BIN/cc45 -Os -c $C/main.c -o "$TMP/os_m.o45" &&
   $BIN/ln45 -basic --lto-report="$TMP/os.rep" -o "$TMP/os.prg" "$TMP/os_m.o45" "$TMP/os_l.o45" $LIB >/dev/null 2>&1 &&
   $BIN/ln45 -basic --no-lto -o "$TMP/os0.prg" "$TMP/os_m.o45" "$TMP/os_l.o45" $LIB >/dev/null 2>&1 &&
   [ "$(stat -c%s "$TMP/os.prg")" -le "$(stat -c%s "$TMP/os0.prg")" ] &&
   grep -q '^# calls inlined from another object: 0$' "$TMP/os.rep" &&
   grep -Eq '^keep the calls of _wait_frame in .*os_m\.o45 \(-Os: inlined, [0-9]+ bytes more\)$' "$TMP/os.rep"; then
    ok "B7 -Os (#1086): 17 calls of a small function kept, the program no larger than without LTO, the report says why"
else
    bad "B7 -Os (#1086): $(stat -c%s "$TMP/os.prg" 2>/dev/null) vs $(stat -c%s "$TMP/os0.prg" 2>/dev/null) bytes; $(grep -E 'inlined from|^keep' "$TMP/os.rep" 2>/dev/null | head -3)"
fi
# #1104: the report's last lines, the work done (the size trials counted) and its time
if grep -Eq '^# work: 2 object\(s\) with IR, their code generated [0-9]+ time\(s\) in [1-9] base-page round\(s\), [1-9][0-9]* more to measure -Os inlining( \(linked as cc45 made them: nothing chosen changes their code\))?$' "$TMP/os.rep" &&
   tail -1 "$TMP/os.rep" | grep -Eq '^time: [0-9]+\.[0-9]{3} s generating and assembling, [0-9]+\.[0-9]{3} s in link-time code generation$'; then
    ok "--lto-report (#1104): the code generated, the -Os size trials and the time"
else
    bad "--lto-report (#1104): $(tail -2 "$TMP/os.rep" 2>/dev/null | tr '\n' '|')"
fi
if $BIN/cc45 -O2 -c $C/lib.c -o "$TMP/o2_l.o45" && $BIN/cc45 -O2 -c $C/main.c -o "$TMP/o2_m.o45" &&
   $BIN/ln45 -basic --lto-report="$TMP/o2.rep" -o "$TMP/o2.prg" "$TMP/o2_m.o45" "$TMP/o2_l.o45" $LIB >/dev/null 2>&1 &&
   grep -q '^# calls inlined from another object: 17$' "$TMP/o2.rep"; then
    ok "B7 -O2 (#1086): the same 17 calls inlined (no size check below -Os)"
else
    bad "B7 -O2 (#1086): $(grep 'inlined from' "$TMP/o2.rep" 2>/dev/null)"
fi
C=src/test-resources/lto_inline
if $BIN/cc45 -Os -c $C/lib.c -o "$TMP/ios_l.o45" && $BIN/cc45 -Os -c $C/main.c -o "$TMP/ios_m.o45" &&
   $BIN/ln45 -basic --lto-report="$TMP/ios.rep" -o "$TMP/ios.prg" "$TMP/ios_l.o45" "$TMP/ios_m.o45" $LIB >/dev/null 2>&1 &&
   $BIN/ln45 -basic --no-lto -o "$TMP/ios0.prg" "$TMP/ios_l.o45" "$TMP/ios_m.o45" $LIB >/dev/null 2>&1 &&
   [ "$(stat -c%s "$TMP/ios.prg")" -lt "$(stat -c%s "$TMP/ios0.prg")" ] &&
   grep -q '^inline _' "$TMP/ios.rep" && grep -q '^keep the calls of ' "$TMP/ios.rep"; then
    ok "B7 -Os (#1086): lto_inline: the inlines that save bytes kept, the others not; the program smaller than without LTO"
else
    bad "B7 -Os lto_inline (#1086): $(stat -c%s "$TMP/ios.prg" 2>/dev/null) vs $(stat -c%s "$TMP/ios0.prg" 2>/dev/null); $(grep -E 'inlined from|^inline|^keep' "$TMP/ios.rep" 2>/dev/null | tr '\n' ' ')"
fi
r=$(inl_run "$TMP/ios.prg")
if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 01 01 01 aa" ]; then ok "B7 -Os (#1086): lto_inline's results${r:+ (xemu)}"
else bad "B7 -Os (#1086): lto_inline's results: $r"; fi

# --- call cycles across files under static allocation (B5, #1054) --------------
# lto_cycle: a.c and b.c call each other in cycles (even / odd, locals kept
# across the calls, a three-function cycle) without #pragma cc45 recurse.
# With IR, ln45 gives the cycles' seven functions stack frames (leaf_sum, on
# no cycle, keeps static allocation); without it the link is today's error,
# and with b.c's IR only, b.c's functions on the cycles still are
C=src/test-resources/lto_cycle
for cy in "zp||c45.lib" "stack|-fno-zpcall|c45_stack.lib" "noinline|-fno-inline-small-functions|c45.lib"; do
    IFS='|' read -r cname cflags clib <<< "$cy"
    if $BIN/cc45 -O2 $cflags -c $C/a.c -o "$TMP/ya.o45" && $BIN/cc45 -O2 $cflags -c $C/b.c -o "$TMP/yb.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/cyc.rep" -o "$TMP/cyc.prg" "$TMP/ya.o45" "$TMP/yb.o45" lib/build/$clib \
            > "$TMP/cyc.log" 2>&1 &&
       grep -q '^# functions on a call cycle across objects, given a stack frame: 7$' "$TMP/cyc.rep" &&
       ! grep -q '^frame _leaf_sum$' "$TMP/cyc.rep"; then
        ok "B5 ($cname): the cycles' seven functions given frames; the link succeeds"
    else
        bad "B5 ($cname): $(head -3 "$TMP/cyc.log") $(sed -n '/given a stack frame/,$p' "$TMP/cyc.rep" 2>/dev/null | head -2)"
    fi
    rm -f "$TMP/cyc.mem"
    r=""
    if command -v xemu-xmega65 >/dev/null; then
        timeout 20 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/cyc.mem" \
            -prg "$TMP/cyc.prg" </dev/null >/dev/null 2>&1
        r=$(od -An -tx1 -j $((0xC0C0)) -N 5 "$TMP/cyc.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //')
    fi
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 aa" ]; then ok "B5 ($cname): lto_cycle's results${r:+ (xemu)}"
    else bad "B5 ($cname): lto_cycle's results: $r"; fi
done
if $BIN/cc45 -O2 -fno-lto -c $C/a.c -o "$TMP/ya0.o45" && $BIN/cc45 -O2 -fno-lto -c $C/b.c -o "$TMP/yb0.o45" &&
   ! $BIN/ln45 -basic -o "$TMP/cyc0.prg" "$TMP/ya0.o45" "$TMP/yb0.o45" $LIB > "$TMP/cyc0.log" 2>&1 &&
   grep -q "'_is_even' uses static allocation but is recursive" "$TMP/cyc0.log" &&
   ! $BIN/ln45 -basic -o "$TMP/cyc1.prg" "$TMP/ya0.o45" "$TMP/yb.o45" $LIB > "$TMP/cyc1.log" 2>&1 &&
   grep -q "'_is_even' uses static allocation but is recursive" "$TMP/cyc1.log" &&
   ! grep -q "'_is_odd' uses static allocation" "$TMP/cyc1.log"; then
    ok "B5: without IR the cycles are the link's error; with b.c's IR only, a.c's functions still are"
else
    bad "B5: without IR: $(head -2 "$TMP/cyc0.log") / $(head -2 "$TMP/cyc1.log")"
fi

# --- cycles given frames with an interrupt and overlaid storage (#1103) ----------
# lto_isr: a raster __interrupt handler runs a.c / b.c's is_even / is_odd cycle
# (frames, B5) while the main program is in it, and has b.c's twice inlined
# (B7); outer (static allocation) keeps an array across a call through the
# cycle into mix (static allocation): not overlaid. -DISR_LEAF: the handler
# also runs down_a's cycle, its leaf_sum inlined: it links and runs. ISR_MIX:
# the handler reaches mix through the cycle: the link's error. (The handler
# multiplies while the main program does: #1108's math unit save.)
C=src/test-resources/lto_isr
for iv in "zp||c45.lib" "stack|-fno-zpcall|c45_stack.lib" "leaf|-DISR_LEAF|c45.lib"; do
    IFS='|' read -r iname iflags ilib <<< "$iv"
    bflags=$iflags; [ "$iname" = leaf ] && bflags=""
    if $BIN/cc45 -O2 $iflags -c $C/a.c -o "$TMP/ia.o45" && $BIN/cc45 -O2 $bflags -c $C/b.c -o "$TMP/ib.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/isr.rep" -o "$TMP/isr.prg" "$TMP/ia.o45" "$TMP/ib.o45" lib/build/$ilib \
            > "$TMP/isr.log" 2>&1 &&
       grep -q '^frame _is_even$' "$TMP/isr.rep" && grep -q '^frame _is_odd$' "$TMP/isr.rep" &&
       grep -q '^inline _twice into _isr$' "$TMP/isr.rep"; then
        ok "B5 + interrupt ($iname): the cycle's functions given frames, twice inlined into the handler; it links"
    else
        bad "B5 + interrupt ($iname): $(head -3 "$TMP/isr.log")"
    fi
    rm -f "$TMP/isr.mem"
    r=""
    if command -v xemu-xmega65 >/dev/null; then
        timeout 30 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/isr.mem" \
            -prg "$TMP/isr.prg" </dev/null >/dev/null 2>&1
        r=$(od -An -tx1 -j $((0xC0C0)) -N 6 "$TMP/isr.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //')
    fi
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 aa" ]; then ok "B5 + interrupt ($iname): lto_isr's results${r:+ (xemu)}"
    else bad "B5 + interrupt ($iname): lto_isr's results: $r"; fi
done
if $BIN/cc45 -O2 -DISR_MIX -c $C/a.c -o "$TMP/iam.o45" && $BIN/cc45 -O2 -c $C/b.c -o "$TMP/ib.o45" &&
   ! $BIN/ln45 -basic -o "$TMP/isrm.prg" "$TMP/iam.o45" "$TMP/ib.o45" $LIB > "$TMP/isrm.log" 2>&1 &&
   grep -q "'_mix' uses static allocation but is reachable from ISR handler" "$TMP/isrm.log" &&
   $BIN/cc45 -O2 -fno-inline-small-functions -c $C/a.c -o "$TMP/ian.o45" &&
   ! $BIN/ln45 -basic -o "$TMP/isrn.prg" "$TMP/ian.o45" "$TMP/ib.o45" $LIB > "$TMP/isrn.log" 2>&1 &&
   grep -q "'_twice' uses static allocation but is reachable from ISR handler" "$TMP/isrn.log"; then
    ok "B5 + interrupt: a static-allocation function the handler reaches through the cycle (mix), or not inlined (twice), is the link's error"
else
    bad "B5 + interrupt: errors: $(head -2 "$TMP/isrm.log") / $(head -2 "$TMP/isrn.log")"
fi
# --- found by splitting the test programs one function per file (#1095) -----------
# lto_split/addr_*: a compound assignment through a pointer at a constant
# address inlined from another object (no .extern for the address);
# lto_split/cyc_*: report (cyc_b.c) inlined into check (cyc_a.c) turns
# check's tail call into calls of again, which calls check: check is put on
# the cycle by the inlining and is given a frame too; lto_split/sbv_*: a
# struct passed by value whose address the callee takes, inlined: the
# parameter kept in memory; lto_split/pta_*: *p of an extern pointer to an
# array (cc45: the array, also without LTO); lto_split/adf_*: &f of a
# function only declared (cc45: an extern); lto_split/lr_*: loads of a
# global after stores into it, the passes run again after inlining (an
# offset global, @x+6, is x); lto_split/rp_*: a pointer live around a
# loop whose first instruction is a call of another object's function kept
# out of the register pool (cc45, also without LTO). Both conventions
C=src/test-resources/lto_split
spl_run() {   # prg -> the results at $C0C0 (xemu), or "" without xemu
    command -v xemu-xmega65 >/dev/null || return 0
    rm -f "$TMP/spl.mem"
    timeout 20 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/spl.mem" -prg "$1" \
        </dev/null >/dev/null 2>&1
    od -An -tx1 -j $((0xC0C0)) -N 2 "$TMP/spl.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //'
}
for sp in "zp||c45.lib" "stack|-fno-zpcall|c45_stack.lib"; do
    IFS='|' read -r sname sflags slib <<< "$sp"
    if $BIN/cc45 -O2 $sflags -c $C/addr_lib.c -o "$TMP/sa1.o45" && $BIN/cc45 -O2 $sflags -c $C/addr_main.c -o "$TMP/sa2.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/sa.rep" -o "$TMP/sa.prg" "$TMP/sa1.o45" "$TMP/sa2.o45" lib/build/$slib \
            > "$TMP/sa.log" 2>&1 &&
       grep -q '^inline _compound into _main$' "$TMP/sa.rep"; then
        r=$(spl_run "$TMP/sa.prg")
        if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "B7 ($sname): stores at a constant address inlined across files${r:+ (xemu)}"
        else bad "B7 ($sname): lto_split/addr's results: $r"; fi
    else
        bad "B7 ($sname): lto_split/addr: $(head -2 "$TMP/sa.log")"
    fi
    if $BIN/cc45 -O2 $sflags -c $C/cyc_a.c -o "$TMP/sc1.o45" && $BIN/cc45 -O2 $sflags -c $C/cyc_b.c -o "$TMP/sc2.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/sc.rep" -o "$TMP/sc.prg" "$TMP/sc1.o45" "$TMP/sc2.o45" lib/build/$slib \
            > "$TMP/sc.log" 2>&1 &&
       grep -q '^inline _report into _check$' "$TMP/sc.rep" && grep -q '^frame _check$' "$TMP/sc.rep"; then
        r=$(spl_run "$TMP/sc.prg")
        if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "B5+B7 ($sname): a function the inlining puts on a cycle given a frame${r:+ (xemu)}"
        else bad "B5+B7 ($sname): lto_split/cyc's results: $r"; fi
    else
        bad "B5+B7 ($sname): lto_split/cyc: $(head -2 "$TMP/sc.log") $(grep -E '^inline|^frame' "$TMP/sc.rep" 2>/dev/null | tr '\n' ' ')"
    fi
    if $BIN/cc45 -O2 $sflags -c $C/sbv_lib.c -o "$TMP/sv1.o45" && $BIN/cc45 -O2 $sflags -c $C/sbv_main.c -o "$TMP/sv2.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/sv.rep" -o "$TMP/sv.prg" "$TMP/sv1.o45" "$TMP/sv2.o45" lib/build/$slib \
            > "$TMP/sv.log" 2>&1 &&
       grep -q '^inline _foo into _main$' "$TMP/sv.rep"; then
        r=$(spl_run "$TMP/sv.prg")
        if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "B7 ($sname): a parameter whose address is taken, inlined across files${r:+ (xemu)}"
        else bad "B7 ($sname): lto_split/sbv's results: $r"; fi
    else
        bad "B7 ($sname): lto_split/sbv: $(head -2 "$TMP/sv.log")"
    fi
    if $BIN/cc45 -O2 $sflags -c $C/lr_lib.c -o "$TMP/sl1.o45" && $BIN/cc45 -O2 $sflags -c $C/lr_main.c -o "$TMP/sl2.o45" &&
       $BIN/ln45 -basic --lto-report="$TMP/sl.rep" -o "$TMP/sl.prg" "$TMP/sl1.o45" "$TMP/sl2.o45" lib/build/$slib > "$TMP/sl.log" 2>&1 &&
       grep -q '^inline _bump_x into _main$' "$TMP/sl.rep"; then
        r=$(spl_run "$TMP/sl.prg")
        if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "B7 ($sname): a global loaded again after stores into it, inlined across files${r:+ (xemu)}"
        else bad "B7 ($sname): lto_split/lr's results: $r"; fi
    else
        bad "B7 ($sname): lto_split/lr: $(head -2 "$TMP/sl.log")"
    fi
    for plto in "" "-fno-lto"; do
        if $BIN/cc45 -O2 $sflags $plto -c $C/rp_lib.c -o "$TMP/sr1.o45" && $BIN/cc45 -O2 $sflags $plto -c $C/rp_main.c -o "$TMP/sr2.o45" &&
           $BIN/ln45 -basic -o "$TMP/sr.prg" "$TMP/sr1.o45" "$TMP/sr2.o45" lib/build/$slib > "$TMP/sr.log" 2>&1; then
            r=$(spl_run "$TMP/sr.prg")
            if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "cc45 ($sname${plto:+ $plto}): a value live around a loop that starts with a call kept out of the register pool${r:+ (xemu)}"
            else bad "cc45 ($sname${plto:+ $plto}): lto_split/rp's results: $r"; fi
        else
            bad "cc45 ($sname${plto:+ $plto}): lto_split/rp: $(head -2 "$TMP/sr.log")"
        fi
        if $BIN/cc45 -O2 $sflags $plto -c $C/adf_lib.c -o "$TMP/sf1.o45" && $BIN/cc45 -O2 $sflags $plto -c $C/adf_main.c -o "$TMP/sf2.o45" &&
           $BIN/ln45 -basic -o "$TMP/sf.prg" "$TMP/sf1.o45" "$TMP/sf2.o45" lib/build/$slib > "$TMP/sf.log" 2>&1; then
            r=$(spl_run "$TMP/sf.prg")
            if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "cc45 ($sname${plto:+ $plto}): &f of a function defined in another file${r:+ (xemu)}"
            else bad "cc45 ($sname${plto:+ $plto}): lto_split/adf's results: $r"; fi
        else
            bad "cc45 ($sname${plto:+ $plto}): lto_split/adf: $(head -2 "$TMP/sf.log")"
        fi
        if $BIN/cc45 -O2 $sflags $plto -c $C/pta_lib.c -o "$TMP/sp1.o45" && $BIN/cc45 -O2 $sflags $plto -c $C/pta_main.c -o "$TMP/sp2.o45" &&
           $BIN/ln45 -basic -o "$TMP/sp.prg" "$TMP/sp1.o45" "$TMP/sp2.o45" lib/build/$slib > "$TMP/sp.log" 2>&1; then
            r=$(spl_run "$TMP/sp.prg")
            if [ -z "$r" ] || [ "$r" = "01 aa" ]; then ok "cc45 ($sname${plto:+ $plto}): *p of an extern pointer to an array${r:+ (xemu)}"
            else bad "cc45 ($sname${plto:+ $plto}): lto_split/pta's results: $r"; fi
        else
            bad "cc45 ($sname${plto:+ $plto}): lto_split/pta: $(head -2 "$TMP/sp.log")"
        fi
    done
done

# --- base-page bytes an asm object keeps (.bpreserve, #1075) ---------------------
# test_wide_shiftdiv_xemu's base-page blocks reach $F1. An asm object with
# fixed base-page variables at $98-$F1 says .bpreserve $98, $f1: the blocks
# (chosen at link time with LTO, compiled into the object without) stay below
# $98, and the program still passes; a range over the register pool is an error
P=src/test-resources/test_wide_shiftdiv_xemu.c
printf '; fixed base-page variables (equates) of a hand-written module\n    .bpreserve $98, $f1\nmodel_x = $98\n' > "$TMP/rsv.s45"
printf '    .bpreserve $38, $50\n' > "$TMP/rsvbad.s45"
if $BIN/ca45 -c "$TMP/rsv.s45" -o "$TMP/rsv.o45" >/dev/null && $BIN/ca45 -c "$TMP/rsvbad.s45" -o "$TMP/rsvbad.o45" >/dev/null &&
   $BIN/cc45 -O2 -c $P -o "$TMP/rw.o45" && $BIN/cc45 -O2 -fno-lto -c $P -o "$TMP/rw0.o45" &&
   $BIN/ln45 -basic -M "$TMP/rw.map" -o "$TMP/rw.prg" "$TMP/rw.o45" $LIB > /dev/null 2>&1 &&
   $BIN/ln45 -basic -M "$TMP/rwr.map" -o "$TMP/rwr.prg" "$TMP/rw.o45" "$TMP/rsv.o45" $LIB > /dev/null 2>&1 &&
   $BIN/ln45 -basic -M "$TMP/rw0r.map" -o "$TMP/rw0r.prg" "$TMP/rw0.o45" "$TMP/rsv.o45" $LIB > /dev/null 2>&1; then
    top() { grep -o '(base-page blocks $[0-9A-F]* - $[0-9A-F]*' "$1" | sed 's/.*- \$//'; }
    t=$(top "$TMP/rw.map"); tr=$(top "$TMP/rwr.map"); t0=$(top "$TMP/rw0r.map")
    if [ -n "$t" ] && [ $((16#$t)) -ge $((16#98)) ] && [ -n "$tr" ] && [ $((16#$tr)) -lt $((16#98)) ] &&
       [ -n "$t0" ] && [ $((16#$t0)) -lt $((16#98)) ]; then
        ok ".bpreserve: the blocks end at \$$tr with it (\$$t without), \$$t0 without LTO"
    else
        bad ".bpreserve: blocks end at '$t' alone, '$tr' with the reservation, '$t0' without LTO"
    fi
    r=""
    if command -v xemu-xmega65 >/dev/null; then
        rm -f "$TMP/rwr.mem"
        timeout 20 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$TMP/rwr.mem" \
            -prg "$TMP/rwr.prg" </dev/null >/dev/null 2>&1
        r=$(od -An -tx1 -j $((0xC0C0)) -N 6 "$TMP/rwr.mem" 2>/dev/null | tr -d '\n' | sed 's/^ //')
    fi
    if [ -z "$r" ] || [ "$r" = "01 01 01 01 01 aa" ]; then ok ".bpreserve: the program's results${r:+ (xemu)}"
    else bad ".bpreserve: the program's results: $r"; fi
    if ! $BIN/ln45 -basic -o "$TMP/rwb.prg" "$TMP/rw.o45" "$TMP/rsvbad.o45" $LIB > "$TMP/rwb.log" 2>&1 &&
       grep -q 'rsvbad.o45: .bpreserve $38-$50 is outside the base-page area the program leaves free' "$TMP/rwb.log"; then
        ok ".bpreserve over the register pool is a link error"
    else
        bad ".bpreserve over the pool: $(head -2 "$TMP/rwb.log")"
    fi
else
    bad ".bpreserve: the test program does not build"
fi

# --- the object is still an object -----------------------------------------
if $BIN/nm45 "$TMP/p1l.o45" > "$TMP/nm_l.txt" 2>&1 && $BIN/nm45 "$TMP/p1.o45" > "$TMP/nm_n.txt" 2>&1 &&
   diff -q "$TMP/nm_n.txt" "$TMP/nm_l.txt" >/dev/null; then
    ok "nm45: an -flto object's symbols as the normal object's"
else
    bad "nm45 on an -flto object: $(diff "$TMP/nm_n.txt" "$TMP/nm_l.txt" | head -3)"
fi

# --- ca45's messages on the code made at link time -----------------------------
# (a warning on cc45's code is cc45's, shown when it compiled the file: the link
# does not show it again, #1067)
# (f has a base-page block to choose: the link generates its code again)
cat > "$TMP/w.c" <<'CEOF'
unsigned char t[8];
void g(unsigned char *p) { p[0]++; }
void f(void) { unsigned char i, j = 3; unsigned char *q = t; for (i = 0; i < 8; i++) { g(q + i); j += t[i]; } t[0] = j; asm("lda #300"); }
int main(void) { f(); return 0; }
CEOF
$BIN/cc45 -O2 "$TMP/w.c" -o "$TMP/w.prg" > "$TMP/w.log" 2>&1
if [ $? -eq 0 ] && [ "$(grep -c "8-bit operand overflow" "$TMP/w.log")" = 1 ] && ! grep -q "^line \|^ln45:" "$TMP/w.log"; then
    ok "ln45: ca45's warnings on the code generated at link time are not shown again"
else
    bad "ln45: warnings of the code generated at link time: $(head -3 "$TMP/w.log")"
fi

# #1114: a damaged record that still reads (a block's label made another's:
# two blocks of one name) is refused, not generated from: irser::validate
cat > "$TMP/v.c" <<'CEOF'
unsigned char t[4];
int main(void) { for (unsigned char i = 0; i < 4; i++) if (t[i]) t[i]--; else t[i] = 9; return t[0]; }
CEOF
$BIN/cc45 -O2 -c "$TMP/v.c" -o "$TMP/v.o45"
python3 -I -c 'import sys; d = open(sys.argv[1], "rb").read(); assert d.count(b"if_else5") == 1
open(sys.argv[2], "wb").write(d.replace(b"if_else5", b"if_then4"))' "$TMP/v.o45" "$TMP/vb.o45"
if $BIN/ln45 -prg -o "$TMP/vb.prg" "$TMP/vb.o45" lib/build/c45.lib > "$TMP/vb.log" 2>&1; then
    bad "ln45: a damaged IR record refused (linked)"
elif grep -qF "ln45: $TMP/vb.o45: the IR record cannot be read: function '_main': block 'if_then4' twice" "$TMP/vb.log"; then
    ok "ln45: a damaged IR record refused"
else
    bad "ln45: a damaged IR record refused: $(head -3 "$TMP/vb.log")"
fi
for t in objdump45 nm45; do
    $BIN/$t --ir "$TMP/vb.o45" > "$TMP/vb.$t" 2>&1 && bad "$t --ir: a damaged IR record refused (printed)" ||
    { grep -qF "block 'if_then4' twice" "$TMP/vb.$t" && ok "$t --ir: a damaged IR record refused" ||
      bad "$t --ir: a damaged IR record refused: $(head -2 "$TMP/vb.$t")"; }
done

echo "LTO tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
