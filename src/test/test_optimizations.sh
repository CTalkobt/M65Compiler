#!/bin/bash
# test_optimizations.sh — cc45's optimization switches (no emulator needed)
#
# For every implemented optimization of OptimizationCatalog:
#   - IR passes: -Roptir reports the pass at the default level and with
#     -O0 -f<pass>, and does not with -fno-<pass>, -O0 or
#     #pragma cc45 optimize(no-<pass>)
#   - ca45 passes: -f/-fno- reach ca45 (tail-call: JMP vs JSR in the object)
#   - inline-small-functions, devirtualization: the call disappears / stays
# and the diagnostics: --future warns for unimplemented optimizations (only
# with --future), -fno-<always on> warns, unknown -f options warn and are
# not taken as the input file.
# The runtime check of the passes is test_iropt_xemu.c in test_xemu.sh.

cd "$(dirname "$0")/../.." || exit 1
CC="./bin/cc45 -O2"
SRC=src/test-resources/test_iropt_xemu.c
T=build/test/opt
mkdir -p $T
passed=0
failed=0

pass() { passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

# trace FLAGS... — the -Roptir report of SRC
trace() { $CC -S -fsigned-default -Roptir "$@" $SRC -o $T/t.s 2>&1 >/dev/null; }

# pass name : -Roptir tag
for entry in strength-reduction:strength algebraic-simplify:algebraic type-narrowing:narrow \
             branch-folding:branch cse:cse loop-invariant-code-motion:licm \
             copy-propagation:copy addr-elem-fusion:fusion rotate-loops:rotate; do
    p=${entry%%:*}; tag=${entry##*:}
    trace | grep -q "^\[$tag\]" && pass || fail "$p does not run at the default level"
    # (the copies that copy propagation removes come from the other passes)
    extra=""; [ $p = copy-propagation ] && extra=-fcse
    trace -O0 $extra -f$p | grep -q "^\[$tag\]" && pass || fail "-O0 -f$p does not run it"
    trace -fno-$p | grep -q "^\[$tag\]" && fail "-fno-$p still runs it" || pass
    trace -O0 | grep -q "^\[$tag\]" && fail "$p runs at -O0" || pass
done

# post-increment-sink (*p++), on a source that has *p++
# (the trace through a file: grep -q ends at its first match, and cc45
# writing into the closed pipe would die before removing its trial files)
ptrace() { $CC -S -Roptir "$@" src/test-resources/test_zp_pointers_xemu.c -o $T/p.s >/dev/null 2>$T/ptrace.txt; cat $T/ptrace.txt; }
ptrace | grep -q "^\[postinc\]" && pass || fail "post-increment-sink does not run at the default level"
ptrace -O0 -fpost-increment-sink | grep -q "^\[postinc\]" && pass || fail "-O0 -fpost-increment-sink does not run it"
ptrace -fno-post-increment-sink | grep -q "^\[postinc\]" && fail "-fno-post-increment-sink still runs it" || pass
ptrace -O0 | grep -q "^\[postinc\]" && fail "post-increment-sink runs at -O0" || pass

# #pragma cc45 optimize(no-licm) for the functions that follow
cat > $T/prag.c <<'EOF'
int g[4];
int f1(int n, int k) { int s = 0, i; for (i = 0; i < n; i++) s += k * 7; return s; }
#pragma cc45 optimize(no-licm)
int f2(int n, int k) { int s = 0, i; for (i = 0; i < n; i++) s += k * 7; return s; }
int main(void) { return f1(2, 3) + f2(2, 3); }
EOF
out=$($CC -S -Roptir $T/prag.c -o $T/prag.s 2>&1)
echo "$out" | grep -q "^\[licm\] _f1" && pass || fail "LICM does not run on f1"
echo "$out" | grep -q "^\[licm\] _f2" && fail "#pragma cc45 optimize(no-licm) did not stop LICM in f2" || pass

# ... and inside a function body, for that function only
cat > $T/prag2.c <<'EOF'
int f1(int n, int k) {
#pragma cc45 optimize(no-licm)
    int s = 0, i; for (i = 0; i < n; i++) s += k * 7; return s; }
int f2(int n, int k) { int s = 0, i; for (i = 0; i < n; i++) s += k * 7; return s; }
int main(void) { return f1(2, 3) + f2(2, 3); }
EOF
out=$($CC -S -Roptir $T/prag2.c -o $T/prag2.s 2>&1)
echo "$out" | grep -q "^\[licm\] _f1" && fail "optimize(no-licm) inside f1 did not stop LICM there" || pass
echo "$out" | grep -q "^\[licm\] _f2" && pass || fail "optimize(no-licm) inside f1 leaked into f2"
printf '#pragma cc45 optimize(no-tail-call-optimization)\nint main(void) { return 0; }\n' > $T/fw.c
$CC -S $T/fw.c -o $T/fw.s 2>&1 | grep -q "applies to the whole file" && pass || fail "optimize(no-<ca45 pass>) does not warn"

# Loop interchange (AST pass, -O4): exactly the nests it may swap
LI=src/test-resources/test_interchange_xemu.c
li() { $CC -S -Roptir "$@" $LI -o $T/li.s 2>&1 >/dev/null | grep "^\[interchange\]" | sed -E 's/^\[interchange\] _([a-z_]+) .*/\1/' | tr '\n' ' '; }
[ "$(li -floop-interchange)" = "colcopy colsum " ] && pass || fail "-floop-interchange swapped: '$(li -floop-interchange)' (expected colcopy colsum)"
[ -z "$(li)" ] && pass || fail "loop interchange runs at the default -O2"
[ "$(li -O4)" = "colcopy colsum " ] && pass || fail "loop interchange does not run at -O4"
[ -z "$(li -O4 -fno-loop-interchange)" ] && pass || fail "-fno-loop-interchange does not stop it"
printf 'int a[4][5];\n#pragma cc45 optimize(no-loop-interchange)\nvoid f(void) { for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) a[j][i] = 1; }\n' > $T/li2.c
$CC -S -Roptir -floop-interchange $T/li2.c -o $T/li2.s 2>&1 | grep -q "^\[interchange\]" && fail "#pragma cc45 optimize(no-loop-interchange) does not stop it" || pass

# Loop unrolling (IR pass, -O4): exactly these loops, the 300-iteration one is not
UN=src/test-resources/test_unroll_xemu.c
un() { $CC -S -Roptir "$@" $UN -o $T/un.s 2>&1 >/dev/null | grep "^\[unroll\]" | sed -E 's/^\[unroll\] _([a-z_]+)__test_unroll_xemu: .* unrolled ([0-9]+) times/\1x\2/' | tr '\n' ' '; }
# (nested_down_step's 3 x 4 nests: the inner loop, then the outer one holding
# its copies, #1345)
want="simplex8 simplex4 cont_breakx6 cont_breakx6 nested_down_stepx4 nested_down_stepx3 nested_down_stepx4 nested_down_stepx3 nested_down_stepx5 nested_down_stepx4 char_ifx5 zero_callsx0 zero_callsx3 "
[ "$(un -floop-unrolling)" = "$want" ] && pass || fail "-floop-unrolling unrolled: '$(un -floop-unrolling)'"
# (-O2: only loops of at most 4 passes, -floop-unroll-small; #1345)
small="simplex4 nested_down_stepx4 nested_down_stepx3 nested_down_stepx4 nested_down_stepx3 nested_down_stepx4 zero_callsx0 zero_callsx3 "
[ "$(un)" = "$small" ] && pass || fail "the default -O2 unrolled: '$(un)' (expected $small)"
[ -z "$(un -fno-loop-unrolling)" ] && pass || fail "-fno-loop-unrolling does not stop -O2's small loops"
[ -z "$(un -fno-loop-unroll-small)" ] && pass || fail "-fno-loop-unroll-small does not stop them"
[ -z "$(un -Os)" ] && pass || fail "-Os unrolls"
[ "$(un -O4)" = "$want" ] && pass || fail "loop unrolling does not run at -O4"
[ -z "$(un -O4 -fno-loop-unrolling)" ] && pass || fail "-fno-loop-unrolling does not stop it"
printf 'int a[4];\nvoid f(void) {\n#pragma cc45 optimize(no-loop-unrolling)\n    for (int i = 0; i < 4; i++) a[i] = i; }\n' > $T/un2.c
$CC -S -Roptir -floop-unrolling $T/un2.c -o $T/un2.s 2>&1 | grep -q "^\[unroll\]" && fail "#pragma cc45 optimize(no-loop-unrolling) does not stop it" || pass

# ConstArgClone (#1345): the copy is named as a static of its file would be
# (_sieve__ck), so it links beside a file k.c's own static sieve (_sieve__k)
mkdir -p $T/clone
printf 'static unsigned char buf[300];\nstatic unsigned int sieve(unsigned int n) { unsigned int i; for (i = 0; i < n; i++) buf[i] = 1; return buf[n - 1]; }\nunsigned int kfun(unsigned int n) { return sieve(n) + sieve(n + 1); }\n' > $T/clone/k.c
printf 'char flags[400];\nunsigned int kfun(unsigned int n);\nunsigned int sieve(unsigned int n) { unsigned int i, s = n; for (i = 0; i < s; i++) flags[i] = 1; return flags[0]; }\nint main(void) { volatile unsigned int r = sieve(400) + kfun(10); return 0; }\n' > $T/clone/ck.c
$CC -Roptir -c $T/clone/ck.c -o $T/clone/ck.o45 2>&1 | grep -q "static copy _sieve__ck " && pass || fail "ConstArgClone: no copy _sieve__ck"
$CC -Os -Roptir -c $T/clone/ck.c -o $T/clone/os.o45 2>&1 | grep -q "static copy" && fail "ConstArgClone runs at -Os" || pass
$CC -c $T/clone/k.c -o $T/clone/k.o45 2>/dev/null &&
    ./bin/ln45 -basic -o $T/clone/p.prg $T/clone/ck.o45 $T/clone/k.o45 lib/build/c45.lib >/dev/null 2>&1 && pass ||
    fail "ConstArgClone's copy does not link beside k.c's static sieve"

# an inlined call's join block merged into the block before it (#1345): two
# xtime(a) in one block, the shift made once
printf 'typedef unsigned char u8;\nstatic u8 xtime(u8 x) { return (u8)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }\nu8 out[2];\nvoid f(u8 a) { out[0] = xtime(a); out[1] = xtime(a); }\n' > $T/join.c
$CC -S -Roptir $T/join.c -o $T/join.s 2>&1 | grep -q "^\[branch\] _f: join block inline_end" && pass || fail "an inlined call's join block is not merged"
[ "$(awk '/proc _f/,/endproc/' $T/join.s | grep -cE '^\s+asl')" = 1 ] && pass || fail "xtime(a) twice: the shift made $(awk '/proc _f/,/endproc/' $T/join.s | grep -cE '^\s+asl') times"

# a byte for-loop counter times a power of two that its test keeps a byte
# (#1345): AES's row i * 4, i < 4, and k << 3 with k < 32 are byte shifts
# (no rol); k << 3 with k < 40 keeps 16 bits
printf 'typedef unsigned char u8;\nu8 big[320];\nvoid ark(u8 round, u8 (*state)[4][4], const u8 *rk) { u8 i, j; for (i = 0; i < 4; ++i) for (j = 0; j < 4; ++j) (*state)[i][j] ^= rk[(round * 16) + (i * 4) + j]; }\nunsigned s32(void) { unsigned s = 0; u8 k; for (k = 0; k < 32; k++) s += big[k << 3]; return s; }\nunsigned s40(void) { unsigned s = 0; u8 k; for (k = 0; k < 40; k++) s += big[k << 3]; return s; }\n' > $T/csh.c
out=$($CC -Roptir -S $T/csh.c -o $T/csh.s 2>&1)
grep -q "^\[counter-shift\] _s32: a counter <= 31 << 3" <<< "$out" && pass || fail "k << 3 with k < 32 is not a byte shift"
grep -q "^\[counter-shift\] _s40" <<< "$out" && fail "k << 3 with k < 40 is a byte shift" || pass
awk '/^_ark/,/rts/' $T/csh.s | grep -q "rol" && fail "AES's row i * 4 (i < 4) widens to 16 bits" || pass
# scalar promotion (#1351): a field read and written in a loop through a
# pointer kept in a temp (puff's bits()); not a volatile or a union's member;
# across a short load only under -fstrict-aliasing (on at -O2, off at -Os)
cat > $T/sp.c <<'EOF'
struct st { const unsigned char *in; int bitbuf; int bitcnt; };
struct vs { volatile int n; };
union un { int i; unsigned u; };
int rd(struct st *s, int need) { long val = s->bitbuf; while (s->bitcnt < need) { val |= (long)(*s->in) << s->bitcnt; s->bitcnt += 8; } return (int)val; }
int vol(struct vs *p, unsigned char k) { unsigned char i; for (i = 0; i < k; i++) p->n += 1; return 0; }
int uni(union un *p, unsigned char k) { unsigned char i; for (i = 0; i < k; i++) p->i += 1; return 0; }
int sh(struct st *s, const short *t, unsigned char k) { unsigned char i; int r = 0; for (i = 0; i < k; i++) { s->bitcnt += 1; r += t[i]; } return r; }
EOF
sp() { ./bin/cc45 $2 -Roptir -S $T/sp.c -o $T/sp.s 2>&1 | grep "scalar-promotion\] _$1 "; }
[ "$(sp rd -O2 | grep -c '(%0 + 4) kept in a temp')" = 1 ] && pass || fail "the bit reader's bitcnt is not kept in a temp"
[ -z "$(sp rd '-O2 -fno-scalar-promotion')" ] && pass || fail "-fno-scalar-promotion: $(sp rd '-O2 -fno-scalar-promotion')"
[ -z "$(sp vol -O2)" ] && [ -z "$(sp uni -O2)" ] && pass || fail "a volatile or a union's member kept in a temp"
sp sh -O2 | grep -q "0 stores and 0 loads kept" && pass || fail "-O2: a short load stores the int back: $(sp sh -O2)"
sp sh '-O2 -fno-strict-aliasing' | grep -q "1 stores and 0 loads kept" && pass || fail "-fno-strict-aliasing: $(sp sh '-O2 -fno-strict-aliasing')"
sp sh -Os | grep -q "1 stores and 0 loads kept" && pass || fail "-Os: the int not stored back before the short load (strict aliasing is off at -Os): $(sp sh -Os)"
# stored on the way out only when changed: no store where the loop did not store
printf 'struct S { int pad[10]; int n; };\nvoid f(struct S *s, int k, const int *w) { int i; for (i = 0; i < k; i++) if (w[i]) s->n++; }\n' > $T/sp2.c
./bin/cc45 -O2 -S $T/sp2.c -o $T/sp2.s 2> /dev/null
awk '/^_f__sac:/,/rts/' $T/sp2.s | grep -B3 "_sps[0-9]*$" | grep -q "cmp" && pass || fail "the field is stored on the way out without a test"
# ldy #0 made once before a loop that only stores through a pointer (#1345);
# not where the loop calls
printf 'void f(char *p, unsigned n) { unsigned i; for (i = 0; i < n; i++) { *p = 0; p += 3; } }\nvoid g(void);\nvoid h(char *p, unsigned n) { unsigned i; for (i = 0; i < n; i++) { *p = 0; p += 3; g(); } }\n' > $T/ly.c
./bin/cc45 -O2 -S $T/ly.c -o $T/ly.s45 && ./bin/ca45 -c -Roptimizer $T/ly.s45 -o $T/ly.o45 2> $T/ly.rep
grep -q "ly.c:1: \[loop-ldy-hoist\]" $T/ly.rep && pass || fail "f's ldy #0 not made once before its loop"
grep -q "ly.c:3: \[loop-ldy-hoist\]" $T/ly.rep && fail "h's loop, with a call, had its ldy hoisted" || pass
# (and in the loop, before the w[i] read that may read it: every store of it
# in a block reached only by that test)
[ "$(awk '/^_f__sac:/,/rts/' $T/sp2.s | awk '/^@/ {lab = $1} /ldy #20/ && lab !~ /_sps[0-9]*:$/ {n++} END {print n + 0}')" = 0 ] && pass ||
    fail "the field is stored back in the loop without a test"
# known and demanded bits (#1352): puff2's (int)(val & ((1L << need) - 1))
# is a 16-bit shift, decrement and and (no 32-bit op); (x & 0xFF) & 0x1FF
# drops the second mask; a sum returned as a long stays 32 bits
cat > $T/kb.c <<'EOF'
int bits(long val, int need) { return (int)(val & ((1L << need) - 1)); }
unsigned m2(unsigned long x) { return (unsigned)((x & 0xFF) & 0x1FF); }
unsigned long a32(unsigned long a, unsigned long b) { return a + b; }
unsigned char flags[1024]; const unsigned char bitv[8] = {1, 2, 4, 8, 16, 32, 64, 128};
void cf(unsigned k) { flags[k / 8] &= ~((unsigned char)bitv[k & 7]); }
EOF
kbt=$(./bin/cc45 -O2 -Roptir -S $T/kb.c -o $T/kb.s 2>&1)
awk '/^_bits__sac:/,/rts/' $T/kb.s | grep -qE 'andq|lsl\.32|deq' && fail "bits()'s mask is still computed in 32 bits" || pass
grep -q "known-bits\] _m2.*the mask keeps every bit" <<< "$kbt" && pass || fail "(x & 0xFF) & 0x1FF keeps its second mask"
grep -q "known-bits\] _a32" <<< "$kbt" && fail "a sum returned as a long was narrowed" || pass
grep -q "known-bits\] _cf.*computed in 8 bits (of 16)" <<< "$kbt" && pass || fail "sieve_bit's k & 7 index is not a byte"
[ -z "$(./bin/cc45 -O2 -fno-known-bits -Roptir -S $T/kb.c -o $T/kb2.s 2>&1 | grep 'known-bits')" ] && pass || fail "-fno-known-bits still narrows"
# crc8's bit loop (#1379): for (j = 8; j; j--) entered at its body (the
# first test known to pass, with no compare), the counter's dec its own
# test (no reload: .param_sizes no longer hides the flags; entered at the
# test, the reload would stay for that entry), and on the C64
# bmi + bra inverted to bpl though .loop tags stand between
cat > $T/c8.c <<'EOF2'
unsigned char crc8(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, j; unsigned int i;
    for (i = 0; i < n; i++) { c ^= d[i]; for (j = 8; j; j--) { if (c & 0x80) c = (c << 1) ^ 0x1d; else c <<= 1; } }
    return c;
}
EOF2
for tg in "" "--target=c64"; do
    $CC $tg -c $T/c8.c -o $T/c8.o45 2>/dev/null; ./bin/objdump45 -d $T/c8.o45 > $T/c8.d
    grep -A1 -E 'de[cz]\s' $T/c8.d | grep -qE 'bne' && pass || fail "${tg:-mega65}: crc8's counter reloaded after its dec (#1379)"
    # (one bpl before the shift, or since #1388 the shift's carry: asl a / bcc)
    { grep -B3 -E 'asl\s+a' $T/c8.d | grep -qE 'bpl' || grep -A1 -E 'asl\s+a' $T/c8.d | grep -qE 'bcc'; } && pass || fail "${tg:-mega65}: crc8's bit test not one bpl (#1379)"
done

# Nested members from a parameter (#1371): p->v.b = 5 is ($10),y with
# ldy #6 (p + 4 + 2 as p + 6), no p + 4 built
printf 'struct in { int a; int b; };\nstruct rec { struct rec *next; int k; struct in v; };\nvoid f(struct rec *p) { p->v.b = 5; p->v.a = 7; }\n' > $T/mch.c
$CC -S $T/mch.c -o $T/mch.s 2>/dev/null
grep -q 'adc #4' $T/mch.s && fail "p->v.b builds p + 4 (#1371)" || pass
grep -A1 'ldy #6' $T/mch.s | grep -q 'sta (\$10),y' && pass || fail "p->v.b is not (\$10),y with ldy #6 (#1371)"

# Parameter copy lists (#1369): none at -O2 (the copies inline), both
# functions' at -Os and with -fzp-args, on the MEGA65 and the C64
cat > $T/za.c <<'EOF2'
int acc;
void ext(int);
__attribute__((noinline)) void hot(int a, int b, int c, int d) { ext(a); acc += a + b + c + d; }
__attribute__((noinline)) void cold(int a, int b, int c, int d) { ext(b); acc -= a + b + c + d; }
void run(int n) { cold(n, 2, 3, 4); for (int i = 0; i < n; i++) hot(i, n, 3, 4); }
EOF2
za() { $CC "$@" -c $T/za.c -o $T/za.o45 2>/dev/null && ./bin/objdump45 -d $T/za.o45 | awk '/^[0-9a-f]+ <_[a-z]+>:/{f=$2; gsub(/[<>:_]/, "", f)} /__zp_args/ && (f == "hot" || f == "cold"){print f}' | sort -u | tr '\n' ' '; }
[ -z "$(za)" ] && pass || fail "-O2: parameter copy lists in '$(za)' (expected none, #1369)"
[ "$(za -Os)" = "cold hot " ] && pass || fail "-Os: parameter copy lists in '$(za -Os)' (expected both, #1369)"
[ "$(za -fzp-args)" = "cold hot " ] && pass || fail "-fzp-args: parameter copy lists in '$(za -fzp-args)' (expected both, #1369)"
[ -z "$(za --target=c64)" ] && pass || fail "C64 -O2: parameter copy lists in '$(za --target=c64)' (expected none, #1369)"
[ -n "$(za --target=c64 -Os)" ] && pass || fail "C64 -Os: no parameter copy lists (#1369)"
# ... and no register kept across a call of a weak function: its body here
# (an rts) may be replaced by another object's (cbm_open's filename after
# __lfn_keep, #1369)
cat > $T/wk.c <<'EOF2'
void use(const char *p);
#pragma weak
void keep(unsigned char a, const char *p) { (void)a; (void)p; }
__attribute__((noinline)) int f(unsigned char d, const char *p, unsigned char s) { if (!p) return -1; keep(d, p); use(p); return s; }
EOF2
$CC -c $T/wk.c -o $T/wk.o45 2>/dev/null
./bin/objdump45 -d $T/wk.o45 | awk '/jsr.*<_keep>/{f=1;next} f&&/jsr/{exit} f' | grep -q 'ldx' && pass || fail "X kept across a call of a weak function (#1369)"

# C64 constant multiplies (#1368): shifts and adds at -O2 (no __mul16
# call), the library's call (mul.16, which ca45 lowers to __mul16) at
# -Os and with -fmul-call
printf 'unsigned f(unsigned x) { return x * 100u; }\n' > $T/mk.c
$CC --target=c64 -S $T/mk.c -o $T/mk.s 2>/dev/null; ! grep -qE '__mul16|mul\.16' $T/mk.s && pass || fail "C64 -O2: x * 100 still calls __mul16 (#1368)"
$CC --target=c64 -Os -S $T/mk.c -o $T/mk.s 2>/dev/null; grep -qE '__mul16|mul\.16' $T/mk.s && pass || fail "C64 -Os: x * 100 no longer calls __mul16 (#1368)"
$CC --target=c64 -fmul-call -S $T/mk.c -o $T/mk.s 2>/dev/null; grep -qE '__mul16|mul\.16' $T/mk.s && pass || fail "C64 -fmul-call: x * 100 no longer calls __mul16 (#1368)"

# crc32's bit loop (#1383): crc & 0x80000000 as bit 7 of the top byte (C64:
# bit / bpl, no and #$80; MEGA65: bbr7), crc = (crc << 1) ^ poly one pass a
# byte (lda / asl|rol / eor / sta, no aslq or asl/rol of memory before the
# XOR), and the counter in X (the memory Q shift no longer takes it)
cat > $T/c32.c <<'EOF2'
unsigned long crc32(const unsigned char *d, unsigned int n) {
    unsigned long crc = 0; unsigned int i; unsigned char j;
    for (i = 0; i < n; i++) { crc ^= ((unsigned long)d[i]) << 24;
        for (j = 8; j; j--) { if ((crc & 0x80000000) != 0) { crc <<= 1; crc ^= 0x04c11db7; } else crc <<= 1; } }
    return crc;
}
EOF2
for tg in "" "--target=c64"; do
    $CC $tg -c $T/c32.c -o $T/c32.o45 2>/dev/null; ./bin/objdump45 -d $T/c32.o45 > $T/c32.d
    ! grep -qE 'and\s+#\$80' $T/c32.d && pass || fail "${tg:-mega65}: crc32's bit test still and #\$80 (#1383)"
    grep -A2 -E 'asl\s+a$' $T/c32.d | grep -qE 'eor\s+#\$b7' && pass || fail "${tg:-mega65}: crc32's shift not merged into its XOR (#1383)"
    grep -qE 'ldx\s+#\$08' $T/c32.d && pass || fail "${tg:-mega65}: crc32's bit counter not in X (#1383)"
done

# crc8 as Oscar64's (#1388): the sign test as the shift's carry (asl a /
# bcc, no bpl), the loop's txa before its label (the way round has tax),
# no tya / txa after the counter's dey on the C64 (the 6502 lowering's
# labels no longer opaque to the flags)
cat > $T/c8b.c <<'EOF2'
unsigned char crc8b(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, j; unsigned int i;
    for (i = 0; i < n; i++) { c ^= d[i]; for (j = 8; j; j--) { if (c & 0x80) c = (c << 1) ^ 0x1d; else c <<= 1; } }
    return c;
}
EOF2
for tg in "" "--target=c64"; do
    $CC $tg -c $T/c8b.c -o $T/c8b.o45 2>/dev/null; ./bin/objdump45 -d $T/c8b.o45 | grep -v '^\s*;' > $T/c8b.d
    grep -A1 -E 'asl\s+a$' $T/c8b.d | grep -qE 'bcc' && ! grep -qE 'bpl' $T/c8b.d && pass || fail "${tg:-mega65}: crc8's sign test not the shift's carry (#1388)"
    grep -A1 -E 'de[xyz]\s*$|dec\s+\$' $T/c8b.d | grep -qE 'bne' && pass || fail "${tg:-mega65}: crc8's counter's de<r> not its own test (#1388)"
    t=$(grep -oE 'bne\s+\$[0-9a-f]+' $T/c8b.d | grep -oE '[0-9a-f]+$' | head -1)
    grep -qE "^\s+0*$t:\s.*txa" $T/c8b.d && fail "${tg:-mega65}: crc8's loop still starts with txa (#1388)" || pass
done
# a store to a local that nothing reads is not made, nor its arithmetic
# (Dhrystone's Int_2_Loc = 7 * (...) - Int_1_Loc, #1390); one read later is
cat > $T/dls.c <<'EOF2'
int g;
int f(int n) { int a, b = 0; for (int i = 0; i < n; i++) { a = 3; b = a * g; g = b + 1; a = 7 * (b - n) - i; } return b; }
int h(int n) { int a = 0; for (int i = 0; i < n; i++) { a = 7 * (g - n) - i; g++; } return a; }
EOF2
dls=$($CC -Roptir -S $T/dls.c -o $T/dls.s 2>&1)
grep -q 'dead-store\] _f .*a store to a ' <<< "$dls" && pass || fail "a dead store to a local kept (#1390)"
grep -q 'dead-store\] _h' <<< "$dls" && fail "a store read after the loop removed (#1390)" || pass

# crc16 as Oscar64's (#1396): crc ^= b << 8 is lda / eor hi / sta hi; crc =
# (crc << 1) ^ K a byte at a time (lda / asl a / eor / sta); the bit loop's
# counter its own test (dex / bne, no txa), on the MEGA65 and the C64
cat > $T/c16.c <<'EOF2'
unsigned int crc16(const unsigned char *d, unsigned int n) {
    unsigned int crc = 0, i; unsigned char j;
    for (i = 0; i < n; i++) {
        crc ^= (unsigned int)*d << 8;
        for (j = 8; j; j--) { if ((crc & 0x8000) != 0) crc = (crc << 1) ^ 0x1021; else crc <<= 1; }
        d++;
    }
    return crc;
}
EOF2
for tg in "" "--target=c64"; do
    $CC $tg -c $T/c16.c -o $T/c16.o45 2>/dev/null; ./bin/objdump45 -d $T/c16.o45 > $T/c16.d
    grep -A2 -E 'lda\s+\(\$[0-9a-f]+\),y' $T/c16.d | grep -A1 -E 'eor\s+\$' | grep -qE 'sta\s+\$' && pass || fail "${tg:-mega65}: crc16's crc ^= b << 8 not lda / eor / sta (#1396)"
    grep -A2 -E 'asl\s+a$' $T/c16.d | grep -qE 'eor\s+#\$21' && pass || fail "${tg:-mega65}: crc16's (crc << 1) ^ K not a byte at a time (#1396)"
    grep -qE 'pha|pla' $T/c16.d && fail "${tg:-mega65}: crc16 goes through the stack (#1396)" || pass
    grep -A1 -E 'dex\s*$' $T/c16.d | grep -qE 'txa' && fail "${tg:-mega65}: crc16's bit loop reloads its counter (#1396)" || pass
done

# crc8's bit loop with the byte in A (#1398): asl a / bcc / eor / dey|dex /
# bne, no transfer in it; the byte XOR from memory (lda (p),y / eor crc); a
# high byte through X as lda (ldx M / ... / txa), on the MEGA65 and the C64
cat > $T/c8l.c <<'EOF2'
unsigned char crc8(const unsigned char *d, unsigned int n) {
    unsigned char c = 0, t, j; unsigned int i;
    for (i = 0; i < n; i++) { t = *d; c ^= t; for (j = 8; j; j--) { if ((c & 0x80) != 0) c = (c << 1) ^ 0x1d; else c <<= 1; } d++; }
    return c;
}
EOF2
for tg in "" "--target=c64"; do
    $CC $tg -c $T/c8l.c -o $T/c8l.o45 2>/dev/null; ./bin/objdump45 -d $T/c8l.o45 > $T/c8l.d
    grep -A4 -E 'asl\s+a$' $T/c8l.d | grep -qE 't(ax|ay|xa|ya)' && fail "${tg:-mega65}: crc8's bit loop still transfers (#1398)" || pass
    grep -A1 -E 'lda\s+\(\$[0-9a-f]+\),y' $T/c8l.d | grep -qE 'eor\s+\$' && pass || fail "${tg:-mega65}: crc8's byte XOR not from memory (#1398)"
done
printf 'unsigned char flags[512];\nunsigned char g(unsigned int i) { return flags[i >> 3]; }\n' > $T/txl.c
$CC -S $T/txl.c -o $T/txl.s 2>/dev/null; ./bin/ca45 -O2 -Roptimizer -c $T/txl.s -o $T/txl.o45 2>/dev/null
./bin/objdump45 -d $T/txl.o45 | grep -qE 'txa' && fail "an address's high byte through X (ldx / txa, #1398)" || pass

# -O2: a float copy inside a loop stays the loop, not a __f32cpy call, as
# multiplies (outside loops: calls, the file having 14 copies); -Os: calls
# (pow's tmp *= x, #1403)
cat > $T/fc.c <<'EOF'
float a, b, c, d, e, f, g, h;
void many(void) { a = b; c = d; e = f; g = h; b = a; d = c; f = e; h = g; a = c; b = d; e = g; f = h; c = a; d = b; g = e; h = f; }
float loop(float x, unsigned char n) { float t = x; unsigned char i; for (i = 1; i < n; i++) t *= x; return t; }
EOF
fcl() { $CC --target=c64 $1 -c $T/fc.c -o $T/fc.o45 2>/dev/null; ./bin/objdump45 -d $T/fc.o45 | sed -n '/<_loop/,$p' | grep -c '<__f32'; }
[ "$(fcl -O2)" = 1 ] && [ "$(fcl -Os)" -gt 1 ] && pass || fail "C64 float copies in a loop: -O2 $(fcl -O2) calls (want 1, the one before it), -Os $(fcl -Os) (#1403)"

# 16-bit unsigned loop test after the step that stored its high byte: the
# high byte compared first from A (cmp NH / bne), C64 and MEGA65 (#1407)
for tg in "" "--target=c64"; do
    $CC $tg -O2 -S src/test-resources/test_cmp16_hi_xemu.c -o $T/ch.s45 2>/dev/null
    ./bin/ca45 $tg -O2 -Roptimizer -c $T/ch.s45 -o $T/ch.o45 2>&1 | grep -q '\[cmp16-hi\]' && pass || fail "16-bit compare high byte first ${tg:-mega65} (#1407)"
done

# C64: a % b then a / b of the same operands is one division, the quotient
# read after it (pi's arr[j] = sum % d; sum /= d, #1398)
printf 'long arr[8];\nlong f(long s, int j) { long d = j * 2 - 1; arr[j] = s %% d; s /= d; return s; }\n' > $T/dm.c
$CC --target=c64 -c $T/dm.c -o $T/dm.o45 2>/dev/null
dmc=$(./bin/objdump45 -d $T/dm.o45 | grep -oE '<__(mod|div)[su]32>' | wc -l)
[ "$dmc" = 1 ] && ./bin/objdump45 -d $T/dm.o45 | grep -qE '<__lastq32[su]>' && pass || fail "C64: a % b then a / b not one division ($dmc calls, #1398)"

# loop exit peeling (#1345): a while loop entered after a store its exit
# reads -- the way past it peeled (the state kept in registers, bits(s, 1)
# inlined as in puff2's decode); not with -fno-peel-loop-exits, at -O1 or
# -Os, nor with -g unless -fpeel-loop-exits is given
ept=$(./bin/cc45 -O2 -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep.s 2>&1)
grep -q 'exit-peel\] _readn.*where v[0-9]* is what was stored' <<< "$ept" && pass || fail "bits(s, 1)'s refill loop is not peeled (#1345)"
grep -q 'algebraic\] _readn.*trunc of a widened v[0-9]* shifted right' <<< "$ept" && pass || fail "the peeled exit's (int)((long)x >> 1) is not x >> 1 (#1345)"
[ -z "$(./bin/cc45 -O2 -fno-peel-loop-exits -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep2.s 2>&1 | grep 'exit-peel')" ] && pass || fail "-fno-peel-loop-exits still peels"
[ -z "$(./bin/cc45 -O1 -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep3.s 2>&1 | grep 'exit-peel')" ] && pass || fail "loop exits are peeled at -O1"
[ -z "$(./bin/cc45 -Os -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep4.s 2>&1 | grep 'exit-peel')" ] && pass || fail "loop exits are peeled at -Os"
[ -z "$(./bin/cc45 -O2 -g -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep5.s 2>&1 | grep 'exit-peel')" ] && pass || fail "loop exits are peeled with -g"
./bin/cc45 -O2 -g -fpeel-loop-exits -Roptir -S src/test-resources/test_exit_peel_xemu.c -o $T/ep6.s 2>&1 | grep -q 'exit-peel' && pass || fail "-g -fpeel-loop-exits does not peel"

# puff's decode (#1345): the length loop counted down with a pointer step in
# its increment block and the start stored blocks before; bitbuf's write
# moved after its old value's last read; the shift in place (asr/ror on the
# base page) and code |= bit on the low byte (lda / ora / sta)
plr=$(./bin/cc45 -O2 -Roptir -S src/test-resources/test_puff_len_xemu.c -o $T/pl.s 2>&1)
grep -q 'loop-count-down\] _decode.*15 trips' <<< "$plr" && pass || fail "decode's length loop is not counted down (#1345)"
grep -q 'loop-count-down\] _lenloop.*12 trips' <<< "$plr" && pass || fail "a length loop stepping a pointer is not counted down (#1345)"
# (an int counted down over at most 255 trips: a byte, dec / bne; not with
# -g nor -fno-count-down-byte)
grep -q 'loop-count-down\] _decode.*15 trips.*(a byte)' <<< "$plr" && pass || fail "decode's int length counter is not a byte (#1345)"
./bin/cc45 -O2 -c src/test-resources/test_puff_len_xemu.c -o $T/pl.o45 >/dev/null 2>&1
./bin/objdump45 -d $T/pl.o45 | awk '/<_decode__/,/<_lenloop__/' | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | grep -A1 -E '^dec\s' | grep -qE '^bne' && pass || fail "decode's length loop is not dec / bne (#1345)"
./bin/cc45 -O2 -g -Roptir -S src/test-resources/test_puff_len_xemu.c -o $T/plg.s 2>&1 | grep -q 'loop-count-down\] _decode.*(a byte)' && fail "the count-down counter is a byte with -g" || pass
./bin/cc45 -O2 -fno-count-down-byte -Roptir -S src/test-resources/test_puff_len_xemu.c -o $T/pln.s 2>&1 | grep -q 'loop-count-down\] _decode.*(a byte)' && fail "-fno-count-down-byte still narrows the counter" || pass
# (sieve_bit's flags[k / 8] &= ~bitv[k & 7]: the mask made at the load,
# then and (p),y / sta (p),y, no temporary; not with -fno-sink-load-ops)
grep -q 'loadopsink\] _sieveb__.*moved down to the load' <<< "$plr" && pass || fail "sieveb's mask is not moved down to its load (#1345)"
./bin/objdump45 -d $T/pl.o45 | awk '/<_sieveb__/,/<_orxor__/' | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | grep -A2 -E '^eor\s+#\$ff' | tr '\n' ' ' | grep -qE 'and\s+\(\$[0-9a-f]{2}\),y sta\s+\(\$[0-9a-f]{2}\),y' && pass || fail "sieveb's &= ~mask is not eor / and (p),y / sta (p),y (#1345)"
./bin/cc45 -O2 -fno-sink-load-ops -Roptir -S src/test-resources/test_puff_len_xemu.c -o $T/pls.s 2>&1 | grep -q 'loadopsink\]' && fail "-fno-sink-load-ops still moves the mask" || pass
# (#1407: an if's arm in a loop that holds a loop of its own goes after the
# expected code; both arms of an if / else with loops stay; not at -O1,
# -Os nor with -fno-cold-loop-arms)
car=$(./bin/cc45 -O2 -Roptir -S src/test-resources/test_cold_arm_xemu.c -o $T/ca.s 2>&1)
[ "$(grep -c 'coldarm\] _\(sieve\|findrun\|nested\)__' <<< "$car")" -eq 3 ] && pass || fail "sieve / findrun / nested: the arm with a loop is not moved out (#1407)"
grep -q 'coldarm\] _twoarms__' <<< "$car" && fail "twoarms: an arm of an if / else is moved out" || pass
./bin/cc45 -O2 -c src/test-resources/test_cold_arm_xemu.c -o $T/ca.o45 >/dev/null 2>&1
./bin/objdump45 -d $T/ca.o45 | awk '/<_sieve__/,/<_findrun__/' | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | grep -A1 -E '^lda\s+\(\$[0-9a-f]{2}\),y' | head -2 | tail -1 | grep -qE '^bne' && pass || fail "sieve: flags[i]'s test does not branch straight to the arm (#1407)"
for o in "-O1" "-Os" "-O2 -fno-cold-loop-arms"; do
    ./bin/cc45 $o -Roptir -S src/test-resources/test_cold_arm_xemu.c -o $T/ca2.s 2>&1 | grep -q 'coldarm\]' && fail "cold loop arms with $o" || pass
done
# (#1407: sieve's mark loop, a pointer walk storing a byte, with the
# pointer's low byte in Y: tya / clc / adc step / tay in the linked
# program, once per walk; not at -Os, where LoopPointerBound is off)
./bin/cc45 -O2 -c src/test-resources/test_ptr_walk_xemu.c -o $T/pw.o45 >/dev/null 2>&1
./bin/ln45 -basic -o $T/pw.prg $T/pw.o45 lib/build/c45.lib >/dev/null 2>&1
[ "$(xxd -p $T/pw.prg | tr -d '\n' | grep -oE '9818(65..|6d....|69..)a8' | wc -l)" -eq 3 ] && pass || fail "markl / markle / marks: the pointer walk does not keep its low byte in Y (#1407)"
./bin/cc45 -Os -c src/test-resources/test_ptr_walk_xemu.c -o $T/pws.o45 >/dev/null 2>&1
./bin/ln45 -basic -o $T/pws.prg $T/pws.o45 lib/build/c45.lib >/dev/null 2>&1
[ "$(xxd -p $T/pws.prg | tr -d '\n' | grep -oE '9818(65..|6d....|69..)a8' | wc -l)" -eq 0 ] && pass || fail "a pointer walk with its low byte in Y at -Os"
# (decode's per-bit code as Oscar64's, #1345: a sum or difference read
# only by the compare after it in A:X, no store and load; x = (x + y) << k
# with the high byte shifted in A; t = x & 1 as x >>= 1's carry; x >>= 1
# on a base-page local in place, its store back not made)
./bin/cc45 -O2 -Rcodegen -S src/test-resources/test_puff_len_xemu.c -o $T/plc.s >/dev/null 2>&1
[ "$(awk '/proc _cmps__/,/endproc/' $T/plc.s | grep -c 'into A:X for the compare')" -eq 4 ] && pass || fail "cmps: a difference for its compare is not made in A:X (#1345)"
[ "$(awk '/proc _fshl__/,/endproc/' $T/plc.s | grep -c 'then << in place')" -eq 3 ] && pass || fail "fshl: x = (x + y) << k does not shift the high byte in A (#1345)"
awk '/proc _fshl__/,/endproc/' $T/plc.s | grep -v '^\s*;' | tr '\n' ' ' | grep -qE '(adc|sbc) \$[0-9A-F]{2}\s+asl \$[0-9A-F]{2}\s+rol a\s+sta \$[0-9A-F]{2}' && pass || fail "fshl: no asl lo / rol a after the high byte's adc (#1345)"
[ "$(awk '/proc _bitsout__/,/endproc/' $T/plc.s | grep -c "and #1 as the shift's carry")" -eq 2 ] && pass || fail "bitsout: x & 1 is not the shift's carry (#1345)"
awk '/proc _bitsout__/,/endproc/' $T/plc.s | grep -q 'lsr.16 .AX\|asr.16 .AX' && fail "bitsout: x >>= 1 is not shifted in place (#1345)" || pass
grep -q "increment-sink\] _decode.*write moved after v[0-9]*'s last use (a copy of its old value)" <<< "$plr" && pass || fail "bitbuf's write is not moved after its old value's read (#1345)"
awk '/proc _decode/,/endproc/' $T/pl.s | grep -v '^\s*;' | grep -A1 -E '^\s+asr \$[0-9A-F]{2}$' | grep -qE '^\s+ror \$[0-9A-F]{2}$' && pass || fail "bitbuf >>= 1 is not shifted in place (#1345)"
awk '/proc _orbits/,/endproc/' $T/pl.s | grep -v '^\s*;' | grep -A1 -E '^\s+ora \$10$' | grep -qE '^\s+sta \$10$' && pass || fail "x |= a byte is not made on the low byte (#1345)"

# p[k] = tbl[p[k]] (#1345): the loop's accesses (p),y with Y = k, the table
# read with X: ldy #0 / lda (p),y / tax / lda tbl,x / sta (p),y / iny
./bin/cc45 -O2 -c src/test-resources/test_table_x_xemu.c -o $T/tx.o45 >/dev/null 2>&1
txd=$(./bin/objdump45 -d $T/tx.o45 | awk '/<_sub__/,/rts/' | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | awk '{print $1}' | tr '\n' ' ')
grep -q "ldy lda tax lda sta iny cpy bcc rts" <<< "$txd" && pass || fail "p[k] = tbl[p[k]] not (p),y with the table through X: $txd (#1345)"

# copies sharing a location (#1353): a temporary copied from a pool
# temporary or a parameter is on its bytes (no lda / sta of the same place);
# puff2's s->cnt++ indexing with the old count: the update after the read;
# a copy of a parameter across a call keeps its own bytes
cat > $T/co.c <<'EOF2'
struct st { unsigned char *in; unsigned int cnt; long acc; };
long fp(struct st *s, int n) { while (n-- > 0) s->acc = (s->acc << 2) + s->in[s->cnt++]; return s->acc; }
int id(int x);
int pc(int a, int b) { int c = a; int r = id(b + 1); return c * 3 + r; }
EOF2
cot=$(./bin/cc45 -O2 -Roptir -S $T/co.c -o $T/co.s 2>&1)
grep -q "increment-sink\] _fp.* moved after v[0-9]*'s last use" <<< "$cot" && pass || fail "s->cnt++'s update is not moved after the read through the old count"
[ -z "$(./bin/cc45 -O2 -fno-sink-increments -Roptir -S $T/co.c -o $T/co2.s 2>&1 | grep 'increment-sink')" ] && pass || fail "-fno-sink-increments still moves updates"
python3 - "$T/co.s" <<'EOF2' && pass || fail "a copy into the bytes it is copied from is still made"
import re, sys
L = [l.split(';')[0].strip() for l in open(sys.argv[1])]
L = [l for l in L if l and not l.startswith('.')]
for i in range(len(L) - 3):
    m = [re.fullmatch(r'(lda|ldx|sta|stx) (\$[0-9A-F]{2})', L[i + k]) for k in range(4)]
    if all(m) and [x.group(1) for x in m] == ['lda', 'ldx', 'sta', 'stx'] and \
       m[0].group(2) == m[2].group(2) and m[1].group(2) == m[3].group(2):
        sys.exit(1)
EOF2
CC45_NO_COALESCE=1 ./bin/cc45 -O2 -fno-sink-increments -S $T/co.c -o $T/co3.s 2>/dev/null
con=$(awk '/^_fp__sac:/,/rts/' $T/co.s | grep -cE '^ +[a-z]')
coff=$(awk '/^_fp__sac:/,/rts/' $T/co3.s | grep -cE '^ +[a-z]')
[ "$con" -gt 0 ] && [ "$con" -lt "$coff" ] && pass || fail "fp() is not shorter with copies coalesced ($con, $coff without)"
# a byte load read in the op after it (#1345): AES's AddRoundKey is
# lda (key),y / eor (state),y / sta (state),y; a constant address stays lda $D012
printf 'typedef unsigned char u8;\nvoid ark(u8 (*s)[4][4], const u8 *rk) { u8 i, j; for (i = 0; i < 4; ++i) for (j = 0; j < 4; ++j) (*s)[i][j] ^= rk[i * 4 + j]; }\nu8 rl(void) { return *(volatile u8 *)0xD012 ^ 0x55; }\n' > $T/lo.c
$CC -S $T/lo.c -o $T/lo.s 2>/dev/null
awk '/^_ark/,/rts/' $T/lo.s | grep -qE 'eor \(\$[0-9A-F]+\),y' && pass || fail "AddRoundKey's xor does not read its byte in place"
awk '/^_rl/,/rts/' $T/lo.s | grep -q "D012" && pass || fail "a constant address is not read as an absolute load"
# AES's xtime: asl / bcc / eor #27, not the sign mask's cpy #$80 / adc #$ff
printf 'typedef unsigned char u8;\nu8 xt(u8 x) { return (u8)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }\n' > $T/xt.c
$CC -S $T/xt.c -o $T/xt.s 2>/dev/null
awk '/^_xt/,/rts/' $T/xt.s | grep -q "eor #27" && ! awk '/^_xt/,/rts/' $T/xt.s | grep -q "adc #255" && pass ||
    fail "xtime is not asl / bcc / eor #27 ($(awk '/^_xt/,/rts/' $T/xt.s | grep -vE '^ *[.;]' | tr -s ' ' | tr '\n' ';'))"
# a shift count passed a constant by some calls (#1345: puff2's bits(s, 1)):
# those of the most frequent constant go to a static copy with it, the shift
# by a constant there; none at -Os
printf 'static unsigned long acc;\nstatic unsigned int take(unsigned char need) { unsigned int r = (unsigned int)(acc & ((1UL << need) - 1)); acc >>= need; return r; }\nunsigned int f(unsigned char k) { return take(1) + take(1) + take(5) + take(k); }\n' > $T/shc.c
$CC -Roptir -S $T/shc.c -o $T/shc.s 2>&1 | grep -q "static copy _take__shc__shc for the 2 calls whose shift count need is 1" && pass || fail "a shift count's constant gets no static copy"
$CC -Os -Roptir -S $T/shc.c -o $T/shc2.s 2>&1 | grep -q "shift count" && fail "-Os copies a function for a shift count" || pass

# StaticInline (#1345): a static function called once is inlined on the IR
# and removed; one called twice is not; a leaf with a loop stays out of a
# caller that calls something else; none at -Os
printf 'unsigned char a[8], b, c, d;\nvoid ext(void);\n#define BODY(k) b = (unsigned char)(k * 3 + a[k]); c = (unsigned char)(b ^ a[k + 1]); d = (unsigned char)(c + a[k + 2]); b ^= a[d & 7]; c += a[b & 7]; d ^= a[c & 7]; b += a[d & 7]; c ^= a[b & 7]; d += a[c & 7]; b ^= a[d & 7]; c += a[b & 7]; d ^= a[c & 7];\nstatic void once(unsigned char k) { BODY(k) }\nstatic void twice(unsigned char k) { BODY(k) }\nstatic void fill(void) { unsigned char i; for (i = 0; i < 8; i++) { a[i] = (unsigned char)(i * 5); b ^= a[i]; c += b; d ^= c; } }\nstatic void __attribute__((noinline)) kept(unsigned char k) { BODY(k) }\nvoid f(unsigned char k) { once(k); twice(k); twice(1); kept(k); }\nvoid g(void) { fill(); ext(); }\n' > $T/si.c
out=$($CC -Roptir -S $T/si.c -o $T/si.s 2>&1)
grep -q "^\[staticinline\] _kept__si" <<< "$out" && fail "a noinline function is inlined on the IR" || pass
$CC -fno-inline-small-functions -Roptir -S $T/si.c -o $T/si3.s 2>&1 | grep -q "^\[staticinline\]" && fail "-fno-inline-small-functions inlines on the IR" || pass
grep -q "^\[staticinline\] _once__si: removed" <<< "$out" && pass || fail "a static function called once is not inlined and removed"
grep -q "^\[staticinline\] _twice__si" <<< "$out" && fail "a static function called twice is inlined" || pass
grep -q "^\[staticinline\] _fill__si" <<< "$out" && fail "a leaf with a loop is inlined into a caller with other calls" || pass
$CC -Os -Roptir -S $T/si.c -o $T/si2.s 2>&1 | grep -q "^\[staticinline\]" && fail "-Os inlines a static function on the IR" || pass

# ca45 pass: tail calls (JSR + RTS -> JMP)
printf 'void g(void);\nvoid f(void) { g(); }\n' > $T/tail.c
$CC -c $T/tail.c -o $T/tail.o45 >/dev/null 2>&1
./bin/objdump45 -d $T/tail.o45 2>/dev/null | grep -qi "jmp" && pass || fail "tail call is not a JMP by default"
$CC -c -fno-tail-call-optimization $T/tail.c -o $T/tail.o45 >/dev/null 2>&1
./bin/objdump45 -d $T/tail.o45 2>/dev/null | grep -qi "jsr" && pass || fail "-fno-tail-call-optimization keeps the JMP"

# inline-small-functions: on at -O2, off with -fno-
printf 'static int sq(int x) { return x * x; }\nint f(int a) { return sq(a) + 1; }\n' > $T/inl.c
$CC -S -O2 $T/inl.c -o $T/inl.s >/dev/null 2>&1
grep -qE "(jsr|jmp) _sq" $T/inl.s && fail "sq is not inlined at -O2" || pass
$CC -S -O2 -fno-inline-small-functions $T/inl.c -o $T/inl.s >/dev/null 2>&1
grep -q "jsr _sq" $T/inl.s && pass || fail "-fno-inline-small-functions still inlines"

# devirtualization: a single implementation is called directly
cat > $T/dv.c <<'EOF'
struct A { int v; virtual int get() { return this->v; } };
int f(struct A *a) { return a->get(); }
EOF
$CC -S $T/dv.c -o $T/dv.s >/dev/null 2>&1
grep -q "jsr _A__get" $T/dv.s && pass || fail "the virtual call is not devirtualized"
$CC -S -fno-devirtualization $T/dv.c -o $T/dv.s >/dev/null 2>&1
grep -qE "(jsr|jmp) _A__get" $T/dv.s && fail "-fno-devirtualization still calls directly" || pass

# Diagnostics
out=$($CC -S --future -fprocedure-inlining $SRC -o $T/t.s 2>&1)
echo "$out" | grep -q "optimization 'procedure-inlining' is not implemented yet" && pass || fail "--future does not warn for -fprocedure-inlining"
out=$($CC -S -fprocedure-inlining $SRC -o $T/t.s 2>&1)
echo "$out" | grep -q "not implemented" && fail "unimplemented optimization warns without --future" || pass
printf '#pragma cc45 optimize(cross-function-inlining)\nint main(void) { return 0; }\n' > $T/fut.c
out=$($CC -S --future $T/fut.c -o $T/fut.s 2>&1)
echo "$out" | grep -q "optimization 'cross-function-inlining' is not implemented yet" && pass || fail "--future does not warn for the pragma"
out=$($CC -S -fno-constant-folding $SRC -o $T/t.s 2>&1)
echo "$out" | grep -q "cannot be disabled" && pass || fail "-fno-constant-folding does not warn"
out=$($CC -S -fbogus-option $SRC -o $T/t.s 2>&1); rc=$?
echo "$out" | grep -q "unknown option '-fbogus-option'" && [ $rc -eq 0 ] && pass || fail "an unknown -f option is not a warning"

# a name that is both a file-scope variable and a function is an error
printf 'int x;\nint x(void) { return 1; }\n' > $T/dup.c
out=$($CC -c $T/dup.c -o $T/dup.o45 2>&1); rc=$?
echo "$out" | grep -q "'x' redeclared as a different kind of symbol" && [ $rc -ne 0 ] && pass || fail "a variable and a function of the same name are not an error"
# ... also one name of a declaration of several (#331: extern unsigned long a,
# save_line; with a static function save_line used the function's address)
printf 'extern unsigned long a, x, b;\nstatic void x(unsigned int n) { (void)n; }\nunsigned long f(void) { x(1); return a; }\n' > $T/dup2.c
out=$($CC -c $T/dup2.c -o $T/dup2.o45 2>&1); rc=$?
echo "$out" | grep -q "'x' redeclared as a different kind of symbol" && [ $rc -ne 0 ] && pass || fail "a variable of a declaration group and a function of the same name are not an error"

# const between the stars (#334): T *const *p is a modifiable pointer to const
# pointers (*p and p[i] are read-only, p and **p are not); int **const *p's
# *p is the const one; the const pointers of a declaration of several names
# (int *a, *const q) stay read-only after it
n334=0
while IFS='|' read -r want code; do
    n334=$((n334 + 1))
    printf '%s\n' "$code" > $T/c334_$n334.c
    if $CC -c $T/c334_$n334.c -o $T/c334.o45 >/dev/null 2>&1; then got=ok; else got=err; fi
    [ "$got" = "$want" ] && pass || fail "#334 case $n334 ($want expected): $code"
done <<'EOF334'
ok|static const int a = 1, b = 2; static const int *const tbl[2] = {&a, &b}; static const int *const *p; int main(void) { p = tbl; return **p; }
ok|int main(void) { static const int a = 1; const int *const t[1] = {&a}; const int *const *p; p = t; return **p; }
err|static int *const *p; static int *q; int main(void) { *p = q; return 0; }
err|int main(void) { static int *q; int *const *p = 0; p[0] = q; return 0; }
ok|static int **pp; int main(void) { static int x; int *const *p = pp; **p = 1; return x; }
err|static int **const r; int main(void) { r = 0; return 0; }
err|int main(void) { static int *y; int *a, **const r = &y; r = 0; return 0; }
err|int main(void) { static int x; int *a, *const q = &x; q++; return 0; }
err|int main(void) { static int *q; int *a, *const *p = 0; *p = q; return 0; }
ok|int main(void) { static int *q, *r; int *const *p = &q; p = &r; return 0; }
err|int main(void) { static int *xp; int **const *p = 0; *p = &xp; return 0; }
ok|int main(void) { static int x; int **const *p = 0; **p = &x; return 0; }
ok|typedef int *const cip; static cip *p; static cip t[1]; int main(void) { p = t; return 0; }
ok|int f(int *const *p) { p = 0; return 0; } int main(void) { return f(0); }
EOF334

# a constant first operand of a commutative op is seen like a second one:
# 0 ^ x, 1 * x (also long) and 4 * x simplify like x ^ 0, x * 1, x * 4; a
# constant of another width (x ^ 0 on a char or long: a zext of the 0) too
printf 'unsigned a(unsigned x) { return 0 ^ x; }\nunsigned b(unsigned x) { return 1 * x; }\nunsigned long c(unsigned long x) { return 1 * x; }\nunsigned d(unsigned x) { return 4 * x; }\nunsigned char e(unsigned char x) { return x ^ 0; }\nunsigned long f(unsigned long x) { return x ^ 0; }\n' > $T/alg.c
out=$(CC45_DUMP_IR=1 $CC -c $T/alg.c -o $T/alg.o45 2>&1)
if ! echo "$out" | grep -qE "= (xor|mul_u|mul) " && echo "$out" | grep -q "= shl i16"; then pass; else fail "0^x / 1*x / 4*x not simplified"; fi

# all ones on either side of & and | (also written -1), and x & x / x | x on
# a char (the same operand only after type narrowing)
printf 'unsigned a(unsigned x) { return 0xFFFF & x; }\nsigned b(signed x) { return x & -1; }\nunsigned long c(unsigned long x) { return x & 0xFFFFFFFFUL; }\nunsigned char d(unsigned char x) { return x & x; }\nunsigned char e(unsigned char x) { return x | x; }\n' > $T/ones.c
out=$(CC45_DUMP_IR=1 $CC -c $T/ones.c -o $T/ones.o45 2>&1)
if ! echo "$out" | grep -qE "= (and|or) "; then pass; else fail "all-ones & / x&x on a char not simplified"; fi
printf 'unsigned a(unsigned x) { return 0xFFFF | x; }\nsigned b(signed x) { return -1 | x; }\n' > $T/ones2.c
out=$(CC45_DUMP_IR=1 $CC -c $T/ones2.c -o $T/ones2.o45 2>&1)
if ! echo "$out" | grep -qE "= or " && [ "$(echo "$out" | grep -c "const i16 65535")" = 2 ]; then pass; else fail "all-ones | not simplified"; fi

# a variable assigned a constant once, before any read, is that constant
printf 'unsigned a(unsigned x) { unsigned one = 1; return one * x; }\nunsigned b(unsigned x, unsigned k) { k = 0; return k ^ x; }\n' > $T/cvar.c
out=$(CC45_DUMP_IR=1 $CC -c $T/cvar.c -o $T/cvar.o45 2>&1)
if ! echo "$out" | grep -qE "= (xor|mul_u|mul) "; then pass; else fail "constant through a variable not propagated"; fi

# an int parameter every call passes 0-255 is a byte when its uses cost
# nothing zero-extended (an add, a compare), not when one would (a multiply),
# nor in a function other files can call
printf 'volatile unsigned w = 1000;\nstatic unsigned add(unsigned p, unsigned x) { return x + p > 1200; }\nstatic unsigned mul(unsigned p, unsigned x) { return x * p; }\nunsigned pub(unsigned p, unsigned x) { return x + p; }\nint main(void) { return add(200, w) + add(7, w) + mul(3, w) + pub(4, w); }\n' > $T/pn.c
# (-fno-const-args: mul's one call passes 3, which would make p a constant, #823)
$CC -S -fno-inline-small-functions -fno-const-args $T/pn.c -o $T/pn.s 2>/dev/null
if grep -q "proc _add__pn, B#@_p_p, W#@_p_x" $T/pn.s && grep -q "proc _mul__pn, W#@_p_p" $T/pn.s &&
   grep -q "proc _pub, W#@_p_p" $T/pn.s; then pass; else fail "param narrowing ($(grep 'proc _' $T/pn.s | tr '\n' ' '))"; fi
$CC -S -fno-inline-small-functions -fno-const-args -fno-param-narrowing $T/pn.c -o $T/pn2.s 2>/dev/null
grep -q "proc _add__pn, W#@_p_p" $T/pn2.s && pass || fail "-fno-param-narrowing still narrows"

# a temporary's register that nothing reads is not written (a[i]: the index
# and the element were stored to $30/$31 and $34/$35 and never read)
printf 'int a[10];\nvolatile unsigned i;\nint f(void) { return a[i]; }\n' > $T/dps.c
$CC -S $T/dps.c -o $T/dps.s 2>/dev/null
if awk '/proc _f/{p=1} /endproc/{p=0} p' $T/dps.s | grep -qE "^ +st[axyzq] [$][3-7][0-9A-F]"; then
    fail "dead stores to pool registers kept ($(awk '/proc _f/{p=1} /endproc/{p=0} p' $T/dps.s | grep -E '^ +st' | tr '\n' ' '))"
else pass; fi
CC45_NO_POOL_PRUNE=1 $CC -S $T/dps.c -o $T/dps2.s 2>/dev/null
awk '/proc _f/{p=1} /endproc/{p=0} p' $T/dps2.s | grep -qE "^ +sta [$]3" && pass || fail "CC45_NO_POOL_PRUNE=1 does not keep the stores"

# Loop rotation (#138): the test after the body, entered by a branch: one
# backward conditional branch and the entry's bra, no branch back
# (compiled in $T: the size trial's temporary objects go to the current
# directory, and other test scripts may be compiling in this one meanwhile)
TCC() { (cd $T && "$OLDPWD/bin/cc45" "$@"); }
printf 'unsigned char buf[100];\nvoid fill(unsigned char n) { unsigned char i; for (i = 0; i < n; i++) buf[i] = i; }\n' > $T/rot.c
TCC -O2 -c rot.c -o rot.o45 2>/dev/null
dis=$(./bin/objdump45 -d $T/rot.o45 | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | awk '{print $1}' | tr '\n' ' ')
case "$dis" in
    *"bra "*"bcc rts"*) pass ;;
    *) fail "a for loop is not rotated: $dis" ;;
esac
# ... kept only where the function is no larger (both ways assembled), none
# under -Os, always with -frotate-loops
printf 'unsigned int count(unsigned int n) { unsigned int c = 0, k = 0; while (k < n) { if (k & 1) c++; k++; } return c; }\n' > $T/rot2.c
TCC -O2 -Roptir -c rot2.c -o rot2.o45 2>&1 | grep -q "^\[rotate\] _count: kept" && pass || fail "the size trial does not keep count's rotation"
TCC -Os -Roptir -c rot2.c -o rot2.o45 2>&1 | grep -q "^\[rotate\]" && fail "-Os rotates loops" || pass
TCC -Os -frotate-loops -Roptir -c rot2.c -o rot2.o45 2>&1 | grep -q "^\[rotate\] _count .*@while_cond0 after" && pass || fail "-Os -frotate-loops does not rotate"
ls $T/temp_*_trial* >/dev/null 2>&1 && fail "trial files left behind" || pass
# ... entered at the body when its first test is known to pass (#1272): the
# counter set to a constant before it, i = 0 < 5: no bra, one bcc back
# (5: a loop of at most 4 passes is unrolled at -O2, #1345)
printf 'unsigned char buf[100];\nvoid fill4(void) { unsigned char i; for (i = 0; i < 5; i++) buf[i] = i; }\n' > $T/rot3.c
TCC -O2 -Roptir -c rot3.c -o rot3.o45 2>&1 | grep -q "^\[rotate\] _fill4: kept (14 -> 12 bytes)" && pass || fail "fill4's rotation not kept at 12 bytes"
dis=$(./bin/objdump45 -d $T/rot3.o45 | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | awk '{print $1}' | tr '\n' ' ')
[ "$dis" = "ldy tya sta iny cpy bcc rts " ] && pass || fail "fill4's loop entered by a branch: $dis"
# ... and not at -O2 where its latch steps a pointer by a row (#1272: the
# step's bcc is the way round unrotated, one branch a pass; rotated, two)
printf 'unsigned int m[10][20];\nunsigned int col(unsigned char j) { unsigned int s = 0; unsigned char i; for (i = 0; i < 10; i++) s += m[i][j]; return s; }\n' > $T/rot4.c
TCC -O2 -Roptir -c rot4.c -o rot4.o45 2>&1 | grep -q "^\[rotate\]" && fail "col's loop rotated at -O2" || pass
# (not counted down: LoopCountDown tests it at the bottom already, #1345)
TCC -O2 -frotate-loops -fno-loop-count-down -Roptir -c rot4.c -o rot4.o45 2>&1 | grep -q "^\[rotate\] _col" && pass || fail "-frotate-loops does not rotate col's loop"

# cc45's own base-page block (-fno-lto: no link-time choice): the 16-byte cap
# is the shared block's (#1272). mm's six pointers and three counters took 15
# bytes before sharing, and s, sum after them were left in memory; shared,
# the block was 9 bytes: now they join it (15 bytes) and nothing of mm's
# stays in memory
cat > $T/hot.c <<'EOF'
#define N 20
unsigned int A[N][N], B[N][N], C[N][N];
extern unsigned char seed;
void t(void);
void u(unsigned long v);
void mm(void) {
    unsigned char i, j, k; unsigned int s; unsigned long sum = 0;
    for (i = 0; i < N; i++) for (j = 0; j < N; j++) { A[i][j] = i + j + seed; B[i][j] = i * 3 + j; }
    t();
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++) {
            s = 0;
            for (k = 0; k < N; k++) s += A[i][k] * B[k][j];
            C[i][j] = s;
        }
    for (i = 0; i < N; i++) for (j = 0; j < N; j++) sum += C[i][j];
    u(sum);
}
EOF
TCC -O2 -fno-lto -c hot.c -o hot.o45 2>/dev/null
[ "$(./bin/nm45 $T/hot.o45 | awk '$3 == "cc45.zarsize._mm" {print $1}')" = 0000000f ] && pass || fail "mm's block not 15 bytes"
[ "$(./bin/objdump45 -d $T/hot.o45 | grep -c '_mm__ar')" = 0 ] && pass || fail "mm's s or sum left in memory"

# ca45: mul.16 .AX, b with b's bytes stored into the pool just before it and
# dead after it: stored into the multiplier ($D774) instead (#1272). Only _ok:
# _arm stores b+1 on one path only, _after reads b after the multiply, _into
# is entered between the stores and the multiply
cat > $T/mula.s45 <<'EOF'
proc _ok
    .var cc45.fp = 0
    lda $10
    ldx $11
    sta $32
    stx $33
    lda $12
    asl
    bcc @n
    inx
@n:
    ldx $13
    mul.16 .AX, $32
    sta $40
    stx $41
    rts
endproc
proc _arm
    .var cc45.fp = 0
    lda $10
    ldx $11
    sta $32
    lda $12
    bcc @n
    stx $33
@n:
    ldx $13
    mul.16 .AX, $32
    sta $40
    stx $41
    rts
endproc
proc _after
    .var cc45.fp = 0
    lda $10
    ldx $11
    sta $32
    stx $33
    lda $12
    ldx $13
    mul.16 .AX, $32
    clc
    adc $32
    sta $40
    stx $41
    rts
endproc
proc _into
    .var cc45.fp = 0
    lda $10
    ldx $11
    sta $32
    stx $33
@in:
    lda $12
    ldx $13
    mul.16 .AX, $32
    sta $40
    stx $41
    dec $14
    bne @in
    rts
endproc
EOF
n=$(./bin/ca45 -O2 -c -Roptimizer $T/mula.s45 -o $T/mula.o45 2>&1 | grep -c "\[mul-arg\]")
[ "$n" = 1 ] && pass || fail "mul-arg applied $n times, not once (_ok only)"
dis=$(./bin/objdump45 -d $T/mula.o45 | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | awk '{print $1, $2}' | tr '\n' ';')
case "$dis" in
    "lda \$10;ldx \$11;sta MATH_ARG20;stx MATH_ARG21;lda \$12;asl a;bcc "*";inx ;ldx \$13;sta MATH_ARG10;stx MATH_ARG11;ldx MATH_PRODUCT1;lda MATH_PRODUCT0;"*) pass ;;
    *) fail "_ok's multiply: $dis" ;;
esac
[ "$(./bin/objdump45 -d $T/mula.o45 | grep -c 'lda.\$32')" = 3 ] && pass || fail "_arm / _after / _into do not copy b into the multiplier"
# ... from C: a dot product's element, through cc45's asl / bcc / inx of an index
printf 'unsigned int a[10][10], b[10][10];\nunsigned int dot(unsigned char r, unsigned char c) { unsigned int s = 0; unsigned char k; for (k = 0; k < 10; k++) s += a[r][k] * b[k][c]; return s; }\n' > $T/mul1.c
TCC -O2 -S mul1.c -o mul1.s 2>/dev/null
./bin/ca45 -O2 -c -Roptimizer $T/mul1.s -o $T/mul1.o45 2>&1 | grep -q "\[mul-arg\] mul.16 .AX" && pass || fail "dot's multiply copies its operand"
# ca45: ldax #label reads no base-page byte (it made the whole pool live,
# #1272): the first store to $34, overwritten before it is read, goes
cat > $T/ldaxl.s45 <<'EOF'
.extern _g
proc _f
    .var cc45.fp = 0
    lda $10
    sta $34
    ldax #_tab
    sta $0400
    stx $0401
    jsr _g
    lda $11
    sta $34
    jsr _g
    lda $34
    sta $0402
    rts
endproc
_tab: .byte 1, 2
EOF
./bin/ca45 -O2 -c $T/ldaxl.s45 -o $T/ldaxl.o45 >/dev/null 2>&1
[ "$(./bin/objdump45 -d $T/ldaxl.o45 | grep -c 'sta.\$34')" = 1 ] && pass || fail "the dead store to \$34 kept across an ldax #label"

# ca45: a label reached only by a backward branch (a reset label between)
# starts with the registers at the branch: f's body does not reload A; g's
# label has two branches to it, so it does
cat > $T/onebr.s45 <<'EOF'
proc _f
    bra @t
@b:
    lda $30
    sta $40
    sta $41
    sta $42
    ldy #0
@t:
    lda $30
    cmp #10
    bcc @b
    rts
endproc
proc _g
    bra @t
@b:
    lda $30
    sta $40
    sta $41
    sta $42
    ldy #0
@t:
    lda $30
    cmp #10
    bcc @b
    beq @b
    rts
endproc
EOF
./bin/ca45 -c $T/onebr.s45 -o $T/onebr.o45 >/dev/null 2>&1
n=$(./bin/objdump45 -d $T/onebr.o45 | grep -c 'lda	\$30')
[ "$n" = 3 ] && pass || fail "ca45: a one-branch label's registers (lda \$30 left: $n, expected 3)"
# #pragma cc45 optimize(off) / (on): the functions between compiled as
# written (no IR pass, no inlining in or of them, ca45's passes left out),
# those after optimized again; in a body, that function only
cat > $T/noopt.c <<'EOF'
static unsigned char g;
static unsigned char twice(unsigned char x) { return x + x; }
#pragma cc45 optimize(off)
static unsigned char asis(unsigned char a) { unsigned char t = a * 4; g = 1; g = 2; return twice(t); }
#pragma cc45 optimize(on)
unsigned char inbody(unsigned char a) {
#pragma cc45 optimize(off)
    return twice(a * 4);
}
unsigned char after(unsigned char a) { g = 1; g = 2; return twice(a * 4) + asis(a); }
EOF
out=$($CC -S -Roptir $T/noopt.c -o $T/noopt.s 2>&1)
echo "$out" | grep -qE "^\[[a-z]+\] _(asis|inbody)" && fail "an IR pass ran on an optimize(off) function" || pass
echo "$out" | grep -qE "^\[[a-z]+\] _after" && pass || fail "the passes do not run after optimize(on)"
[ "$(grep -c '\.noopt_start' $T/noopt.s)" = 2 ] && [ "$(grep -c '\.noopt_end' $T/noopt.s)" = 2 ] && pass || fail "optimize(off) functions not in .noopt regions"
awk '/proc _asis/,/endproc/' $T/noopt.s | grep -q "jsr _twice" && awk '/proc _inbody/,/endproc/' $T/noopt.s | grep -q "jsr _twice" && pass || fail "a call in an optimize(off) function was inlined"
awk '/proc _after/,/endproc/' $T/noopt.s | grep -qE "(jsr|jmp) _twice" && fail "after optimize(on) twice is not inlined" || pass
awk '/proc _after/,/endproc/' $T/noopt.s | grep -q "jsr _asis" && pass || fail "an optimize(off) function was inlined into its caller"
# ... nor loop rotation, even with -frotate-loops
printf '#pragma cc45 optimize(off)\nunsigned f(unsigned char n) { unsigned s = 0; unsigned char i; for (i = 0; i < n; i++) s += i; return s; }\n' > $T/noopt2.c
$CC -frotate-loops -Roptir -c $T/noopt2.c -o $T/noopt2.o45 2>&1 | grep -q "^\[rotate\]" && fail "loop rotation in an optimize(off) function" || pass
# ca45 leaves the code alone: asis keeps both stores to g and its doubled ldx #0
$CC -c $T/noopt.c -o $T/noopt.o45 2>&1 | grep -q "unknown directive" && fail "ca45 does not know .noopt_end" || pass
# (only code left as written has it: the doubled ldx #0 of a zero extension)
dis=$(./bin/objdump45 -d $T/noopt.o45 | grep -E "^\s+[0-9a-f]{4}:" | cut -f3- | tr '\n' ';')
case "$dis" in *"ldx	#\$00;ldx	#\$00;"*) pass ;; *) fail "ca45 changed an optimize(off) function" ;; esac

# -ffast-float / -Ospeed: float + - * / and comparisons by the RAM routines
# (__ffast_*); -fno-fast-float after -Ospeed, plain -O3: the ROM's
printf 'float f(float a, float b) { return a < b ? a * b + a / b : a - b; }\n' > $T/ff.c
ffs() { ./bin/cc45 "$@" -S $T/ff.c -o $T/ff.s 2>/dev/null && grep -c 'jsr __ffast_' $T/ff.s; }
[ "$(ffs -O2 -ffast-float)" = 5 ] && pass || fail "-ffast-float: not all five operations by __ffast_*"
[ "$(ffs -Ospeed)" = 5 ] && pass || fail "-Ospeed does not use the RAM float routines"
[ "$(ffs -Ospeed -fno-fast-float)" = 0 ] && pass || fail "-Ospeed -fno-fast-float still uses them"
[ "$(ffs -O3)" = 0 ] && pass || fail "-O3 uses the RAM float routines"
# the levels (#614): =1 as the bare form, =0 off, no other
[ "$(ffs -O2 -ffast-float=1)" = 5 ] && pass || fail "-ffast-float=1: not all five operations by __ffast_*"
[ "$(ffs -Ospeed -ffast-float=0)" = 0 ] && pass || fail "-ffast-float=0 still uses the RAM float routines"
./bin/cc45 -O2 -ffast-float=2 -S $T/ff.c -o $T/ff.s 2>&1 | grep -q "the level is 0 or 1" && pass || fail "-ffast-float=2 is not refused"

# #485: a float result the next operation uses stays in __float_a; many
# copies between places outside the base page are calls of __f32cpy
# (-O1, -O2, -Os), loops with -fno-float-copy-call and from -O3
ffc() { ./bin/cc45 "$@" -c src/test-resources/test_float_copy_xemu.c -o $T/fc.o45 2>/dev/null && ./bin/nm45 $T/fc.o45 | grep -c ' U __f32cpy'; }
[ "$(ffc -O2)" = 1 ] && pass || fail "-O2: float copies not through __f32cpy"
[ "$(ffc -O2 -fno-float-copy-call)" = 0 ] && pass || fail "-fno-float-copy-call still calls __f32cpy"
[ "$(ffc -O3)" = 0 ] && pass || fail "-O3 calls __f32cpy"
# the short forms (one address, or both operands in one call)
[ "$(./bin/cc45 -O2 -c src/test-resources/test_float_copy_xemu.c -o $T/fc.o45 2>/dev/null && ./bin/nm45 $T/fc.o45 | grep -cE ' U __f32(lda|ldb|sta|ldab)$')" = 4 ] && pass || fail "-O2: float copies not through __f32lda/ldb/sta/ldab"
[ "$(CC45_NO_F32LD=1 ./bin/cc45 -O2 -c src/test-resources/test_float_copy_xemu.c -o $T/fc.o45 2>/dev/null && ./bin/nm45 $T/fc.o45 | grep -cE ' U __f32(lda|ldb|ldab)$')" = 0 ] && pass || fail "CC45_NO_F32LD=1 still calls __f32lda/ldb/ldab"
printf 'float a, b, c, r;\nvoid f(void) { r = a * b + c; }\n' > $T/fa.c
./bin/cc45 -O2 -S $T/fa.c -o $T/fa.s 2>/dev/null
[ "$(grep -c '@__fcpy_[0-9]*:' $T/fa.s)" = 4 ] && pass || fail "a * b + c: $(grep -c '@__fcpy_[0-9]*:' $T/fa.s) float copies, not 4 (a, b, c, r: the product left in __float_a)"

# Byte comparisons (#826, #820): signed chars compared as bytes (no sxt.8 /
# cmp.s16), bit 7 of a byte and a sign tested on N (lda / bmi, no and #$80).
# Whole functions' sizes from the symbol addresses (each up to the next function)
cat > $T/bytecmp.c <<'EOF'
signed char a, b; unsigned char c, m; int n;
void g(void) { if (a <= b) n = 1; }
void f(void) { if (c & 0x80) m = 1; else m = 2; }
void h(void) { if ((signed char)c < 0) m = 1; }
unsigned char crc8(const unsigned char *d, unsigned char len) {
    unsigned char crc = 0, j;
    while (len--) { crc ^= *d++;
        for (j = 8; j; j--)
            if ((crc & 0x80) != 0) crc = (crc << 1) ^ 0x1d;
            else crc <<= 1; }
    return crc;
}
void zz_end(void) { }
EOF
./bin/cc45 -O2 -c $T/bytecmp.c -o $T/bytecmp.o45 2>/dev/null
fsize() {
    ./bin/nm45 $T/bytecmp.o45 | python3 -c '
import sys
s = sorted((int(p[0], 16), p[2]) for p in (l.split() for l in sys.stdin) if len(p) >= 3 and p[1] == "T" and not p[2].endswith("__sac"))
print(next((b - a for (a, n), (b, _) in zip(s, s[1:]) if n == "_" + sys.argv[1]), -1))' "$1"
}
[ "$(fsize g)" -le 29 ] && pass || fail "g (if (a <= b) n = 1; on signed chars): $(fsize g) bytes, the whole function (73 before #826; 29 expected)"
[ "$(fsize h)" -le 11 ] && pass || fail "h (if ((signed char)c < 0) m = 1;): $(fsize h) bytes, the whole function (25 before #820; 11 expected: lda / bpl / lda / sta / rts)"
[ "$(fsize f)" -le 17 ] && pass || fail "f (if (c & 0x80) m = 1; else m = 2;): $(fsize f) bytes, the whole function (19 before #820; 17 expected)"
[ "$(fsize crc8)" -le 55 ] && pass || fail "crc8: $(fsize crc8) bytes, the whole function (59 before #820; 55 expected)"
./bin/cc45 -O2 -S $T/bytecmp.c -o $T/bytecmp.s 2>/dev/null
! grep -qE 'sxt\.8|cmp\.s16|and #128' $T/bytecmp.s && grep -q 'bmi' $T/bytecmp.s && pass ||
    fail "byte compares: sxt.8 / cmp.s16 / and #128 left, or no bmi"

# #1122: a call right before the return is cc45's jmp (the callee returns to
# the caller's caller); -fno-tail-call-optimization keeps the jsr; not in an
# __interrupt function (its return is rti)
printf 'void g(unsigned char a);\nvoid f(unsigned char a) { g(a + 1); }\n__interrupt void h(void) { g(1); }\n' > $T/tail.c
./bin/cc45 -O2 -c --save-temps $T/tail.c -o $T/tail.o45 >/dev/null 2>&1; mv temp_*[0-9].s45 $T/tail.s 2>/dev/null; rm -f temp_*.s45
awk '/proc _f(,|$)/,/endproc/' $T/tail.s | grep -q 'jmp _g' && pass || fail "#1122: no jmp _g for the call before f's return"
awk '/proc _h(,|$)/,/endproc/' $T/tail.s | grep -q 'jmp _g' && fail "#1122: a tail jmp in an __interrupt function" || pass
./bin/cc45 -O2 -fno-tail-call-optimization -S $T/tail.c -o $T/tail2.s 2>/dev/null
awk '/proc _f(,|$)/,/endproc/' $T/tail2.s | grep -q 'jmp _g' && fail "#1122: -fno-tail-call-optimization still makes a jmp" || pass
# #1121: no lda of what the instruction before stored; x & 0xFF: only ldx #0
printf 'unsigned char g8; unsigned char *p8;\nvoid s(void) { if (g8) { g8--; *p8 = g8 | 8; } }\nunsigned int lo(unsigned int x) { return x & 0xFF; }\n' > $T/reload.c
./bin/cc45 -O2 -c --save-temps $T/reload.c -o $T/reload.o45 >/dev/null 2>&1; mv temp_*[0-9].s45 $T/reload.s 2>/dev/null; rm -f temp_*.s45
grep -v '^ *[.;]' $T/reload.s | awk '{print $1, $2}' | awk 'p ~ /^sta / && $1 == "lda" && $2 == substr(p, 5) {bad = 1} {p = $0} END {exit !bad}' && fail "#1121: lda X right after sta X" || pass
awk '/proc _lo(,|$)/,/endproc/' $T/reload.s | grep -qi 'and #' && fail "#1121: x & 0xFF still an and" || pass

# #822: a function defined after its caller is inlined as one defined before
# (call7 had a jsr _Proc_7, 27 bytes); not past a global between them
printf 'void Proc_7(int x, int y, int *r);\nint g7;\nvoid call7(void) { Proc_7(2, 3, &g7); }\nvoid Proc_7(int x, int y, int *r) { int t = x + 2; *r = y + t; }\n' > $T/later.c
./bin/cc45 -O3 -S $T/later.c -o $T/later.s 2>/dev/null
sed -n '/proc _call7$/,/endproc/p' $T/later.s | grep -qE '(jsr|jmp) _Proc_7' && fail "#822: Proc_7, defined after call7, not inlined" || pass
printf 'void Proc_7(int x, int y, int *r);\nint g7;\nvoid call7(void) { Proc_7(2, 3, &g7); }\nint between;\nvoid Proc_7(int x, int y, int *r) { int t = x + 2; *r = y + t; }\n' > $T/later2.c
./bin/cc45 -O3 -S $T/later2.c -o $T/later2.s 2>/dev/null
sed -n '/proc _call7$/,/endproc/p' $T/later2.s | grep -qE '(jsr|jmp) _Proc_7' && pass || fail "#822: Proc_7 inlined past a global between it and its caller"

# #823: a static function's parameters every call passes the same constant
# for are constants in its body (the issue's p8: A1, A2, 3, 7): smaller than
# with -fno-const-args, which keeps them parameters
cat > $T/carg.c <<'EOF'
int A1[50]; int A2[50][50];
static void p8(int *a, int (*b)[50], int v, int w) {
    int l = v + 5;
    a[l] = w;
    a[l + 1] = a[l];
    a[l + 30] = l;
    b[l][l] = l;
    b[l + 20][l] = a[l];
}
void caller(void) { p8(A1, A2, 3, 7); }
EOF
tsz() { ./bin/cc45 -O3 "$@" -c $T/carg.c -o $T/carg.o45 2>/dev/null && echo $((16#$(./bin/objdump45 -h $T/carg.o45 | awk '$2 == "TEXT" {print $3}'))); }
on=$(tsz); off=$(tsz -fno-const-args)
[ -n "$on" ] && [ -n "$off" ] && [ "$on" -lt "$off" ] && pass || fail "#823: p8 with constant arguments $on bytes, -fno-const-args $off"
./bin/cc45 -O3 -Roptir -c $T/carg.c -o $T/carg.o45 2>&1 | grep -c '\[constarg\]' | grep -qx 4 && pass ||
    fail "#823: not all four of p8's parameters replaced by their constants"

# #825: a load through a pointer of what a store just wrote there takes the
# stored value (a pointer parameter, p->field); never when what the pointer
# reaches is volatile (volatile T *, a typedef of a volatile type, a struct
# with a volatile member, a cast address), nor past a store through another
# pointer
cat > $T/fwd.c <<'EOF'
struct S { int a, b; };
struct V { int a; volatile int b; };
typedef volatile unsigned char vu8;
int f1(int *a, unsigned char v, int w) { a[v] = w; a[v + 1] = a[v]; return a[v + 1]; }
int f2(struct S *s, int v) { s->b = v; return s->b; }
int n1(volatile int *p) { *p = 1; return *p; }
int n2(vu8 *p) { *p = 1; return *p; }
int n3(struct V *s) { s->b = 1; return s->b; }
int n4(void) { *(volatile unsigned char *)0xD020 = 1; return *(volatile unsigned char *)0xD020; }
int n5(int *a, int *b) { a[1] = 10; b[1] = 20; return a[1]; }
EOF
fwd=$(./bin/cc45 -O2 -Roptir -c $T/fwd.c -o $T/fwd.o45 2>&1 | grep 'is the value stored there')
echo "$fwd" | grep -q '_f1 ' && echo "$fwd" | grep -q '_f2 ' && pass || fail "#825: a[v] / s->b just stored not forwarded"
echo "$fwd" | grep -qE '_n[1-5] ' && fail "#825: forwarded through a volatile target or past a store through another pointer: $(echo "$fwd" | grep -E '_n[1-5] ')" || pass

# #824: &a[l + 1], &a[l + 30] are &a[l] + 2, + 60 (one address, (p),y
# offsets), &b[l + 20] is &b[l] + 2000 (one multiply); p8 not static (its
# parameters stay parameters): 298 bytes before
sed 's/^static void p8/void p8/' $T/carg.c > $T/elem.c
./bin/cc45 -O3 -S $T/elem.c -o $T/elem.s 2>/dev/null
[ "$(grep -c 'mul\.16' $T/elem.s)" -eq 1 ] && pass || fail "#824: p8's rows of b multiplied $(grep -c 'mul\.16' $T/elem.s) times (1 expected)"
esz=$(./bin/cc45 -O3 -c $T/elem.c -o $T/elem.o45 2>/dev/null && echo $((16#$(./bin/objdump45 -h $T/elem.o45 | awk '$2 == "TEXT" {print $3}'))))
[ -n "$esz" ] && [ "$esz" -le 190 ] && pass || fail "#824: p8 (and caller) $esz bytes (298 before; at most 190 expected)"
# #823: with the constant arguments, l = v + 5 is 8 everywhere and every
# access an absolute address (sta _A1+16): no (zp),y left in p8
./bin/cc45 -O3 -S $T/carg.c -o $T/carg.s 2>/dev/null
sed -n '/proc _p8/,/endproc/p' $T/carg.s | grep -qE '\),y|\(\$' && fail "#823: p8 with constant arguments still reaches A1 / A2 through a pointer" || pass
[ -n "$on" ] && [ "$(tsz)" -le 80 ] && pass || fail "#823: p8 with constant arguments (and caller) $(tsz) bytes (259 before; at most 80 expected)"
# #841: the last a[l] is the 7 stored at _A1+16 (not reloaded across the
# stores to _A1+76 and _A2+816), and caller stores none of p8's arguments
sed -n '/proc _p8/,/endproc/p' $T/carg.s | grep -qE 'lda _A1\+16' && fail "#841: p8 reloads a[l] (_A1+16) it stored" || pass
sed -n '/proc _caller/,/endproc/p' $T/carg.s | grep -qE 'st[axq] \$1[0-7]' && fail "#841: caller stores p8's arguments, which p8 never reads" || pass
[ -n "$on" ] && [ "$(tsz)" -le 60 ] && pass || fail "#841: p8 with constant arguments (and caller) $(tsz) bytes (70 before; at most 60 expected)"
# #841: a load of g+o of what was stored there, across stores into other
# globals and other bytes; not across an overlapping store, a store through
# a pointer, a call, for a volatile global
cat > $T/gfwd.c <<'EOF'
int G[8]; int H; volatile int VG;
void ext(void);
int g1(void) { G[0] = 5; H = 3; G[1] = 4; return G[0]; }
int m1(void) { G[2] = 0x1234; ((unsigned char *)G)[5] = 0; return G[2]; }
int m2(int *p) { G[3] = 5; *p = 1; return G[3]; }
int m3(void) { G[4] = 2; ext(); return G[4]; }
int m4(void) { VG = 7; return VG; }
EOF
gf=$(./bin/cc45 -O2 -Roptir -c $T/gfwd.c -o $T/gfwd.o45 2>&1 | grep 'is the value stored at @')
echo "$gf" | grep -q '_g1 ' && pass || fail "#841: G[0] not forwarded across stores to H and G[1]"
echo "$gf" | grep -qE '_m[1-4] ' && fail "#841: forwarded across an overlapping store, a pointer, a call or for a volatile: $(echo "$gf" | grep -E '_m[1-4] ')" || pass
# #840: a struct whose member is a pointer to volatile is not volatile (its
# other members' stores forwarded); a volatile pointer member or a volatile
# member makes it volatile
cat > $T/vmem.c <<'EOF'
struct D { volatile unsigned char *reg; int count; };
struct D2 { volatile unsigned char *a, *b; int count; };
struct N { unsigned char *volatile reg; int count; };
struct N2 { volatile int x; int count; };
int v1(struct D *d, int v) { d->count = v; return d->count; }
int v2(struct D2 *d, int v) { d->count = v; return d->count; }
int w1(struct N *d, int v) { d->count = v; return d->count; }
int w2(struct N2 *d, int v) { d->count = v; return d->count; }
EOF
vm=$(./bin/cc45 -O2 -Roptir -c $T/vmem.c -o $T/vmem.o45 2>&1 | grep 'is the value stored there')
echo "$vm" | grep -q '_v1 ' && echo "$vm" | grep -q '_v2 ' && pass || fail "#840: a struct with a volatile T * member taken as volatile"
echo "$vm" | grep -qE '_w[12] ' && fail "#840: forwarded in a struct with a volatile member: $(echo "$vm" | grep -E '_w[12] ')" || pass

# #1272: b[k][j] in the k loop: j's offset added to the stepped row
# pointer before the loop (a byte's doubling: j < 20), no doubling in it;
# not at -Os, not with -fno-loop-index-fold
cat > $T/ifold.c <<'EOF'
unsigned int B[20][20], S[20];
void f(void) {
    unsigned char j, k; unsigned int s;
    for (j = 0; j < 20; j++) { s = 0; for (k = 0; k < 20; k++) s += B[k][j]; S[j] = s; }
}
EOF
ifc() { ./bin/cc45 "$@" -Roptir -c $T/ifold.c -o $T/ifold.o45 2>&1 | grep -c '\[loop-index-fold\]'; }
[ "$(ifc -O2)" -eq 1 ] && [ "$(ifc -Os)" -eq 0 ] && [ "$(ifc -O2 -fno-loop-index-fold)" -eq 0 ] && pass ||
    fail "#1272: loop-index-fold at -O2 / -Os / -fno-loop-index-fold: $(ifc -O2) / $(ifc -Os) / $(ifc -O2 -fno-loop-index-fold) (1 / 0 / 0 expected)"
./bin/cc45 -O2 -S $T/ifold.c -o $T/ifold.s 2>/dev/null
[ "$(sed -n '/^@for_body5/,/^@for_end\|bne @for_body5/p' $T/ifold.s | grep -c asl)" -eq 0 ] &&
    ! sed -n '/proc _f/,/endproc/p' $T/ifold.s | grep -qE 'inx|__mulc' && pass ||
    fail "#1272: j doubled in the k loop, or as 16 bits before it"

# #1272 item 5: 16-bit elements. A counted loop over a u16 array as a
# pointer tested != its end, the loop not kept (no second copy); the
# address of a[i] stepped by 2 (inw twice) where i is read beside it; not
# where a[j - 1] beside a[j] shares one address computed each pass
cat > $T/wide.c <<'EOF'
unsigned int a[400];
unsigned long g(unsigned int x) {
    unsigned int i, j, v; unsigned long sum = 0;
    for (i = 0; i < 400; i++) { x = x * 3u + 7u; a[i] = x; }
    for (i = 1; i < 400; i++) {
        v = a[i]; j = i;
        while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
    for (i = 0; i < 400; i++) sum += a[i] ^ i;
    return sum;
}
EOF
WR=$(./bin/cc45 -O2 -Roptir -c $T/wide.c -o $T/wide.o45 2>&1)
[ "$(grep -c 'loop-pointer-bound.*tested != &_a\[400\]' <<< "$WR")" -eq 1 ] &&
    ! grep -q 'loop as written kept' <<< "$WR" &&
    [ "$(grep -c 'ADDR_ELEM \*2 .* stepped by 2$' <<< "$WR")" -eq 1 ] &&
    ! grep -q 'ADDR_ELEM \*2 .* stepped by 65534' <<< "$WR" && pass ||
    fail "#1272: 16-bit elements: $(grep -E 'loop-pointer-bound|ADDR_ELEM' <<< "$WR" | tr '\n' ';')"
./bin/cc45 -O2 -S $T/wide.c -o $T/wide.s 2>/dev/null
[ "$(grep -cE '^\s+inw\s' $T/wide.s)" -ge 3 ] && ! grep -qE 'adc #\$?0*2$' $T/wide.s && pass ||
    fail "#1272: a pointer stepped by 2 as inw / inw"
[ "$(./bin/cc45 -Os -Roptir -c $T/wide.c -o $T/wide.o45 2>&1 | grep -c loop-pointer-bound)" -eq 0 ] && pass ||
    fail "#1272: loop-pointer-bound at -Os"

# #1272 item 6: -fauto-striped (-O2 / -O3 / -Os): a static array used only
# as a[i] / a[i].m / sizeof with run-time indexes kept as __striped; not a
# global one, nor one whose address is taken, passed, named in asm, with
# more constant indexes, of bytes, of over 256 elements, of two dimensions,
# whose name another declaration has, or whose struct element is copied
cat > $T/autost.c <<'EOF'
struct M { unsigned char x; unsigned int hp; };
struct A { unsigned char n[2]; };
static unsigned int ok1[50];
static struct M ok2[8];
unsigned int global_arr[50];
static unsigned int taken[8];
static unsigned int passed_arr[8];
static unsigned int in_asm[8];
static unsigned int consts[8];
static unsigned char bytes_arr[8];
static unsigned int big[300];
static unsigned int two[4][4];
static unsigned int dup_name[8];
static struct M whole[4];
static struct A member_arr[4];
extern unsigned int use(const unsigned int *p);
unsigned int f(unsigned char i, unsigned int k) {
    unsigned int s = ok1[i] + ok2[i].hp + global_arr[i] + taken[i] + passed_arr[i] + in_asm[i];
    unsigned int *p = &taken[1];
    struct M m = whole[i];
    { unsigned char dup_name = 3; s += dup_name; }
    s += consts[0] + consts[1] + consts[i] + bytes_arr[i] + big[k] + two[i][i] + dup_name[i] + m.hp;
    s += member_arr[i].n[0];
    __asm__("lda _in_asm");
    return s + *p + use(passed_arr) + sizeof ok1;
}
EOF
AS=$(./bin/cc45 -O2 -Roptir -c $T/autost.c -o $T/autost.o45 2>&1)
[ "$(grep -c 'kept as one plane per byte' <<< "$AS")" -eq 2 ] &&
    grep -q '\[auto-striped\] ok1: 2-byte' <<< "$AS" && grep -q '\[auto-striped\] ok2: 3-byte' <<< "$AS" &&
    grep -q 'taken: not striped, used other' <<< "$AS" && grep -q 'passed_arr: not striped, used other' <<< "$AS" &&
    grep -q 'in_asm: not striped, named in asm' <<< "$AS" && grep -q 'consts: not striped, more constant' <<< "$AS" &&
    grep -q 'dup_name: not striped, its name' <<< "$AS" && grep -q 'whole: not striped, an element of it used whole' <<< "$AS" &&
    grep -q 'big: not striped, 300 elements' <<< "$AS" && grep -q 'member_arr: not striped, its struct' <<< "$AS" &&
    ! grep -qE 'global_arr|bytes_arr|two:' <<< "$AS" && pass ||
    fail "#1272: -fauto-striped decisions: $(tr '\n' ';' <<< "$AS")"
asc() { ./bin/cc45 "$@" -Roptir -c $T/autost.c -o $T/autost.o45 2>&1 | grep -c 'kept as one plane per byte'; }
[ "$(asc -O3)" -eq 2 ] && [ "$(asc -Os)" -eq 2 ] && [ "$(asc -O1)" -eq 0 ] && [ "$(asc -O0)" -eq 0 ] &&
    [ "$(asc -O2 -fno-auto-striped)" -eq 0 ] && [ "$(asc -O1 -fauto-striped)" -eq 2 ] && pass ||
    fail "#1272: -fauto-striped at -O3 / -Os / -O1 / -O0 / -fno / -O1 -fauto-striped: $(asc -O3) / $(asc -Os) / $(asc -O1) / $(asc -O0) / $(asc -O2 -fno-auto-striped) / $(asc -O1 -fauto-striped) (2 2 0 0 0 2 expected)"
./bin/cc45 -O2 -S $T/autost.c -o $T/autost.s 2>/dev/null
grep -qE 'lda _ok1\+50,y' $T/autost.s && grep -qE 'lda _ok2\+(8|16),[xy]' $T/autost.s && pass ||
    fail "#1272: an auto-striped array read by plane"

# #1272: a striped array's a[j - 1] read with j as the index and the -1 in
# the address (no 16-bit sum), read once for the test and the copy (the
# second read the first's value), stored from A/X with the index in Y
cat > $T/stsort.c <<'EOF'
static unsigned int a[200];
void ins(void) {
    unsigned char i, j; unsigned int v;
    for (i = 1; i < 200; i++) {
        v = a[i]; j = i;
        while (j > 0 && a[j - 1] > v) { a[j] = a[j - 1]; j--; }
        a[j] = v;
    }
}
EOF
./bin/cc45 -O2 -S $T/stsort.c -o $T/stsort.s 2>/dev/null
SR=$(./bin/cc45 -O2 -Roptir -c $T/stsort.c -o $T/stsort.o45 2>&1)
grep -q 'lda _a-1,y' $T/stsort.s && grep -q 'lda _a+199,y' $T/stsort.s && [ "$(grep -c 'lda _a-1,y' $T/stsort.s)" -eq 1 ] &&
    ! grep -qE 'sbc|pha|plx' $T/stsort.s && [ "$(grep -c 'stx _a+200,y' $T/stsort.s)" -eq 2 ] &&
    [ "$(grep -c "_a's element read again" <<< "$SR")" -eq 1 ] && pass ||
    fail "#1272: a striped a[j - 1]: offset in the address, read once, stored through Y"

# #1272: the insertion sort's j kept in Y across its inner loop (ca45's loop
# registers: a loop with cmp.16 .AX, mem; j in the function's base-page
# block offered by cc45): dey, not dec / lda of a byte
./bin/objdump45 -d $T/stsort.o45 > $T/stsort.dis 2>/dev/null
grep -qE '\sdey' $T/stsort.dis && ! grep -qE '\sdec\s+\$' $T/stsort.dis && pass ||
    fail "#1272: a loop comparing 16-bit values keeps its byte index in Y"

# #1272: a striped element updated in place: m[i].x += m[i].dx (a signed
# char) is adc _m,y / sta _m,y with the sign-extended byte in A/X, no hidden
# local; m[i].x ^= 3 eor _m,y
cat > $T/stmob.c <<'EOF'
struct Mob { unsigned int x; signed char dx; unsigned char hp; };
static struct Mob m[64];
void step(void) {
    unsigned char i;
    for (i = 0; i < 64; i++) {
        m[i].x += m[i].dx;
        m[i].x ^= 3;
        if (m[i].hp) m[i].hp--;
    }
}
unsigned int get(unsigned char i) { return m[i].x + m[i].hp; }
void put(unsigned char i, signed char d) { m[i].dx = d; m[i].hp = 9; }
EOF
./bin/cc45 -O2 -S $T/stmob.c -o $T/stmob.s 2>/dev/null
grep -q 'adc _m,y' $T/stmob.s && grep -q 'adc _m+64,y' $T/stmob.s && grep -q 'eor _m,y' $T/stmob.s &&
    grep -q 'sta _m+64,y' $T/stmob.s && ! grep -q '__local' $T/stmob.s && pass ||
    fail "#1272: a striped element updated in place (adc / eor a,y; sta a,y)"

# a row pointer's + 1, + 2, + 3 reached as (p),y with ldy #k, not each a
# pointer built, though the row is stored through between them (#1345)
printf 'typedef unsigned char u8;\nvoid mix(u8 (*s)[4]) { u8 i, t; for (i = 0; i < 4; i++) { t = s[i][0] ^ s[i][1] ^ s[i][2] ^ s[i][3]; s[i][0] ^= t; s[i][1] ^= t; s[i][2] ^= t; s[i][3] ^= t; } }\n' > $T/mix.c
./bin/cc45 -O2 -S $T/mix.c -o $T/mix.s 2> /dev/null
[ "$(awk '/^_mix__sac:/,/rts/' $T/mix.s | grep -cE 'adc #[123]$')" = 0 ] && pass || fail "the row's + 1 .. + 3 each a pointer built"

# LICM under -fstrict-aliasing: a pointer field read in a loop whose only
# stores are ints is hoisted (h->tab), not without strict aliasing nor in a
# loop that stores a char (it may write anything; #1345)
cat > $T/lh.c <<'END'
struct S { int n; int m; };
struct H { short *tab; };
void f(struct S *s, const struct H *h) { unsigned char i; for (i = 0; i < 10; i++) s->n += h->tab[i]; }
void g(struct S *s, const struct H *h, char *c) { unsigned char i; for (i = 0; i < 10; i++) { s->n += h->tab[i]; *c = 0; } }
END
lhs=$(./bin/cc45 -O2 -Roptir -S $T/lh.c -o $T/lh.s 2>&1 | grep -c "^\[licm\] _f:")
lhn=$(./bin/cc45 -O2 -fno-strict-aliasing -Roptir -S $T/lh.c -o $T/lh.s 2>&1 | grep -c "^\[licm\] _f:")
lgs=$(./bin/cc45 -O2 -Roptir -S $T/lh.c -o $T/lh.s 2>&1 | grep -c "^\[licm\] _g:")
lgn=$(./bin/cc45 -O2 -fno-strict-aliasing -Roptir -S $T/lh.c -o $T/lh.s 2>&1 | grep -c "^\[licm\] _g:")
[ "$lhs" -gt "$lhn" ] && [ "$lgs" = "$lgn" ] && pass || fail "LICM and strict aliasing: f $lhs/$lhn hoisted, g $lgs/$lgn"

# struct_elem.16 with a base-page name as its base reads it from the base
# page (lda $0A), not as absolute $000A: a MEGA65 program's base page is not
# page 0 (an inner loop's pointer set from a row pointer copied into
# __zp_scratch2 read bank 0's bytes, #1345)
printf 'zs = $0A\n.segment "code"\nproc _f\n    struct_elem.16 $30, zs, #0\n    rts\nendproc\n' > $T/se.s45
./bin/ca45 -c $T/se.s45 -o $T/se.o45 > /dev/null 2>&1
./bin/objdump45 -d $T/se.o45 2>/dev/null | grep -q "a5 0a" && pass || fail "struct_elem.16's base-page name read as absolute"

# a[K + i] with a byte i (#1417): K in the address, the byte the index
# (sta a+K,y), as (a + K)[i] always was; and a constant pointer's p[i] is
# $nnnn,y, no pointer made in the base page
cat > $T/ci.c <<'END'
unsigned char scr[1000];
void f(unsigned char v) { unsigned char i; for (i = 0; i < 40; ++i) scr[280 + i] = v; }
void k(unsigned char v) { unsigned char i; for (i = 0; i < 40; ++i) scr[i + 440] = v; }
unsigned char h(void) { unsigned char i, s = 0; for (i = 0; i < 40; ++i) s += ((unsigned char *)0xC398)[i]; return s; }
END
./bin/cc45 -O2 -S $T/ci.c -o $T/ci.s 2>/dev/null
[ "$(grep -cE 'sta _scr\+(280|440),y' $T/ci.s)" = 2 ] && pass || fail "a[K + i]: the byte not the index (sta _scr+K,y)"
grep -qE 'lda \$C398,y' $T/ci.s && pass || fail "a constant pointer's p[i] not \$C398,y"

# ca45's loop registers decide each proc on its own (#1418): a rewrite in
# one proc that cuts A's sweep short (sieve's 16-bit compare, #1407) put the
# pass before rows' lda $i / tay became ldy $i, and rows' index stayed in
# memory. Both functions in one file: rows' ldy $i still eliminated
cat > $T/lr.c <<'END'
unsigned char flags[2000], s0[80], s1[80], scr[1000];
unsigned int size, col;
unsigned int sieve(void) {
    unsigned int i, k, n = 0;
    for (i = 2; i < size; ++i) if (!flags[i]) { ++n; for (k = i + i; k < size; k += i) flags[k] = 1; }
    return n;
}
void rows(void) {
    const unsigned char *a = s0 + col, *b = s1 + col;
    unsigned char i;
    for (i = 0; i < 40; ++i) { (scr + 280)[i] = a[i]; (scr + 440)[i] = b[i]; }
}
END
./bin/cc45 --target=c64 -O2 -S $T/lr.c -o $T/lr.s45 2>/dev/null
lrr=$(./bin/ca45 --target=c64 -O2 -Roptimizer -c $T/lr.s45 -o $T/lr.o45 2>&1 >/dev/null)
lrc=$(echo "$lrr" | grep -cE '\[(cmp16-hi|join-reload)\]')
lre=$(echo "$lrr" | grep -cE 'lr\.c:1[12]: \[loop-regs\] ldy .* eliminated')
[ "$lrc" -ge 1 ] && [ "$lre" -ge 4 ] && pass || fail "loop registers in rows beside sieve: $lre ldy eliminated ($lrc sweep cuts)"

echo "Optimization switch tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
