#!/bin/bash

# Simple test script for cc45 compiler

CC="./bin/cc45 -O2"
AS="./bin/ca45"

TEST_FILES=(
    "src/test-resources/hello.c"
    "src/test-resources/test_proc.c"
    "src/test-resources/test_control_flow.c"
    "src/test-resources/test_for.c"
    "src/test-resources/test_do_while.c"
    "src/test-resources/test_char.c"
    "src/test-resources/test_ops.c"
    "src/test-resources/test_recursion.c"
    "src/test-resources/test_complex_math.c"
    "src/test-resources/primes.c"
    "src/test-resources/hanoi.c"
    "src/test-resources/guess.c"
    "src/test-resources/hello_world.c"
    "src/test-resources/test_ptr_arith.c"
    "src/test-resources/test_constant_folding.c"
    "src/test-resources/test_ptr_ptr.c"
    "src/test-resources/test_inc_dec.c"
    "src/test-resources/test_char_flow.c"
    "src/test-resources/test_opt_struct.c"
    "src/test-resources/test_preprocessor_ext.c"
    "src/test-resources/test_preproc_final.c"
    "src/test-resources/test_preproc_macros.c"
    "src/test-resources/test_preproc_v3.c"
    "src/test-resources/test_predefined_macros.c"
    "src/test-resources/test_static_assert_pass.c"
    "src/test-resources/test_break_continue.c"
    "src/test-resources/test_switch.c"
    "src/test-resources/test_switch_continue.c"
    "src/test-resources/test_case_range.c"
    "src/test-resources/test_packed_struct.c"
    "src/test-resources/test_interrupt.c"
    "src/test-resources/test_naked.c"
    "src/test-resources/test_i8_arith.c"
    "src/test-resources/test_optimizations.c"
    "src/test-resources/test_dma.c"
    "src/test-resources/test_literal_promotion.c"
    "src/test-resources/test_shift_edge.c"
    "src/test-resources/test_compound_types.c"
    "src/test-resources/test_repeat.c"
    "src/test-resources/test_regparm.c"
    "src/test-resources/test_global_vars.c"
    "src/test-resources/test_anon_struct.c"
    "src/test-resources/test_union.c"
    "src/test-resources/test_arrays.c"
    "src/test-resources/test_ternary.c"
    "src/test-resources/test_global_res.c"
    "src/test-resources/test_generic.c"
    "src/test-resources/test_sub.c"
    "src/test-resources/test_compound.c"
    "src/test-resources/test_for_decl.c"
    "src/test-resources/test_modulo.c"
    "src/test-resources/test_typedef.c"
    "src/test-resources/test_enum.c"
    "src/test-resources/test_zp_clobber.c"
    "src/test-resources/test_dead_store.c"
    "src/test-resources/test_char_local.c"
    "src/test-resources/test_func_args.c"
    "src/test-resources/test_global_struct.c"
    "src/test-resources/test_multi_call.c"
    "src/test-resources/test_mixed_types.c"
    "src/test-resources/test_nested_struct.c"
    "src/test-resources/test_volatile_dse.c"
    "src/test-resources/test_struct_param.c"
    "src/test-resources/test_inline_asm.c"
    "src/test-resources/test_short_circuit.c"
    "src/test-resources/test_type_promotion.c"
    "src/test-resources/test_string_literal.c"
    "src/test-resources/test_operator_precedence.c"
    "src/test-resources/test_cast.c"
    "src/test-resources/test_narrowing_warn.c"
    "src/test-resources/test_func_identifier.c"
    "src/test-resources/test_many_params_locals.c"
    "src/test-resources/test_ptr_precedence.c"
    "src/test-resources/test_bool.c"
    "src/test-resources/test_opt_load_store.c"
    "src/test-resources/test_restrict.c"
    "src/test-resources/test_pragma_heap.c"
    "src/test-resources/test_malloc.c"
    "src/test-resources/stdlib/test_calloc.c"
    "src/test-resources/stdlib/test_realloc.c"
    "src/test-resources/stdlib/test_strnlen.c"
    "src/test-resources/stdlib/test_strlcpy.c"
    "src/test-resources/stdlib/test_strdup.c"
    "src/test-resources/stdlib/test_strtok_r.c"
    "src/test-resources/stdlib/test_strcspn.c"
    "src/test-resources/stdlib/test_strspn.c"
    "src/test-resources/stdlib/test_strstr.c"
    "src/test-resources/stdlib/test_strpbrk.c"
    "src/test-resources/test_static.c"
    "src/test-resources/test_register.c"
    "src/test-resources/test_array_init.c"
    "src/test-resources/test_funcptr.c"
    "src/test-resources/test_variadic.c"
    "src/test-resources/test_short.c"
    "src/test-resources/test_struct_return.c"
    "src/test-resources/test_bitfield.c"
    "src/test-resources/test_compound_literal.c"
    "src/test-resources/test_long.c"
    "src/test-resources/test_preprocessor.c"
    "src/test-resources/test_expr_reentrant.c"
)

mkdir -p build/test

failed=0

for f in "${TEST_FILES[@]}"; do
    if [ ! -f "$f" ]; then
        echo "Skip $f (not found)"
        continue
    fi
    
    filename=$(basename "$f")
    s_file="build/test/${filename%.c}.s45"
    bin_file="build/test/${filename%.c}.bin"
    
    echo "Testing $f..."
    
    # 1. Compile
    $CC -v "$f" -o "$s_file"
    if [ $? -ne 0 ]; then
        echo "FAIL: Compilation failed for $f"
        failed=$((failed + 1))
        continue
    fi
    
    # 2. Assemble: a flat binary; a program that calls the library cannot be
    # one (ca45 rejects the unresolved .extern), so it is assembled as an object
    if ! $AS "$s_file" -o "$bin_file" > build/test/as_flat.log 2>&1; then
        if grep -q "is .extern but no linker resolves it" build/test/as_flat.log &&
           $AS -c "$s_file" -o "${bin_file%.bin}.o45" >/dev/null 2>&1; then
            :
        else
            cat build/test/as_flat.log
            echo "FAIL: Assembly failed for $f"
            failed=$((failed + 1))
            continue
        fi
    fi
    
    echo "SUCCESS: $f"
done

# --- Test -I flag with space-separated path ---
echo "Testing -I flag (space-separated)..."
$CC -v -I lib/include src/test-resources/test_include_flag.c -o build/test/test_include_flag.s45
if [ $? -ne 0 ]; then
    echo "FAIL: -I lib/include (space) failed"
    failed=$((failed + 1))
else
    # (it calls the library: an object, not a flat binary)
    $AS -c build/test/test_include_flag.s45 -o build/test/test_include_flag.o45
    if [ $? -ne 0 ]; then
        echo "FAIL: Assembly failed for test_include_flag.s45 (-I space)"
        failed=$((failed + 1))
    else
        echo "SUCCESS: -I flag (space-separated)"
    fi
fi

echo "Testing -I flag (no space)..."
$CC -v -Ilib/include src/test-resources/test_include_flag.c -o build/test/test_include_flag_nospace.s45
if [ $? -ne 0 ]; then
    echo "FAIL: -Ilib/include (no space) failed"
    failed=$((failed + 1))
else
    echo "SUCCESS: -I flag (no space)"
fi

echo "Testing that -I is searched before the library's headers (#977)..."
# a -I directory's string.h stands for the library's; CC45_INCLUDE after -I;
# without either, the library's
rm -rf build/test/inc977 && mkdir -p build/test/inc977/a build/test/inc977/b
printf '#define WHICH 1\n' > build/test/inc977/a/string.h
printf '#define WHICH 2\n' > build/test/inc977/b/string.h
printf '#include <string.h>\n#ifdef WHICH\nint which = WHICH;\n#else\nint which = 0;\n#endif\n' > build/test/inc977/t.c
w_i=$(./bin/cp45 -Ibuild/test/inc977/a build/test/inc977/t.c 2>/dev/null | grep -o 'which = [0-9]')
w_env=$(CC45_INCLUDE=build/test/inc977/b ./bin/cp45 build/test/inc977/t.c 2>/dev/null | grep -o 'which = [0-9]')
w_both=$(CC45_INCLUDE=build/test/inc977/b ./bin/cp45 -Ibuild/test/inc977/a build/test/inc977/t.c 2>/dev/null | grep -o 'which = [0-9]')
w_none=$(./bin/cp45 build/test/inc977/t.c 2>/dev/null | grep -o 'which = [0-9]')
if [ "$w_i" = "which = 1" ] && [ "$w_env" = "which = 2" ] && [ "$w_both" = "which = 1" ] && [ "$w_none" = "which = 0" ]; then
    echo "SUCCESS: -I, then CC45_INCLUDE, then the library's headers"
else
    echo "FAIL: include search order (-I: '$w_i', CC45_INCLUDE: '$w_env', both: '$w_both', neither: '$w_none')"
    failed=$((failed + 1))
fi

echo "Testing that <mega65.h> and <hw_io.h> go together (#1161)..."
# the two define the same SD, floppy and Ethernet names, with the same values:
# both included, no error or redefinition warning; sd->command at $D680
printf '#include <mega65.h>\n#include <hw_io.h>\nint main(void) { sd->command = SD_CMD_READ; return SD_BUSY + FDC_CMD_WRITE + ETH_RST; }\n' > build/test/test_1161.c
out=$($CC -S build/test/test_1161.c -o build/test/test_1161.s45 2>&1)
if [ $? -eq 0 ] && [ -z "$out" ] && grep -qi 'sta \$D680' build/test/test_1161.s45 \
   && grep -qE 'lda #\$?(132|84)\b' build/test/test_1161.s45; then
    echo "SUCCESS: <mega65.h> and <hw_io.h> together"
else
    echo "FAIL: <mega65.h> with <hw_io.h>: $out"
    failed=$((failed + 1))
fi

echo "Testing stores through a constant address plus an offset (#1164)..."
# a register overlay's members and a constant pointer's element: absolute
# stores at -O2 and -Os, as the loads are (no store through a ZP pointer)
cat > build/test/test_1164.c <<'C1164'
struct r { unsigned char a; unsigned char b; unsigned char c[4]; unsigned int w; };
#define R ((volatile struct r *)0xD680)
void st_b(unsigned char v) { R->b = v; }
void st_c3(unsigned char v) { R->c[3] = v; }
void st_w(unsigned int v) { R->w = v; }
void st_nv(unsigned char v) { ((struct r *)0xD680)->b = v; }
void st_arr(void) { ((volatile unsigned char *)0xD680)[1] = 5; }
C1164
ok1164=1
for o in -O2 -Os; do
    if ! $CC $o -S build/test/test_1164.c -o build/test/test_1164.s45 2>/dev/null ||
       grep -qE 'st[axyz] \(\$[0-9a-fA-F]+\),y' build/test/test_1164.s45 ||
       [ "$(grep -ciE 'sta \$D681' build/test/test_1164.s45)" -ne 3 ] ||
       ! grep -qi 'sta \$D685' build/test/test_1164.s45 || ! grep -qi 'stx \$D686+1' build/test/test_1164.s45; then
        ok1164=0; echo "  ($o)"; grep -E '\),y|\$D68' build/test/test_1164.s45
    fi
done
if [ $ok1164 = 1 ]; then
    echo "SUCCESS: stores through a constant address plus an offset are absolute"
else
    echo "FAIL: a store through a constant address plus an offset is indirect"
    failed=$((failed + 1))
fi

echo "Testing an 8-bit x > / <= a constant as one branch (#1168)..."
# x > n as x >= n + 1 (cmp #n+1 / bcs), x <= n as x < n + 1 (cmp #n+1 /
# bcc) for n below 255, as for 16 bits; no beq beside them
cat > build/test/test_1168.c <<'C1168'
unsigned char a[256];
void g1(void) { for (unsigned char i = 120; i > 10; i--) a[i] = 1; }
void g2(void) { for (unsigned char i = 0; i <= 100; i++) a[i] = 2; }
C1168
ok1168=1
for o in -O2 -Os; do
    if ! $CC $o -S build/test/test_1168.c -o build/test/test_1168.s45 2>/dev/null ||
       ! grep -qx '    cmp #11' build/test/test_1168.s45 || ! grep -qx '    cmp #101' build/test/test_1168.s45 ||
       grep -q 'beq' build/test/test_1168.s45; then
        ok1168=0; echo "  ($o)"; grep -E 'cmp #|b(eq|cs|cc)' build/test/test_1168.s45
    fi
done
if [ $ok1168 = 1 ]; then
    echo "SUCCESS: an 8-bit x > / <= a constant is one branch"
else
    echo "FAIL: an 8-bit x > / <= a constant is not one branch"
    failed=$((failed + 1))
fi

echo "Testing __assume (#768)..."
# __assume(e): its facts used (a 16-bit index below 100: base,y; a shift and
# an add that fit a byte; a compare of a sum with its high byte 0: one cmp),
# not with -fno-assume-facts; -fassume-check: the test and a trap; the
# warnings for what is not used; __has_builtin(__builtin_assume)
cat > build/test/test_768.c <<'C768'
unsigned int big[1000];
unsigned int pick(unsigned int k) { __assume(k < 100); return big[k]; }
unsigned int scale(unsigned char i) { __builtin_assume(i < 40); return i * 4 + 3; }
unsigned char low(unsigned int a, unsigned int b) { __assume(a < 100 && b < 100); return a + b < 150; }
#if !__has_builtin(__builtin_assume)
#error no __builtin_assume
#endif
C768
ok768=1
fnbody() { awk -v f="proc $2," '$0 ~ f {p=1} p && /@entry/ {q=1} q && !/^ *\./ {print} q && /rts/ {exit}' "$1"; }
for o in -O2 -Os; do
    if ! $CC $o -fno-lto -S build/test/test_768.c -o build/test/test_768.s45 2>build/test/test_768.err; then
        ok768=0; echo "  ($o: compile failed)"; head -3 build/test/test_768.err; continue
    fi
    fnbody build/test/test_768.s45 _pick | grep -q 'lda _big,y' || { ok768=0; echo "  ($o: pick not _big,y)"; }
    fnbody build/test/test_768.s45 _scale | grep -qE 'rol|inc \$' && { ok768=0; echo "  ($o: scale not in one byte)"; }
    fnbody build/test/test_768.s45 _low | grep -q 'sbc' && { ok768=0; echo "  ($o: low's compare not one byte)"; }
    [ -s build/test/test_768.err ] && { ok768=0; echo "  ($o: warnings)"; head -3 build/test/test_768.err; }
done
$CC -O2 -fno-lto -fno-assume-facts -S build/test/test_768.c -o build/test/test_768n.s45 2>/dev/null
fnbody build/test/test_768n.s45 _pick | grep -q 'lda _big,y' && { ok768=0; echo "  (-fno-assume-facts: facts used)"; }
$CC -O2 -fno-lto -fassume-check -S build/test/test_768.c -o build/test/test_768c.s45 2>/dev/null
[ "$(grep -c 'jsr ___builtin_trap' build/test/test_768c.s45)" = 3 ] || { ok768=0; echo "  (-fassume-check: not 3 traps)"; }
cat > build/test/test_768w.c <<'C768W'
int g;
void f(unsigned char n, unsigned int k) {
    __assume(n++ < 3);
    __assume(g < 5);
    __assume(n > 9 && n < 3);
    __assume(k < 300 && (k & 1) == 0);
}
C768W
$CC -O2 -c build/test/test_768w.c -o build/test/test_768w.o45 2>build/test/test_768w.err
for w in "3:18: warning: __assume: the expression has side effects; not used (it is never evaluated)" \
         "4:16: warning: __assume: not used: the optimizer uses a local variable or parameter compared with a constant" \
         "5:20: warning: __assume: 'n' can have no value that makes it true" \
         "6:33: warning: __assume: not used: the optimizer uses a local variable"; do
    grep -qF "test_768w.c:$w" build/test/test_768w.err || { ok768=0; echo "  (no '$w')"; }
done
if [ $ok768 = 1 ]; then
    echo "SUCCESS: __assume's facts are used; -fno-assume-facts, -fassume-check and its warnings"
else
    echo "FAIL: __assume"
    failed=$((failed + 1))
fi

echo "Testing arithmetic on a struct with no operator..."
printf 'struct S { int a; };\nint f(struct S x, struct S y) { struct S z; z = x / y; return z.a; }\n' > build/test/test_struct_op.c
out=$($CC -c build/test/test_struct_op.c -o build/test/test_struct_op.o45 2>&1)
if [ $? -ne 0 ] && grep -q "invalid operands to binary / ('struct S' has no operator/)" <<< "$out"; then
    echo "SUCCESS: struct / struct without an operator is an error"
else
    echo "FAIL: struct / struct was accepted ($(head -1 <<< "$out"))"
    failed=$((failed + 1))
fi

# A __naked function that returns a value (its asm returns: no branch to an
# epilogue it does not have), and a static one with the specifiers in either
# order: module-private in both files, so the two link together
for f in naked_s1 naked_s2; do
    printf '__naked static unsigned char *here(void) {\n    __asm__("lda #<mark");\n    __asm__("ldx #>mark");\n    __asm__("rts");\n    __asm__("mark: .byte 1");\n}\nstatic __naked void nop(void) { __asm__("rts"); }\nunsigned char *%s(void) { nop(); return here(); }\n' $f > build/test/test_$f.c
done
printf 'unsigned char *naked_s1(void);\nunsigned char *naked_s2(void);\nint main(void) { return *naked_s1() + *naked_s2() == 2 ? 0 : 1; }\n' > build/test/test_naked_main.c
if $CC -c build/test/test_naked_s1.c -o build/test/test_naked_s1.o45 >/dev/null 2>&1 &&
   $CC -c build/test/test_naked_s2.c -o build/test/test_naked_s2.o45 >/dev/null 2>&1 &&
   $CC -c build/test/test_naked_main.c -o build/test/test_naked_main.o45 >/dev/null 2>&1 &&
   ./bin/ln45 -basic -o build/test/test_naked_static.prg build/test/test_naked_main.o45 build/test/test_naked_s1.o45 build/test/test_naked_s2.o45 lib/build/c45.lib >/dev/null 2>&1; then
    echo "SUCCESS: __naked static functions returning a value"
else
    echo "FAIL: __naked static functions returning a value"
    failed=$((failed + 1))
fi

# A function-like macro call whose arguments go on over the next lines (a
# cast's parentheses on the first one): expanded whole, line numbers kept
printf '#define ADD(a, b, c) ((a) + (b) + (c))\nint f(int x) {\n    return ADD(x,\n               2, 3);\n}\nint g(int x) { return ADD(x, (int)(unsigned)x,\n  4); }\nint h = __LINE__;\n' > build/test/test_mlmacro.c
if ./bin/cp45 build/test/test_mlmacro.c -o build/test/test_mlmacro.i >/dev/null 2>&1 &&
   grep -qF "return ((x) + (2) + (3));" build/test/test_mlmacro.i &&
   grep -qF "return ((x) + ((int)(unsigned)x) + (4));" build/test/test_mlmacro.i &&
   grep -qF "int h = 8;" build/test/test_mlmacro.i &&
   $CC -c build/test/test_mlmacro.c -o build/test/test_mlmacro.o45 >/dev/null 2>&1 &&
   ! ./bin/nm45 build/test/test_mlmacro.o45 | grep -q " U _ADD"; then
    echo "SUCCESS: macro calls over several lines"
else
    echo "FAIL: macro calls over several lines ($(grep -v '^ *$' build/test/test_mlmacro.i 2>/dev/null | tr '\n' ' '))"
    failed=$((failed + 1))
fi

# Macro expansion as C11 6.10.3 has it: XSTR(N) is "4", XCAT(v,N) v4, SELF
# SELF + 1 (once), placemarkers, # and ## on raw arguments (the lines gcc -E
# -P gives, in test_pp_expand.expected)
if ./bin/cp45 src/test-resources/test_pp_expand.c -o build/test/test_pp_expand.i >/dev/null 2>&1 &&
   grep '^a[0-9]' build/test/test_pp_expand.i | diff - src/test-resources/test_pp_expand.expected >/dev/null; then
    echo "SUCCESS: macro expansion (arguments expanded first, hide sets, #, ##)"
else
    echo "FAIL: macro expansion ($(grep '^a[0-9]' build/test/test_pp_expand.i 2>/dev/null | diff - src/test-resources/test_pp_expand.expected | head -4 | tr '\n' ' '))"
    failed=$((failed + 1))
fi

# _Pragma, also made by a macro (DO_PRAGMA(x) _Pragma(#x)): every #pragma
# (signed_default too), its output first on its own line (line numbers kept)
printf '#define DO_PRAGMA(x) _Pragma(#x)\nDO_PRAGMA(cc45 signed_default)\nchar c = -1;\n_Pragma("cc45 unsigned_default") char d = -1;\nint e = __LINE__;\n' > build/test/test_pragma_op.c
if ./bin/cp45 build/test/test_pragma_op.c -o build/test/test_pragma_op.i >/dev/null 2>&1 &&
   [ "$(sed -n 2p build/test/test_pragma_op.i)" = '__asm__(".signed_default");' ] &&
   [ "$(sed -n 4p build/test/test_pragma_op.i)" = '__asm__(".unsigned_default"); char d = -1;' ] &&
   grep -qx 'int e = 5;' build/test/test_pragma_op.i; then
    echo "SUCCESS: _Pragma, also from a macro"
else
    echo "FAIL: _Pragma ($(tr '\n' '|' < build/test/test_pragma_op.i 2>/dev/null))"
    failed=$((failed + 1))
fi

# #embed / #include binary (the runtime test is test_embed_xemu.c): the
# lines after one keep their numbers, an odd byte for words warns, and a
# missing file, an unknown parameter or parameters on #include binary are
# errors naming the line; in a false #if nothing is read
printf '\001\002\003' > build/test/test_embed3.bin
printf 'unsigned int w[] = {\n#include binary word "test_embed3.bin"\n};\n#if 0\n#embed "nowhere.bin"\n#endif\nint e = __LINE__;\n' > build/test/test_embed_ok.c
printf 'char a[] = {\n#embed "nowhere.bin"\n};\n' > build/test/test_embed_e1.c
printf 'char a[] = {\n\n#embed "test_embed3.bin" vendor::thing(1)\n};\n' > build/test/test_embed_e2.c
printf 'char a[] = {\n#include binary "test_embed3.bin" limit(1)\n};\n' > build/test/test_embed_e3.c
if ./bin/cp45 build/test/test_embed_ok.c -o build/test/test_embed_ok.i 2>build/test/test_embed_ok.err &&
   grep -qx '0x0201, 0x0003' build/test/test_embed_ok.i && grep -qx 'int e = 7;' build/test/test_embed_ok.i &&
   grep -q 'test_embed_ok.c:2: warning: .*3 bytes is not a whole number of words' build/test/test_embed_ok.err &&
   ./bin/cp45 build/test/test_embed_e1.c -o /dev/null 2>&1 | grep -q 'test_embed_e1.c:2: .*nowhere.bin' &&
   ./bin/cp45 build/test/test_embed_e2.c -o /dev/null 2>&1 | grep -q "test_embed_e2.c:3: error: #embed: unknown parameter 'vendor::thing'" &&
   ./bin/cp45 build/test/test_embed_e3.c -o /dev/null 2>&1 | grep -q 'test_embed_e3.c:2: error: #include binary takes no parameters'; then
    echo "SUCCESS: #embed / #include binary lines and errors"
else
    echo "FAIL: #embed / #include binary ($(cat build/test/test_embed_ok.err 2>/dev/null; ./bin/cp45 build/test/test_embed_e2.c -o /dev/null 2>&1 | head -2))"
    failed=$((failed + 1))
fi

# #if's operators (#375): ~ % << >> & ^ | ?: with C's precedence, and the
# same through ca45; a malformed expression, a zero divisor or an unknown
# operator is an error naming the line; a skipped group's #if is not read
printf '#if DRAW & 1\n  lda #1\n#endif\n#if (1 << 3) == 8\n  rts\n#endif\n' > build/test/test_pp_if_ops.s45
printf 'int a;\n#if 1 +\n#endif\n' > build/test/test_pp_if_e1.c
printf 'int a;\n#if 1\n#elif 2\n#endif\n#if 0\n#elif 4 / (2 - 2)\n#endif\n' > build/test/test_pp_if_e2.c
printf '#if 1 @ 2\n#endif\n' > build/test/test_pp_if_e3.c
printf '#if FOO(3)\n#endif\n' > build/test/test_pp_if_e4.c
if ./bin/cp45 src/test-resources/test_pp_if_ops.c -o build/test/test_pp_if_ops.i >/dev/null 2>&1 &&
   grep -qx 'int x = 1;' build/test/test_pp_if_ops.i &&
   ./bin/ca45 -c build/test/test_pp_if_ops.s45 -o build/test/test_pp_if_ops.o45 >/dev/null 2>&1 &&
   ./bin/cp45 build/test/test_pp_if_e1.c -o /dev/null 2>&1 | grep -q "test_pp_if_e1.c:2: error: #if: expression expected in '1 +'" &&
   ./bin/cp45 build/test/test_pp_if_e2.c -o /dev/null 2>&1 | grep -q "test_pp_if_e2.c:6: error: #elif: division by zero" &&
   ./bin/cp45 build/test/test_pp_if_e3.c -o /dev/null 2>&1 | grep -q "test_pp_if_e3.c:1: error: #if: unexpected '@'" &&
   ./bin/cp45 build/test/test_pp_if_e4.c -o /dev/null 2>&1 | grep -q "test_pp_if_e4.c:1: error: #if: unexpected '('"; then
    echo "SUCCESS: #if operators and errors (#375)"
else
    echo "FAIL: #if operators (#375): $(./bin/cp45 src/test-resources/test_pp_if_ops.c -o /dev/null 2>&1 | head -1)"
    failed=$((failed + 1))
fi

# __bit / __bits (#204; the runtime test is test_bits_xemu.c): a volatile
# register written with one load and one store (lda/and/ora/sta), a bit
# test without shifts (bbs7, or lda / bmi for bit 7: #820), and the errors: not an integer, a bit outside
# the operand, lo > hi, a position not constant, its address
printf '#define VIC (*(volatile unsigned char *)0xD011)\nunsigned char g, h;\nvoid w(void) { __bits(VIC, 4, 6) = 3; }\nvoid s(void) { __bit(g, 5) = 1; }\nvoid t(void) { if (__bit(g, 7)) h = 1; }\n' > build/test/test_bits_cg.c
bits_ok=1
if ./bin/cc45 -O2 -S build/test/test_bits_cg.c -o build/test/test_bits_cg.s45 >/dev/null 2>&1; then
    W=$(sed -n '/proc _w$/,/endproc/p' build/test/test_bits_cg.s45 | grep -E '^\s+(lda|and|ora|sta) ' | tr -s ' \n' ' ')
    S=$(sed -n '/proc _s$/,/endproc/p' build/test/test_bits_cg.s45 | grep -cE '^\s+(and|lsr|asl)')
    [ "$W" = " lda \$D011 and #143 ora #48 sta \$D011 " ] || bits_ok=0
    [ "$S" = 0 ] || bits_ok=0
    # (bit 7: lda / bmi, #820, or bbs7; no and / shifts)
    T=$(sed -n '/proc _t$/,/endproc/p' build/test/test_bits_cg.s45)
    grep -qE 'bbs7|bmi|bpl' <<< "$T" && ! grep -qE '^\s+(and|lsr|asl) ' <<< "$T" || bits_ok=0
else
    bits_ok=0
fi
for bad in 'float f; void t(void){ __bit(f, 1) = 1; }|not an integer' \
           'unsigned char c; void t(void){ __bits(c, 4, 8) = 1; }|bit 8 is outside the operand (8 bits' \
           'unsigned char c; void t(void){ __bits(c, 5, 2) = 1; }|low bit 5 is above the high bit 2' \
           'unsigned char c; int n; void t(void){ __bit(c, n) = 1; }|bit number of __bit is not a constant' \
           'unsigned char c; void t(void){ unsigned char *p = &__bit(c, 1); }|Cannot take address of __bit'; do
    printf '%s\n' "${bad%%|*}" > build/test/test_bits_bad.c
    ./bin/cc45 -O2 -c build/test/test_bits_bad.c -o build/test/test_bits_bad.o45 2>&1 | grep -qF "${bad##*|}" || bits_ok=0
done
if [ $bits_ok = 1 ]; then
    echo "SUCCESS: __bit / __bits code and errors"
else
    echo "FAIL: __bit / __bits ($W; and/shifts in s: $S)"
    failed=$((failed + 1))
fi

# __jsr: a constant value is an immediate load, a ROM address goes through
# __rom_calli with the address after it, a result is saved after the call;
# the errors: not a register, a register twice, __jmp with a result, a C
# function of the file, a target that is neither address nor function
printf 'unsigned char f(unsigned char v) { return __jsr(0xFFD2, .A = 65, .X = v).A; }\n' > build/test/test_jsr_cg.c
jsr_ok=1
if ./bin/cc45 -O2 -S build/test/test_jsr_cg.c -o build/test/test_jsr_cg.s45 >/dev/null 2>&1; then
    # (one 8-bit register from a value: loaded straight into it, #344)
    J=$(sed -n '/proc _f\b/,/endproc/p' build/test/test_jsr_cg.s45 | grep -E '^\s*(lda #\$41|ldx \$10|ldx ___jsr_x|jsr __rom_calli|\.word \$FFD2|sta ___jsr_a)' | tr -s ' \n' ' ')
    [ "$J" = " ldx \$10 lda #\$41 jsr __rom_calli .word \$FFD2 sta ___jsr_a " ] || jsr_ok=0
else
    jsr_ok=0
fi
for bad in 'void t(void){ __jsr(0xFFD2, .B = 1); }|is not a register' \
           'void t(void){ __jsr(0xFFD2, .A = 1, .AX = 2); }|register A is given twice' \
           'void t(void){ unsigned char c; __jmp(0x2000, .A -> c); }|__jmp does not return' \
           'void g(void){} void t(void){ __jsr(g); }|is a C function of this file' \
           'int v; void t(void){ __jsr(v); }|is neither'; do
    printf '%s\n' "${bad%%|*}" > build/test/test_jsr_bad.c
    ./bin/cc45 -O2 -c build/test/test_jsr_bad.c -o build/test/test_jsr_bad.o45 2>&1 | grep -qF "${bad##*|}" || jsr_ok=0
done
if [ $jsr_ok = 1 ]; then
    echo "SUCCESS: __jsr code and errors"
else
    echo "FAIL: __jsr ($J)"
    failed=$((failed + 1))
fi

# The __bit type (#73; the runtime test is test_bit_type_xemu.c): two flags
# share one byte; a flag set / cleared is tsb / trb (lda #1 first), a __zp
# one smb / rmb, a lone __zp flag tested bbs / bbr on the variable (bbr to
# the false block when the true one follows); the errors:
# extern __bit, its address, ++, an initial value that is not constant
printf '__bit ready, busy;\n__zp __bit zr;\nunsigned char h;\nvoid set(void) { ready = 1; busy = 0; zr = 1; }\nvoid clr(void) { zr = 0; }\nvoid t(void) { if (zr) h = 1; }\n' > build/test/test_bitty.c
bt_ok=1
# (in a directory of its own: other scripts may compile in build/test meanwhile)
SD=build/test/bitty.d
rm -rf $SD; mkdir -p $SD
if (cd $SD && ../../../bin/cc45 -O2 -c ../test_bitty.c -o ../test_bitty.o45 --save-temps >/dev/null 2>&1); then
    T=$(ls -t $SD/temp_*.s45 | grep -v '\.trial' | head -1)
    SET=$(sed -n '/proc _set/,/endproc/p' "$T" | grep -E '^\s+(lda|tsb|trb|smb|rmb|sta|ora|and)' | tr -s ' \n' ' ')
    case "$SET" in *"lda #1 tsb ___bitvars0 lda #2 trb ___bitvars0 smb0 \$"*) ;; *) bt_ok=0 ;; esac
    sed -n '/proc _clr/,/endproc/p' "$T" | grep -q 'rmb0 \$' || bt_ok=0
    sed -n '/proc _t$/,/endproc/p' "$T" | grep -qE 'bb[sr]0 \$[0-9A-F]+, ' || bt_ok=0
    ./bin/nm45 build/test/test_bitty.o45 | grep -qE ' _ready$| _busy$' && bt_ok=0
    rm -f "$T"
else
    bt_ok=0
fi
for bad in 'extern __bit f; int main(void){ return f; }|a __bit variable belongs to its file' \
           '__bit f; int main(void){ __bit *p = &f; return p != 0; }|has no address' \
           '__bit f; int main(void){ f++; return 0; }|++/-- of a __bit variable' \
           'int v; __bit f = v; int main(void){ return f; }|is not a constant'; do
    printf '%s\n' "${bad%%|*}" > build/test/test_bitty_bad.c
    ./bin/cc45 -O2 -c build/test/test_bitty_bad.c -o build/test/test_bitty_bad.o45 2>&1 | grep -qF "${bad##*|}" || bt_ok=0
done
if [ $bt_ok = 1 ]; then
    echo "SUCCESS: __bit type packing, tsb/trb/smb/rmb/bbs and errors"
else
    echo "FAIL: __bit type ($SET)"
    failed=$((failed + 1))
fi

# String functions on literals (#78; the runtime test is test_strlit_xemu.c):
# strlen("hello") is lda #5 (no call), strcmp(s, "") == 0 a byte compare
# (no call), "GO" too at -O3 (a call at -O2), strcmp(s, "GO") < 0 the library; -fno-builtin keeps every call;
# a file that defines its own strlen keeps it (not folded to the length)
printf '#include <string.h>\nunsigned f1(void) { return strlen("hello"); }\nint f2(const char *s) { return strcmp(s, "") == 0; }\nint f3(const char *s) { return strcmp(s, "GO") < 0; }\nint f4(const char *s) { return strcmp(s, "GO") == 0; }\n' > build/test/test_strlit_cg.c
printf 'unsigned strlen(const char *s) { return 7; }\nunsigned g(void) { return strlen("hi"); }\n' > build/test/test_strlit_own.c
sl_ok=1
proc_of() { sed -n "/proc _$1\\b/,/endproc/p" "$2"; }
if ./bin/cc45 -O2 -S build/test/test_strlit_cg.c -o build/test/test_strlit_cg.s45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -fno-builtin -S build/test/test_strlit_cg.c -o build/test/test_strlit_nb.s45 >/dev/null 2>&1 &&
   ./bin/cc45 -O3 -S build/test/test_strlit_cg.c -o build/test/test_strlit_o3.s45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -S build/test/test_strlit_own.c -o build/test/test_strlit_own.s45 >/dev/null 2>&1; then
    proc_of f1 build/test/test_strlit_cg.s45 | grep -qE '(jsr|jmp) _strlen' && sl_ok=0
    proc_of f1 build/test/test_strlit_cg.s45 | grep -q 'lda #5' || sl_ok=0
    proc_of f2 build/test/test_strlit_cg.s45 | grep -qE '(jsr|jmp) _strcmp' && sl_ok=0
    proc_of f3 build/test/test_strlit_cg.s45 | grep -q 'jsr _strcmp' || sl_ok=0
    proc_of f4 build/test/test_strlit_cg.s45 | grep -q 'jsr _strcmp' || sl_ok=0    # (3 bytes: the call at -O2)
    proc_of f4 build/test/test_strlit_o3.s45 | grep -qE '(jsr|jmp) _strcmp' && sl_ok=0    # (inline at -O3)
    proc_of f1 build/test/test_strlit_nb.s45 | grep -q 'jsr _strlen' || sl_ok=0
    proc_of f2 build/test/test_strlit_nb.s45 | grep -q 'jsr _strcmp' || sl_ok=0
    proc_of g build/test/test_strlit_own.s45 | grep -q 'lda #2' && sl_ok=0   # (its own strlen, 7: not folded to 2)
else
    sl_ok=0
fi
if [ $sl_ok = 1 ]; then
    echo "SUCCESS: string functions on literals folded / inline (-fno-builtin, own strlen)"
else
    echo "FAIL: string functions on literals"
    failed=$((failed + 1))
fi

# stridx (#79): literal candidates are a table for __stridx_table (no
# variadic call), a literal subject the index, -fno-builtin the library
printf '#include <string.h>\nint c(const char *s) { return stridx(s, "load", "save", "quit", NULL); }\nint k(void) { return stridx("save", "load", "save"); }\n' > build/test/test_stridx_cg.c
sx_ok=1
if ./bin/cc45 -O2 -S build/test/test_stridx_cg.c -o build/test/test_stridx_cg.s45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -fno-builtin -S build/test/test_stridx_cg.c -o build/test/test_stridx_nb.s45 >/dev/null 2>&1; then
    sed -n '/proc _c\b/,/endproc/p' build/test/test_stridx_cg.s45 | grep -q 'jsr ___stridx_table' || sx_ok=0
    sed -n '/proc _c\b/,/endproc/p' build/test/test_stridx_cg.s45 | grep -qE '(jsr|jmp) _stridx\b' && sx_ok=0
    sed -n '/proc _k\b/,/endproc/p' build/test/test_stridx_cg.s45 | grep -q 'lda #2' || sx_ok=0
    sed -n '/proc _c\b/,/endproc/p' build/test/test_stridx_nb.s45 | grep -q 'jsr _stridx\b' || sx_ok=0
else
    sx_ok=0
fi
if [ $sx_ok = 1 ]; then
    echo "SUCCESS: stridx table / folded / -fno-builtin"
else
    echo "FAIL: stridx code"
    failed=$((failed + 1))
fi

# Sections (#70; the runtime test is test_section_xemu.c): two files'
# parts of one section, one with the address; --section overrides it; the
# initial values kept by --gc-inputs and copied by __zp_init's DMA job;
# errors: two addresses, none, the program's memory, an undeclared section;
# cc45 -Wl,... to ln45
printf '#pragma section("BUF", 0x0C00)\n__section("BUF") char a1[3] = {1, 2, 3};\n__section("BUF") char a2[2];\nextern char b1[];\nint main(void) { return a1[2] + b1[1] + a2[0]; }\n' > build/test/test_sect_a.c
printf '#pragma section("BUF")\n__section("BUF") char b1[4] = {9, 8, 7, 6};\n' > build/test/test_sect_b.c
printf '#pragma section("BUF", 0x0D00)\n__section("BUF") char c1;\n' > build/test/test_sect_c.c
printf '#pragma section("HIGH", 0x2100)\n__section("HIGH") char h[4];\nint main(void) { h[0] = 1; return 0; }\n' > build/test/test_sect_d.c
printf '__section("NONE") char n;\n' > build/test/test_sect_e.c
sc_ok=1
LIBC=lib/build/c45.lib
if ./bin/cc45 -O2 -ffunction-sections -c build/test/test_sect_a.c -o build/test/test_sect_a.o45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -ffunction-sections -c build/test/test_sect_b.c -o build/test/test_sect_b.o45 >/dev/null 2>&1 &&
   ./bin/cc45 -O2 -c build/test/test_sect_c.c -o build/test/test_sect_c.o45 >/dev/null 2>&1; then
    SM=$(./bin/ln45 -basic --gc-inputs -m -o build/test/test_sect.prg build/test/test_sect_a.o45 build/test/test_sect_b.o45 $LIBC 2>&1)
    for want in '00000c00 _a1' '00000c03 _a2' '00000c05 _b1' 'cc45.sectinit._b1'; do
        grep -q "$want" <<< "$SM" || sc_ok=0
    done
    SM=$(./bin/ln45 -basic --section BUF=0x0E00 -m -o build/test/test_sect.prg build/test/test_sect_a.o45 build/test/test_sect_b.o45 build/test/test_sect_c.o45 $LIBC 2>&1)
    grep -q '00000e09 _c1' <<< "$SM" || sc_ok=0
    ./bin/ln45 -basic -o build/test/test_sect.prg build/test/test_sect_a.o45 build/test/test_sect_c.o45 $LIBC 2>&1 |
        grep -q 'section BUF is at \$0C00 in .* and at \$0D00' || sc_ok=0
    ./bin/ln45 -basic -o build/test/test_sect.prg build/test/test_sect_b.o45 $LIBC 2>&1 | grep -q 'section BUF has no address' || sc_ok=0
    ./bin/cc45 -O2 build/test/test_sect_d.c -o build/test/test_sect_d.prg 2>&1 | grep -q 'section HIGH (\$2100-\$2103) overlaps the program' || sc_ok=0
    ./bin/cc45 -O2 -c build/test/test_sect_e.c -o build/test/test_sect_e.o45 2>&1 | grep -q "section 'NONE' is not declared" || sc_ok=0
    # a one-step build passes -Wl options to ln45 (here its map)
    ./bin/cc45 -O2 build/test/test_sect_d.c -o build/test/test_sect_d.prg -Wl,--section,HIGH=0x0E00,-m 2>&1 |
        grep -q '00000e00 _h' || sc_ok=0
else
    sc_ok=0
fi
if [ $sc_ok = 1 ]; then
    echo "SUCCESS: sections placed by ln45 (two files, --section, --gc-inputs, errors, -Wl)"
else
    echo "FAIL: sections"
    failed=$((failed + 1))
fi

# CSE across stores through pointers and calls: k * m (variables whose
# address is never taken) is reused; with &k taken it is computed again
printf 'signed int *gp;\nvoid nothing(void);\nsigned int f(signed int k, signed int m) {\n    signed int a, b;\n    a = k * m;\n    *gp = 3;\n    nothing();\n    b = k * m;\n    return a + b;\n}\nsigned int g(signed int k, signed int m) {\n    signed int a, b;\n    gp = &k;\n    a = k * m;\n    *gp = 3;\n    b = k * m;\n    return a + b;\n}\n' > build/test/test_cse_slots_cg.c
CS=$(./bin/cc45 -O2 -Roptir -c build/test/test_cse_slots_cg.c -o build/test/test_cse_slots_cg.o45 2>&1)
if grep -q '\[cse\] _f .*reuses' <<< "$CS" && ! grep -q '\[cse\] _g .*reuses' <<< "$CS"; then
    echo "SUCCESS: CSE keeps variables whose address is not taken across stores and calls"
else
    echo "FAIL: CSE across stores and calls ($(grep -c cse <<< "$CS") reuses)"
    failed=$((failed + 1))
fi

# restrict (#77; the runtime test is test_restrict_xemu.c): loads through
# restrict parameters reused across stores into a global and through the
# other one (CSE), and hoisted out of a loop (LICM); without restrict none
printf 'unsigned char g;\nvoid f(unsigned char *restrict d, const unsigned char *restrict s) {\n    d[0] = s[0] + s[1];\n    g = 1;\n    d[1] = s[0] - s[1];\n}\nvoid sc(signed int *restrict o, const signed int *restrict in, const signed int *restrict k, unsigned char n) {\n    unsigned char i;\n    for (i = 0; i < n; i++) o[i] = in[i] * *k + k[1];\n}\n' > build/test/test_restrict_cg.c
sed 's/restrict//g' build/test/test_restrict_cg.c > build/test/test_restrict_none.c
RS=$(./bin/cc45 -O2 -Roptir -c build/test/test_restrict_cg.c -o build/test/test_restrict_cg.o45 2>&1)
RN=$(./bin/cc45 -O2 -Roptir -c build/test/test_restrict_none.c -o build/test/test_restrict_none.o45 2>&1)
# (without restrict, s + 1 is still reused -- s itself does not change --
# but not the loads through it: at least two reuses more with it)
if [ "$(grep -c '\[cse\] _f .*reuses' <<< "$RS")" -ge $(( $(grep -c '\[cse\] _f .*reuses' <<< "$RN") + 2 )) ] &&
   [ "$(grep -c '\[licm\] _sc' <<< "$RS")" -ge 3 ] && [ "$(grep -c '\[licm\] _sc' <<< "$RN")" -lt 3 ]; then
    echo "SUCCESS: restrict: loads reused and hoisted only with restrict"
else
    echo "FAIL: restrict (with: $(grep -cE 'cse|licm' <<< "$RS") changes, without: $(grep -cE 'cse|licm' <<< "$RN"))"
    failed=$((failed + 1))
fi

# __zp __bit flags tested several times in a function that leaves them
# alone: bbs / bbr on the byte itself, no load of it (a copy)
printf '__zp __bit zr, zb;\nunsigned char h;\nvoid t(void) { if (zr) h = 1; if (zr) h = 2; if (!zb) h = 3; }\n' > build/test/test_zpalias.c
# (in a directory of its own: other scripts may compile in build/test meanwhile)
SD=build/test/zpalias.d
rm -rf $SD; mkdir -p $SD
if (cd $SD && ../../../bin/cc45 -O2 -c ../test_zpalias.c -o ../test_zpalias.o45 --save-temps >/dev/null 2>&1); then
    T=$(ls -t $SD/temp_*.s45 | grep -v '\.trial' | head -1)
    ZA=$(sed -n '/proc _t$/,/endproc/p' "$T")
    rm -f "$T"
    if [ "$(grep -cE '^\s+bb[sr][01] \$' <<< "$ZA")" = 3 ] && ! grep -qE '^\s+lda \$[0-9A-F]{2}$' <<< "$ZA"; then
        echo "SUCCESS: __zp __bit tests bbs on the byte (no copy)"
    else
        echo "FAIL: __zp __bit tests ($(tr '\n' ' ' <<< "$ZA"))"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: __zp __bit tests (compilation)"
    failed=$((failed + 1))
fi

# Fixed point (#72; the runtime test is test_fixed_xemu.c): a constant is
# its scaled integer ($0180), 8.8 * inline (no call), 16.16 * __fx32_mul;
# % and &, two 32-bit types mixed, a bad __fixed(I, F) are errors, a
# constant out of range a warning
printf '__fixed8_8 g = 1.5;\n__fixed8_8 m(__fixed8_8 a, __fixed8_8 b) { return a * b; }\n__fixed16_16 n(__fixed16_16 a, __fixed16_16 b) { return a * b; }\n' > build/test/test_fixed_cg.c
fx_ok=1
if ./bin/cc45 -O2 -S build/test/test_fixed_cg.c -o build/test/test_fixed_cg.s45 >/dev/null 2>&1; then
    grep -A1 '^_g:' build/test/test_fixed_cg.s45 | grep -qE '\.word (384|\$0180)' || fx_ok=0
    sed -n '/proc _m\b/,/endproc/p' build/test/test_fixed_cg.s45 | grep -q 'jsr' && fx_ok=0
    sed -n '/proc _n\b/,/endproc/p' build/test/test_fixed_cg.s45 | grep -q 'jsr ___fx32_mul' || fx_ok=0
else
    fx_ok=0
fi
for bad in '__fixed8_8 a; int f(void){ return a % 2; }|'"'"'%'"'"' is not defined on fixed-point values' \
           '__fixed8_8 a; int f(void){ return a & 1; }|'"'"'&'"'"' is not defined on fixed-point values' \
           '__fixed(4,28) a; __fixed(16,16) b; int f(void){ return a + b > 0; }|__fixed(4, 28) and __fixed(16, 16) in one operation: cast one' \
           '__fixed(3, 3) a;|I + F 16 or 32' \
           '__fixed(1,15) a = 1.0;|does not fit __fixed(1, 15)'; do
    printf '%s\n' "${bad%%|*}" > build/test/test_fixed_bad.c
    ./bin/cc45 -O2 -c build/test/test_fixed_bad.c -o build/test/test_fixed_bad.o45 2>&1 | grep -qF "${bad##*|}" || fx_ok=0
done
if [ $fx_ok = 1 ]; then
    echo "SUCCESS: fixed point: constants scaled, 8.8 * inline, 16.16 * the library, errors"
else
    echo "FAIL: fixed point code"
    failed=$((failed + 1))
fi

# Far pointers (#68; the runtime tests are test_far_ptr_xemu.c and
# test_near_ptr_xemu.c): *p reads with [bp],z, an address initializer fills
# the high word with 0, a __far function is unchanged; near pointers read
# base-page indexed, initialized with an address's low byte, converted with
# B; any type through one (#988: structs copied in and out, a DMA job above
# 8 bytes; floats; bit-fields); a bit-field's address is an error
printf 'char buf[2];\nchar __far *g = buf;\nchar __far *p;\nchar f(void){ return *p; }\n__zp char z[2];\nchar __near *n = &z[1];\nchar h(void){ return *n; }\nchar *k(void){ return (char *)n; }\n' > build/test/test_far_cg.c
fp_ok=1
if ./bin/cc45 -O2 -S build/test/test_far_cg.c -o build/test/test_far_cg.s45 >/dev/null 2>&1; then
    grep -A2 '^_g:' build/test/test_far_cg.s45 | tr '\n' ' ' | grep -qE '\.word _buf +\.word 0' || fp_ok=0
    grep -q 'lda \[\$[0-9A-F]*\],z' build/test/test_far_cg.s45 || fp_ok=0
    grep -A1 '^_n:' build/test/test_far_cg.s45 | grep -qF '.byte <(_z+1)' || fp_ok=0
    grep -q 'lda \$00,x' build/test/test_far_cg.s45 || fp_ok=0
    grep -q 'tba' build/test/test_far_cg.s45 || fp_ok=0
else
    fp_ok=0
fi
for bad in 'struct B { int a : 3; }; struct B __far *p; int *f(void){ return (int *)&p->a; }|the address of a bit-field cannot be taken'; do
    printf '%s\n' "${bad%%|*}" > build/test/test_far_bad.c
    ./bin/cc45 -O2 -c build/test/test_far_bad.c -o build/test/test_far_bad.o45 2>&1 | grep -qF "${bad##*|}" || fp_ok=0
done
if [ $fp_ok = 1 ]; then
    echo "SUCCESS: far and near pointers: [bp],z / \$00,x access, address initializers, errors"
else
    echo "FAIL: far pointer code"
    failed=$((failed + 1))
fi

# pack45 (#345): round trips (with the in-place check pack45 makes itself)
# of random, zero, text, code and literal-heavy inputs, unpacked again with -x
pk_ok=1
head -c 3000 /dev/urandom > build/test/pack_rand.bin
head -c 9000 /dev/zero > build/test/pack_zero.bin
head -c 40000 doc/bin/cc45.md > build/test/pack_text.bin
head -c 30000 bin/ca45 > build/test/pack_code.bin
# (random bytes on which --best's old parse, a literal block's 64-byte limit
# counted once a run, came out a byte longer than the greedy one)
cp src/test-resources/pack45/best_literals.bin build/test/pack_lits.bin
for f in rand zero text code lits; do
    ./bin/pack45 -d 0x40000 build/test/pack_$f.bin build/test/pack_$f.pak >/dev/null 2>&1 &&
    ./bin/pack45 -x build/test/pack_$f.pak build/test/pack_$f.out >/dev/null 2>&1 &&
    cmp -s build/test/pack_$f.bin build/test/pack_$f.out || pk_ok=0
    # --best: the same round trip, and never longer than the greedy stream
    ./bin/pack45 --best -d 0x40000 build/test/pack_$f.bin build/test/pack_$f.pkb >/dev/null 2>&1 &&
    ./bin/pack45 -x build/test/pack_$f.pkb build/test/pack_$f.out >/dev/null 2>&1 &&
    cmp -s build/test/pack_$f.bin build/test/pack_$f.out || pk_ok=0
    [ $(stat -c %s build/test/pack_$f.pkb) -le $(stat -c %s build/test/pack_$f.pak) ] || pk_ok=0
done
# (text packs to under 60%)
[ $(stat -c %s build/test/pack_text.pak) -lt 24000 ] || pk_ok=0
# --suggest-rate: a 300 Hz tone needs only the lowest rate, noise its own
# (or the --max-rate cap); a file that is no WAV is an error
pr=src/test-resources/pack45
./bin/pack45 --suggest-rate $pr/tone.wav 2>&1 | grep -q ": 4000 Hz keeps it" || pk_ok=0
./bin/pack45 --suggest-rate $pr/noise.wav 2>&1 | grep -q ": 11025 Hz keeps it" || pk_ok=0
./bin/pack45 --suggest-rate --max-rate 8000 $pr/noise.wav 2>&1 | grep -q ": 8000 Hz keeps it" || pk_ok=0
./bin/pack45 --suggest-rate Makefile >/dev/null 2>&1 && pk_ok=0
# AU (mu-law) and MP3 read; --sound to samples at a rate (2000 at 8000 Hz
# for a quarter of a second), and packed with -d (round trip)
./bin/pack45 --suggest-rate $pr/tone.au 2>&1 | grep -q ": 4000 Hz keeps it" || pk_ok=0
./bin/pack45 --suggest-rate $pr/tone.mp3 2>&1 | grep -q ": 4000 Hz keeps it" || pk_ok=0
./bin/pack45 --sound --rate 8000 $pr/tone.au build/test/pack_au.raw >/dev/null 2>&1 &&
    [ $(stat -c %s build/test/pack_au.raw) = 2000 ] || pk_ok=0
./bin/pack45 --sound -d 0x40000 $pr/tone.mp3 build/test/pack_mp3.pak >/dev/null 2>&1 &&
    ./bin/pack45 --sound $pr/tone.mp3 build/test/pack_mp3.raw >/dev/null 2>&1 &&
    ./bin/pack45 -x build/test/pack_mp3.pak build/test/pack_mp3.out >/dev/null 2>&1 &&
    cmp -s build/test/pack_mp3.raw build/test/pack_mp3.out || pk_ok=0
if [ $pk_ok = 1 ]; then
    echo "SUCCESS: pack45 round trips"
else
    echo "FAIL: pack45 round trips"
    failed=$((failed + 1))
fi

# #346: the overlay loader (__ovl_init, before main) reaching an overlay's
# function is a link error (here a program's own __unpack in an overlay,
# packed overlays); a program's own definition of a library function taking
# a library object's call warns, unless -Wno-override
ou=build/test/ovl_reach
mkdir -p $ou
printf 'int main(void) { return 0; }\n' > $ou/main.c
printf '#pragma cc45 overlay(one)\nunsigned long __unpack(unsigned long s) { return s; }\n' > $ou/ovl.c
printf '#include <stdio.h>\nint putchar(int c) { return c; }\nint main(void) { printf("%%d", 1); return 0; }\n' > $ou/pc.c
OU_ERR=$(./bin/cc45 -O2 -c $ou/main.c -o $ou/main.o45 2>&1 && ./bin/cc45 -O2 -c $ou/ovl.c -o $ou/ovl.o45 2>&1 &&
         ./bin/ln45 -basic --pack-overlays -o $ou/p.prg $ou/main.o45 $ou/ovl.o45 lib/build/c45.lib 2>&1)
OU_W1=$(./bin/cc45 -O2 $ou/pc.c -o $ou/pc.prg 2>&1)
OU_W2=$(./bin/cc45 -O2 -Wl,-Wno-override $ou/pc.c -o $ou/pc.prg 2>&1)
if grep -q "'___unpack' (code overlay one) is reachable from the overlay loader (__ovl_init -> __ovl_files -> __ovl_unpacker -> __ovl_unpack -> ___unpack)" <<< "$OU_ERR" &&
   grep -q "warning: '_putchar' of .* overrides the library's (.*asm_putchar.o45)), which .*vprintf.o45) uses" <<< "$OU_W1" &&
   ! grep -q "overrides the library's" <<< "$OU_W2"; then
    echo "SUCCESS: the overlay loader reaches no overlay; a program's library function overriding warns"
else
    echo "FAIL: overlay loader reach / override warning (#346): $OU_ERR | $OU_W1 | $OU_W2"
    failed=$((failed + 1))
fi

# #349: a __bank(n) variable is no function: an extern one (its address
# through an import) was a target of every call through a pointer, so an
# overlay passing __noescape data to a function reaching hand-written asm
# warned "can call into code overlay bank5"; the map gives its bank and
# offset (was the code region's arithmetic: "bank 9 $511F")
bk=build/test/bank_cg
mkdir -p $bk
printf '__bank(5) const char names[] = "alpha";\n' > $bk/a.c
printf 'extern __bank(5) const char names[];\nvoid asmhelp(void);\nchar first(void) { return names[0]; }\nvoid show(const char *s) { if (s[0]) asmhelp(); }\nint main(void) { return first() == 0x61 ? 0 : 1; }\n' > $bk/b.c
printf '#pragma cc45 overlay(one)\nvoid show(const char *s);\n__noescape static const char msg[] = "hi";\nvoid in_ovl(void) { show(msg); }\n' > $bk/o.c
printf '    .global _asmhelp\nproc _asmhelp\n    rts\nendproc\n' > $bk/h.s45
BK_OUT=$(./bin/cc45 -O2 -c $bk/a.c -o $bk/a.o45 2>&1 && ./bin/cc45 -O2 -c $bk/b.c -o $bk/b.o45 2>&1 &&
         ./bin/cc45 -O2 -c $bk/o.c -o $bk/o.o45 2>&1 && ./bin/ca45 -c $bk/h.s45 -o $bk/h.o45 2>&1 &&
         ./bin/ln45 -basic -M $bk/m.map -o $bk/p.prg $bk/b.o45 $bk/a.o45 $bk/o.o45 $bk/h.o45 lib/build/c45.lib 2>&1)
if [ -f $bk/p.prg ] && ! grep -q "__noescape" <<< "$BK_OUT" && grep -q '_names .*bank 5 \$0010' $bk/m.map; then
    echo "SUCCESS: __bank variables take no part in the call graph; the map gives their bank"
else
    echo "FAIL: __bank variables in the call graph / map (#349): $BK_OUT $(grep _names $bk/m.map 2>/dev/null)"
    failed=$((failed + 1))
fi

# #348: far accesses at constant offsets (Z from the offset, p + $100
# shared), a base with a zero low word added without carries, the far
# pointer in the base page: a game's map accessors stay small (were 89 and
# 278 bytes; 70 and 170 with #348, 55 and 124 with #350)
fo=build/test/far_off
mkdir -p $fo
cat > $fo/r.c << 'EOF2'
#define MAP_LIN 0x8300000UL
#define VM ((unsigned char __far *)MAP_LIN)
unsigned char vm_kind(unsigned char x, unsigned char y) {
    return (unsigned char)(VM[(unsigned int)y << 9 | (unsigned int)x << 2] - 0x10) >> 2;
}
void vm_set(unsigned char x, unsigned char y, unsigned char kind) {
    unsigned int __far *p = (unsigned int __far *)(VM + ((unsigned int)y << 9 | (unsigned int)x << 2));
    unsigned int c = 0x1010 + (unsigned int)kind * 4;
    p[0] = c;
    p[1] = c + 1;
    p[128] = c + 2;
    p[129] = c + 3;
}
EOF2
if ./bin/cc45 -O2 -c $fo/r.c -o $fo/r.o45 >/dev/null 2>&1; then
    FO_SET=$((16#$(./bin/nm45 $fo/r.o45 | awk '$3 == "_vm_set" {print $1}')))
    FO_END=$((16#$(./bin/objdump45 -h $fo/r.o45 | awk '$2 == "TEXT" {print $3}')))
else
    FO_SET=999; FO_END=0
fi
if [ $FO_SET -le 56 ] && [ $((FO_END - FO_SET)) -le 126 ]; then
    echo "SUCCESS: far accesses at constant offsets ($FO_SET and $((FO_END - FO_SET)) bytes)"
else
    echo "FAIL: far access code size (#348, #350): vm_kind $FO_SET bytes (<= 56), vm_set $((FO_END - FO_SET)) (<= 126)"
    failed=$((failed + 1))
fi

# #542-#545: a 16-bit value from two bytes without dead loads / stores or
# no-op sequences (was 23 bytes), = 0 / <> 0 without cmp #0 (35), an array +
# a 16-bit offset with the base added as immediates (62), p[-k] through one
# p - 256 (40)
cw=build/test/codegen_waste
mkdir -p $cw
printf 'extern unsigned char tbl[8];\nunsigned int f(const unsigned char *p, unsigned char i) { return ((unsigned int)p[4] << 8) | tbl[i]; }\n' > $cw/a.c
printf 'extern unsigned char n;\nenum { K_COLONIST, K_SOLDIER };\nvoid f(unsigned char fight, const unsigned char *p) { if (fight != 0) n = 1; if (p[1] == K_COLONIST) n = 2; if (fight) n = 3; }\n' > $cw/b.c
printf 'extern unsigned char map[64 * 40];\nunsigned char at(unsigned char x, unsigned char y) { const unsigned char *p = map + (((unsigned int)y << 6) | x); return p[1] + p[64]; }\n' > $cw/c.c
printf 'unsigned char before(const unsigned char *p) { return p[-1] + p[-64]; }\n' > $cw/d.c
cw_sizes=""
cw_ok=1
for t in a:11 b:31 c:43 d:23; do
    f=${t%%:*}; max=${t##*:}
    if ./bin/cc45 -O2 -c $cw/$f.c -o $cw/$f.o45 >/dev/null 2>&1; then
        sz=$((16#$(./bin/objdump45 -h $cw/$f.o45 | awk '$2 == "TEXT" {print $3}')))
    else
        sz=999
    fi
    cw_sizes="$cw_sizes $f=$sz"
    [ $sz -le $max ] || cw_ok=0
done
if [ $cw_ok = 1 ]; then
    echo "SUCCESS: no dead loads, cmp #0, second temp pair or per-access p[-k] add (#542-#545:$cw_sizes)"
else
    echo "FAIL: #542-#545 code sizes:$cw_sizes (at most a=11 b=31 c=43 d=23)"
    failed=$((failed + 1))
fi

# #547, #549, #550, #551: an expression used through a few low bits in 8 bits
# (was 79 bytes), an element of a small array by a byte index in a loop not
# hoisted into a pointer (144), (unsigned long)x << k built in the result's
# bytes (110), a sum repeated across && computed once (62)
co=build/test/opt_547
mkdir -p $co
printf 'unsigned char wave(unsigned int tick, unsigned char x, unsigned char y) {\n    return (unsigned char)(((tick + (x >> 2) * 13 + (y >> 1) * 7) >> 3) & 1);\n}\n' > $co/a.c
printf 'extern signed int cloud_x[3];\nextern void put(unsigned char x, unsigned char c);\nvoid clouds(void) {\n    unsigned char i, t;\n    for (i = 0; i < 3; ++i)\n        for (t = 0; t < 3; ++t)\n            if (cloud_x[i] + t >= 0 && cloud_x[i] + t < 80)\n                put((unsigned char)(cloud_x[i] + t), t);\n}\n' > $co/b.c
printf 'extern void dma_copy_far(unsigned long dst, unsigned long src, unsigned int n);\nvoid bake(unsigned char slot, unsigned int ch) {\n    dma_copy_far(0x5E000UL + (unsigned long)slot * 64, (unsigned long)ch * 64, 64);\n}\n' > $co/c.c
printf 'extern signed int px;\nextern unsigned char hits;\nvoid on_screen(unsigned char t) {\n    if (px + t >= 0 && px + t < 80) ++hits;\n}\n' > $co/d.c
co_sizes=""
co_ok=1
for t in a:44 b:91 c:84 d:46; do
    f=${t%%:*}; max=${t##*:}
    if ./bin/cc45 -O2 -c $co/$f.c -o $co/$f.o45 >/dev/null 2>&1; then
        sz=$((16#$(./bin/objdump45 -h $co/$f.o45 | awk '$2 == "TEXT" {print $3}')))
    else
        sz=999
    fi
    co_sizes="$co_sizes $f=$sz"
    [ $sz -le $max ] || co_ok=0
done
if [ $co_ok = 1 ]; then
    echo "SUCCESS: low-byte narrowing, abs,y in loops, widened shifts, CSE across && (#547-#551:$co_sizes)"
else
    echo "FAIL: #547/#549/#550/#551 code sizes:$co_sizes (at most a=44 b=91 c=84 d=46)"
    failed=$((failed + 1))
fi

# #548: a loop over an array of structs keeps a pointer stepped by sizeof (was
# 81 bytes: a multiply per pass); #552: four functions indexing
# buf[y * 80 + x] share one __rowcol_80 (was 206 bytes). (-fno-inline-vars:
# count_at's compares of x and y in immediates, 8 bytes on entry for 4 cycles a
# pass, #776, are not what this measures)
cl=build/test/opt_548
mkdir -p $cl
printf 'typedef struct { unsigned char where, kind, owner, prof, x, y, equip, tools, flags, ref, job, jt, jg, moves, task, work, cg[4], ca[4]; } unit_t;\nextern unit_t units[64];\nunsigned char count_at(unsigned char x, unsigned char y) {\n    unsigned char u, n = 0;\n    for (u = 0; u < 64; ++u)\n        if (units[u].where == 1 && units[u].x == x && units[u].y == y) ++n;\n    return n;\n}\n' > $cl/a.c
printf '#define COLS 80\nextern unsigned char scr[COLS * 25], clr[COLS * 25];\nvoid put(unsigned char x, unsigned char y, unsigned char ch, unsigned char c) { scr[(unsigned int)y * COLS + x] = ch; clr[(unsigned int)y * COLS + x] = c; }\nvoid paint(unsigned char x, unsigned char y, unsigned char c) { clr[(unsigned int)y * COLS + x] = c; }\nunsigned char peek(unsigned char x, unsigned char y) { return scr[(unsigned int)y * COLS + x]; }\nvoid invert(unsigned char x, unsigned char y) { clr[(unsigned int)y * COLS + x] |= 0x20; }\n' > $cl/b.c
cl_sizes=""
cl_ok=1
for t in a:64 b:179; do
    f=${t%%:*}; max=${t##*:}
    if ./bin/cc45 -O2 -fno-inline-vars -c $cl/$f.c -o $cl/$f.o45 >/dev/null 2>&1; then
        sz=$((16#$(./bin/objdump45 -h $cl/$f.o45 | awk '$2 == "TEXT" {print $3}')))
    else
        sz=999
    fi
    cl_sizes="$cl_sizes $f=$sz"
    [ $sz -le $max ] || cl_ok=0
done
./bin/nm45 $cl/b.o45 2>/dev/null | grep -q "W __rowcol_80" || cl_ok=0
if [ $cl_ok = 1 ]; then
    echo "SUCCESS: struct-array loops step a pointer, repeated y * W + x share __rowcol_W (#548, #552:$cl_sizes)"
else
    echo "FAIL: #548/#552 code sizes:$cl_sizes (at most a=64 b=179, b with __rowcol_80)"
    failed=$((failed + 1))
fi

# #351: a global struct's array member at a constant index is one absolute
# address (was 22 and 33 bytes through a pointer built at run time)
cs=build/test/const_chain
mkdir -p $cs
printf 'struct player { unsigned char x, y, hp, maxhp, mp, maxmp, level, wdice, wsides, wplus, def; unsigned char items[20]; };\nstruct player pl;\nunsigned char out;\nvoid get_item(void) { out = pl.items[7]; }\nvoid dec_item(void) { pl.items[7]--; }\n' > $cs/p.c
if ./bin/cc45 -O2 -c $cs/p.c -o $cs/p.o45 >/dev/null 2>&1; then
    CS_DEC=$((16#$(./bin/nm45 $cs/p.o45 | awk '$3 == "_dec_item" {print $1}')))
    CS_END=$((16#$(./bin/objdump45 -h $cs/p.o45 | awk '$2 == "TEXT" {print $3}')))
else
    CS_DEC=999; CS_END=0
fi
if [ $CS_DEC -le 7 ] && [ $((CS_END - CS_DEC)) -le 9 ] && ./bin/objdump45 -d $cs/p.o45 | grep -q 'lda.*\$0012'; then
    echo "SUCCESS: a constant-index element of a struct's array member is an absolute address ($CS_DEC and $((CS_END - CS_DEC)) bytes)"
else
    echo "FAIL: constant-index struct array element (#351): get_item $CS_DEC bytes (<= 7), dec_item $((CS_END - CS_DEC)) (<= 9)"
    failed=$((failed + 1))
fi

# #353: &, |, ^ and shift chains by constants are one operation
# (w >> 4 >> 4 was eight 16-bit shifts; (x & 0x3c) & 0x0f two ands)
printf 'unsigned char get(void);\nunsigned int getw(void);\nunsigned char out;\nunsigned int outw;\nvoid f2(void) { out = (get() & 0x3c) & 0x0f; }\nvoid f8(void) { outw = (getw() >> 4) >> 4; }\n' > $cs/b.c
if ./bin/cc45 -O2 -c $cs/b.c -o $cs/b.o45 >/dev/null 2>&1; then
    CB=$(./bin/objdump45 -d $cs/b.o45 | grep -E '^\s+[0-9a-f]{4}:' | cut -f3- | tr '\n' ';')
else
    CB=""
fi
if [ -n "$CB" ] && [ $(printf '%s' "$CB" | grep -o 'and' | wc -l) -eq 1 ] && ! printf '%s' "$CB" | grep -q 'lsr\|ror'; then
    echo "SUCCESS: &, |, ^ and shift chains by constants are one operation"
else
    echo "FAIL: constant &/shift chains not folded (#353): $CB"
    failed=$((failed + 1))
fi

# #361: an element address computed once when two blocks index with the
# same value (&mons[m - 1]: each block has its own zext and subtract of m)
printf 'struct mon { unsigned char x, y, kind, hp, awake, stun, carry; };\nstruct mon mons[24];\nunsigned char habits[16];\nunsigned char out;\nvoid f(unsigned char m) {\n    if (!mons[m - 1].awake && (habits[mons[m - 1].kind] & 16)) out = 1;\n}\n' > $cs/cse.c
if ./bin/cc45 -O2 -c $cs/cse.c -o $cs/cse.o45 >/dev/null 2>&1 &&
   [ $(./bin/objdump45 -d $cs/cse.o45 | grep -c 'mul\|<_mons') -le 2 ] &&
   [ $((16#$(./bin/objdump45 -h $cs/cse.o45 | awk '$2 == "TEXT" {print $3}'))) -le 52 ]; then
    echo "SUCCESS: &mons[m - 1] computed once in two blocks"
else
    echo "FAIL: &mons[m - 1] computed twice (#361): $((16#$(./bin/objdump45 -h $cs/cse.o45 2>/dev/null | awk '$2 == "TEXT" {print $3}'))) bytes"
    failed=$((failed + 1))
fi

# #356: a field of an extern struct is an absolute address, as for one
# defined in the file (lda _pl+86, 3 bytes; was 20 through a pointer)
printf 'struct p { unsigned char a[86]; unsigned char x; };\nextern struct p pl;\nunsigned char out;\nvoid f(void) { out = pl.x; }\nvoid g(void) { pl.x = out; }\n' > $cs/ext.c
if ./bin/cc45 -O2 -c $cs/ext.c -o $cs/ext.o45 >/dev/null 2>&1 &&
   [ $(./bin/objdump45 -d $cs/ext.o45 | grep -c '; <_pl+86>') = 2 ] &&
   [ $((16#$(./bin/objdump45 -h $cs/ext.o45 | awk '$2 == "TEXT" {print $3}'))) -le 14 ]; then
    echo "SUCCESS: an extern struct's field is lda / sta _pl+86"
else
    echo "FAIL: an extern struct's field not an absolute address (#356): $(./bin/objdump45 -d $cs/ext.o45 2>&1 | grep -E 'lda|sta' | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# #657: a member of a local struct whose address was passed on is read at
# its fixed address (lda _find__ar+..., no pointer built from &L first; 152
# bytes since lo < hi became a subtraction, lo reloaded in the loop body)
printf 'struct line { unsigned start, y; unsigned char h, asc; };\nvoid get_line(unsigned l, struct line *L);\nunsigned find(unsigned n, unsigned dy) {\n    unsigned lo = 0, hi = n, mid;\n    struct line L;\n    while (lo < hi) {\n        mid = (lo + hi) / 2;\n        get_line(mid, &L);\n        if (L.y + L.h <= dy) lo = mid + 1; else hi = mid;\n    }\n    return lo;\n}\n' > $cs/lstr.c
if ./bin/cc45 -O2 -c $cs/lstr.c -o $cs/lstr.o45 >/dev/null 2>&1 &&
   CC45_NO_LOCAL_DIRECT=1 ./bin/cc45 -O2 -c $cs/lstr.c -o $cs/lstr0.o45 >/dev/null 2>&1 &&
   [ $(./bin/objdump45 -d $cs/lstr.o45 | sed -n '/lstr.c:9/,/lstr.c:6/p' | grep -c '),y') = 0 ] &&
   [ $((16#$(./bin/objdump45 -h $cs/lstr.o45 | awk '$2 == "TEXT" {print $3}'))) -le 154 ] &&
   [ $((16#$(./bin/objdump45 -h $cs/lstr0.o45 | awk '$2 == "TEXT" {print $3}'))) -ge 165 ]; then
    echo "SUCCESS: a local struct's member is read at its fixed address ($((16#$(./bin/objdump45 -h $cs/lstr.o45 | awk '$2 == "TEXT" {print $3}'))) bytes, $((16#$(./bin/objdump45 -h $cs/lstr0.o45 | awk '$2 == "TEXT" {print $3}'))) without)"
else
    echo "FAIL: a local struct's member read through a pointer (#657): $(./bin/objdump45 -h $cs/lstr.o45 2>&1 | awk '$2 == "TEXT" {print $3}') bytes"
    failed=$((failed + 1))
fi

# #658: an element of an array member of a global union, by a variable
# index, is sta _area+100,y: no address computed on each pass of the loop
printf 'union area { unsigned char m[256]; struct { unsigned char pad[100]; unsigned char rows[50]; } r; };\nextern union area area;\nvoid clear_rows(void) {\n    unsigned char r;\n    for (r = 0; r < 50; r++) area.r.rows[r] = 0;\n}\n' > $cs/ebase.c
if ./bin/cc45 -O2 -c $cs/ebase.c -o $cs/ebase.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d $cs/ebase.o45 | grep -q 'sta.*,y.*<_area+100>' &&
   [ $((16#$(./bin/objdump45 -h $cs/ebase.o45 | awk '$2 == "TEXT" && $5 == "CODE" {print $3}'))) -le 24 ]; then
    echo "SUCCESS: an array member's element is sta _area+100,y"
else
    echo "FAIL: an array member's element through a computed address (#658): $(./bin/objdump45 -d $cs/ebase.o45 2>&1 | grep -E 'sta|adc' | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# #659: a member of a local struct read again with nothing between that can
# change it (not across a call: its address was passed on) is read once
printf 'struct line { unsigned start, y; unsigned char h, asc; };\nvoid get_line(unsigned l, struct line *L);\nvoid put(unsigned v);\nunsigned f(unsigned n, unsigned dy) {\n    struct line L;\n    get_line(n, &L);\n    unsigned t = 0;\n    if (L.y > dy) t = L.y - dy;\n    t += L.y + L.h;\n    put(L.y);\n    return t + L.y;\n}\n' > $cs/lload.c
if ./bin/cc45 -O2 -c -S $cs/lload.c -o $cs/lload.s45 >/dev/null 2>&1 &&
   [ $(grep -c 'lda _f__local_[0-9]*+2$' $cs/lload.s45) = 2 ]; then
    echo "SUCCESS: a local struct's member is read once between calls"
else
    echo "FAIL: a local struct's member read again with nothing between (#659): $(grep -c 'lda _f__local_[0-9]*+2$' $cs/lload.s45 2>&1) reads of L.y, want 2 (once before the call, once after)"
    failed=$((failed + 1))
fi

# #660: the address of a global's member as a value (passed to a function)
# is the constant _area+100, not the global's address and an add
printf '#include <string.h>\nunion area { unsigned char m[256]; struct { unsigned char pad[100]; unsigned char rows[50]; } r; };\nextern union area area;\nvoid clear_rows(void) { memset(area.r.rows, 0, 50); }\n' > $cs/maddr.c
if ./bin/cc45 -O2 -c $cs/maddr.c -o $cs/maddr.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d $cs/maddr.o45 | grep -q 'lda.*#\$64.*<_area+100> lo' &&
   ! ./bin/objdump45 -d $cs/maddr.o45 | grep -q 'adc' &&
   [ $((16#$(./bin/objdump45 -h $cs/maddr.o45 | awk '$2 == "TEXT" && $5 == "CODE" {print $3}'))) -le 28 ]; then
    echo "SUCCESS: &g.member as an argument is the constant _area+100"
else
    echo "FAIL: &g.member as an argument computed at run time (#660): $(./bin/objdump45 -d $cs/maddr.o45 2>&1 | grep -E 'lda|adc' | head -4 | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# #355: a program reading the clock links none of mktime's date arithmetic
# (rtc_read called mktime for tm_wday / tm_yday: 4,176 bytes, now under 1,000)
printf '#include <time.h>\nunsigned char d;\nint main(void) { struct tm t; rtc_read(&t); d = t.tm_mday; return 0; }\n' > $cs/rtc.c
if ./bin/cc45 -O2 $cs/rtc.c -o $cs/rtc.prg >/dev/null 2>&1 && [ $(stat -c %s $cs/rtc.prg) -lt 1500 ]; then
    echo "SUCCESS: rtc_read links without mktime ($(stat -c %s $cs/rtc.prg) bytes)"
else
    echo "FAIL: a program calling rtc_read is $(stat -c %s $cs/rtc.prg 2>/dev/null) bytes (#355: < 1500)"
    failed=$((failed + 1))
fi

# #359: the parameter copy lists (__zp_args) at -Os, inline copies at -O2 (#1369),
# -O3 / -Ospeed; -fno-zp-args / -fzp-args and the pragma per function
printf 'void g(unsigned int v);\nvoid f(unsigned int x, unsigned int y, unsigned char c) { g(x); g(y); g(c); }\n#pragma cc45 optimize(no-zp-args)\nvoid h(unsigned int x, unsigned int y, unsigned char c) { g(x); g(y); g(c); }\n' > build/test/zpargs.c
za_ok=1
za_n() { ./bin/cc45 "$@" -c build/test/zpargs.c -o build/test/zpargs.o45 >/dev/null 2>&1 && ./bin/objdump45 -d build/test/zpargs.o45 | grep -c 'jsr.*<__zp_args>'; }
[ "$(za_n -O2)" = 0 ] || za_ok=0               # inline at -O2 (#1369)
[ "$(za_n -O2 -fzp-args)" = 1 ] || za_ok=0     # f lists, h (pragma) inline
[ "$(za_n -Os)" = 1 ] || za_ok=0
[ "$(za_n -O3)" = 0 ] || za_ok=0
[ "$(za_n -Ospeed)" = 0 ] || za_ok=0
[ "$(za_n -O2 -fno-zp-args)" = 0 ] || za_ok=0
[ "$(za_n -O3 -fzp-args)" = 1 ] || za_ok=0     # (h's pragma still wins)
if [ $za_ok -eq 1 ]; then
    echo "SUCCESS: parameter copy lists at -Os, inline at -O2 / -O3 / -Ospeed, by switch and pragma"
else
    echo "FAIL: -fzp-args by level / switch / pragma (#359)"
    failed=$((failed + 1))
fi

# A bitfield wider than its type is an error, also after a comma and unnamed
# (int e : 17 kept 16 bits without a word)
bf_ok=1
for decl in "int a, c : 7, e : 17;" "int : 17;" "char a : 4, b : 9;" "unsigned long long a : 40;"; do
    printf 'struct S { %s } s;\n' "$decl" > build/test/bfw.c
    $CC -c build/test/bfw.c -o build/test/bfw.o45 >/dev/null 2>&1 && bf_ok=0
done
printf 'struct S { int a, c : 7, e : 16; char d : 8; long l : 32, m : 20; int : 0; } s;\n' > build/test/bfw.c
$CC -c build/test/bfw.c -o build/test/bfw.o45 >/dev/null 2>&1 || bf_ok=0
if [ $bf_ok -eq 1 ]; then
    echo "SUCCESS: bitfield widths checked"
else
    echo "FAIL: bitfield widths checked"
    failed=$((failed + 1))
fi

# A static initializer that is not a compile-time constant is an error
# (it was emitted as zeros, #312)
nc_ok=1
for decl in "int g(void); int x = g();|initializer of 'x' is not a compile-time constant" \
            "int a; int y[] = { 1, a };|initializer element of 'y' is not a compile-time constant" \
            "int a; struct { int p, q; } s = { 1, a };|initializer element of 's' is not a compile-time constant"; do
    printf '%s\n' "${decl%%|*}" > build/test/nonconst.c
    $CC -c build/test/nonconst.c -o build/test/nonconst.o45 2>&1 | grep -qF "${decl#*|}" || nc_ok=0
done
if [ $nc_ok -eq 1 ]; then
    echo "SUCCESS: non-constant static initializers are errors"
else
    echo "FAIL: non-constant static initializers are errors"
    failed=$((failed + 1))
fi

# A case label that is not an integer constant expression is an error (it
# was taken as 0, #93)
printf 'int x;\nint g(int v) { switch (v) { case x: return 1; } return 0; }\n' > build/test/caselbl.c
if $CC -c build/test/caselbl.c -o build/test/caselbl.o45 2>&1 | grep -q "case label is not an integer constant expression"; then
    echo "SUCCESS: non-constant case labels are errors"
else
    echo "FAIL: non-constant case labels are errors"
    failed=$((failed + 1))
fi

# A bit-field width that is not a constant, and a failing _Static_assert on
# sizeof of a variable, are errors (#93)
pc_ok=1
printf 'int y;\nstruct D { unsigned b : y; } d;\n' > build/test/bfconst.c
$CC -c build/test/bfconst.c -o build/test/bfconst.o45 2>&1 | grep -q "integer constant expression for the bitfield width of 'b'" || pc_ok=0
printf 'long l;\n_Static_assert(sizeof l == 2, "long is 2");\n' > build/test/saconst.c
$CC -c build/test/saconst.c -o build/test/saconst.o45 2>&1 | grep -q "Static assertion failed.*long is 2" || pc_ok=0
if [ $pc_ok -eq 1 ]; then
    echo "SUCCESS: non-constant bit-field widths and failing static assertions are errors"
else
    echo "FAIL: non-constant bit-field widths and failing static assertions are errors"
    failed=$((failed + 1))
fi

# Elements of global arrays at a byte index as name+off,y, no address built
# in a pointer (#318): an extern array, a 600-byte one, read-modify-write,
# a constant offset (a byte widened for the index)
printf 'extern unsigned char ext[40];\nunsigned char big[600];\nvoid f(unsigned char i, unsigned char v) { ext[i]--; big[i] = v; big[i + 5] += 3; }\n' > build/test/elemy.c
if $CC -S build/test/elemy.c -o build/test/elemy.s45 >/dev/null 2>&1 &&
   [ "$(grep -cE '(_ext|_big)(\+5)?,y' build/test/elemy.s45)" -eq 5 ] &&
   ! grep -qE 'adc #<\(?(_ext|_big)' build/test/elemy.s45; then
    echo "SUCCESS: byte-table elements as name+off,y"
else
    echo "FAIL: byte-table elements as name+off,y"
    failed=$((failed + 1))
fi

# __zp globals (#67): base-page operands relocated against the variable
# (R_LOWX; a long's ldq too, #1128), absolute ones (lda abs,y) as its full
# address (R_WORD); ln45
# rejects base-page uses from code an interrupt handler reaches, a variable
# defined twice, and more than the area can hold (at most $30-$F1, 194 bytes)
zp_ok=1
printf '__zp unsigned char z;\n__zp long q;\n__zp unsigned char t[8];\nunsigned char f(void) { return z; }\nlong g(void) { return q; }\nunsigned char h(unsigned char i) { return t[i]; }\n' > build/test/zpg.c
if $CC -c build/test/zpg.c -o build/test/zpg.o45 >/dev/null 2>&1; then
    ./bin/nm45 -r build/test/zpg.o45 | grep -q 'R_LOWX *EXTERN *_z ' || zp_ok=0
    ./bin/nm45 -r build/test/zpg.o45 | grep -q 'R_LOWX *EXTERN *_q ' || zp_ok=0
    ./bin/nm45 -r build/test/zpg.o45 | grep -q 'R_WORD *EXTERN *_t' || zp_ok=0
    ./bin/nm45 build/test/zpg.o45 | grep -q 'A cc45.zpvar._z$' || zp_ok=0
else
    zp_ok=0
fi
printf '__zp unsigned char ticks;\nvoid helper(void) { ticks++; }\n__interrupt void isr(void) { helper(); }\nint main(void) { return ticks; }\n' > build/test/zpisr.c
$CC build/test/zpisr.c -o build/test/zpisr.prg 2>&1 | grep -q "uses the __zp variable '_ticks' and is reachable from interrupt handler" || zp_ok=0
printf '__zp int d;\nint main(void) { return d; }\n' > build/test/zpd1.c
printf '__zp int d;\nint g(void) { return d; }\n' > build/test/zpd2.c
printf '__zp unsigned char b[98];\nint g(void) { return b[1]; }\n' > build/test/zpd3.c
printf '__zp unsigned char a[98];\nint main(void) { return a[1]; }\n' > build/test/zpd4.c
for f in zpd1 zpd2 zpd3 zpd4; do $CC -c build/test/$f.c -o build/test/$f.o45 >/dev/null 2>&1 || zp_ok=0; done
./bin/ln45 -basic -o build/test/zpd.prg build/test/zpd1.o45 build/test/zpd2.o45 lib/build/c45.lib 2>&1 | grep -q "__zp variable '_d' is defined in" || zp_ok=0
./bin/ln45 -basic -o build/test/zpd.prg build/test/zpd4.o45 build/test/zpd3.o45 lib/build/c45.lib 2>&1 | grep -q "__zp variables need 196 bytes" || zp_ok=0
printf 'extern __zp unsigned char ua[];\nint main(void) { return ua[1]; }\n' > build/test/zpu.c
$CC -c build/test/zpu.c -o build/test/zpu.o45 2>&1 | grep -q "needs a size" || zp_ok=0
printf 'int f(int a) { __zp int t = a; return t; }\n' > build/test/zpl.c
$CC -c build/test/zpl.c -o build/test/zpl.o45 2>&1 | grep -q "__zp has no effect on a local variable" || zp_ok=0
if [ $zp_ok -eq 1 ]; then
    echo "SUCCESS: __zp globals: relocations and link checks"
else
    echo "FAIL: __zp globals: relocations and link checks"
    failed=$((failed + 1))
fi

# ~ folds in the constant's width (Issue #289): ~0x8000 and ~0xFFFF are
# 16-bit constants, with no "exceeds 16-bit range" warning
printf 'unsigned int r;\nvoid f(unsigned int p) { r = p & ~0x8000; r = p & ~0xFFFF; }\n' > build/test/bnot.c
if $CC -S build/test/bnot.c -o build/test/bnot.s45 >build/test/bnot.err 2>&1 &&
   ! grep -q "exceeds 16-bit range" build/test/bnot.err; then
    echo "SUCCESS: ~ folds in the constant's width"
else
    echo "FAIL: ~ folds in the constant's width"
    failed=$((failed + 1))
fi

# Constant arguments are stored straight into the parameter block (#290),
# and a long is tested by OR-ing its bytes in place (#295)
printf 'void g(unsigned char a, unsigned char b, unsigned int n);\nvoid f(void) { g(1, 2, 300); }\nunsigned char t(unsigned long v) { if (v) return 1; return 0; }\n' > build/test/codesize.c
if $CC -S build/test/codesize.c -o build/test/codesize.s45 2>/dev/null &&
   awk '/proc _f/,/endproc/' build/test/codesize.s45 | grep -v '^ *[.;]' | tr -s ' ' | tr '\n' '|' |
       grep -q 'lda #1| sta \$10| lda #2| sta \$12| lda #44| ldx #1| sta \$14| stx \$15| jmp _g' &&
   awk '/proc _t/,/endproc/' build/test/codesize.s45 | grep -q 'ora \$13' &&
   ! awk '/proc _t/,/endproc/' build/test/codesize.s45 | grep -q '__zp_scratch'; then
    echo "SUCCESS: constant arguments and wide zero tests"
else
    echo "FAIL: constant arguments and wide zero tests"
    failed=$((failed + 1))
fi

# File-scope redeclarations must agree (Issue #287): a different type or
# array size, static after non-static (and the reverse), a second
# initializer are errors; tentative definitions, extern + definition, a[]
# completed, static then extern are not
rd_ok=1
for src in 'unsigned int a[27];\nstatic unsigned int a;' 'unsigned int a[27];\nunsigned int a;' \
           'extern unsigned int a[27];\nstatic unsigned int a;' 'int a[3];\nint a[4];' \
           'extern int a;\nstatic int a;' 'static int a;\nint a;' 'int a = 1;\nint a = 2;'; do
    printf "$src\n" > build/test/redecl.c
    $CC -c build/test/redecl.c -o build/test/redecl.o45 >/dev/null 2>&1 && rd_ok=0
done
for src in 'int a;\nint a;\nint a = 3;' 'extern int a;\nint a = 1;' 'extern int a[];\nint a[27];' \
           'static int a;\nextern int a;' 'typedef unsigned char u8;\nextern u8 b[4];\nunsigned char b[4];' \
           'extern const char *s;\nconst char *s = "hi";' 'extern int (*fp)(int);\nint (*fp)(int);'; do
    printf "$src\n" > build/test/redecl.c
    $CC -c build/test/redecl.c -o build/test/redecl.o45 >/dev/null 2>&1 || rd_ok=0
done
if [ $rd_ok -eq 1 ]; then
    echo "SUCCESS: conflicting redeclarations of a global are errors"
else
    echo "FAIL: conflicting redeclarations of a global are errors"
    failed=$((failed + 1))
fi

# File-scope declarations of a function must agree and it has one body
# (Issue #806): the issue's two definitions are a cc45 error at the second
# (not duplicate labels from ca45), and so are a different return type,
# parameter, parameter count or `...`, and a second body of the same type;
# f() then a prototype, a[] and *a, a K&R definition and extern inline
# followed by the definition are not
fr_ok=1
printf 'int f(int a){return a;}\nint f(char *s){return 0;}\nint main(void){return f(1);}\n' > build/test/fredecl.c
fr_out=$($CC -c build/test/fredecl.c -o build/test/fredecl.o45 2>&1) && fr_ok=0
echo "$fr_out" | grep -q "fredecl.c:2:1: error: conflicting types for 'f'.*previous declaration at line 1" || fr_ok=0
echo "$fr_out" | grep -q "Assembler failed" && fr_ok=0
for src in 'int g(int a){return a;}\nint g(int a){return a+1;}' 'char *s(const char *x);\nchar *s(char *x){return x;}' \
           'int v(int, ...);\nint v(int n){return n;}' 'signed int r(void);\nunsigned int r(void){return 1;}' \
           'int n(int a);\nint n(int a, int b){return a+b;}' 'int q(int a);\nlong q(int a);'; do
    printf "$src\n" > build/test/fredecl.c
    $CC -c build/test/fredecl.c -o build/test/fredecl.o45 >/dev/null 2>&1 && fr_ok=0
done
for src in 'int h();\nint h(int a, int b);\nint h(int a, int b){return a+b;}' 'int k(int a[]);\nint k(int *a){return a[0];}' \
           'int v(int, ...);\nint v(int n, ...){return n;}' 'int kr(a) int a; {return a;}\nint kr(int a);' \
           'extern inline int ei(int a){return a;}\nint ei(int a){return a+1;}' \
           'const char *s(const char *x);\nconst char *s(const char *x){return x;}'; do
    printf "$src\n" > build/test/fredecl.c
    $CC -c build/test/fredecl.c -o build/test/fredecl.o45 >/dev/null 2>&1 || fr_ok=0
done
if [ $fr_ok -eq 1 ]; then
    echo "SUCCESS: conflicting function declarations and redefinitions are errors"
else
    echo "FAIL: conflicting function declarations and redefinitions are errors"
    failed=$((failed + 1))
fi

# A second declaration of a local in the same block is an error (Issue #859):
# it was accepted, the later one winning; also a parameter declared again in
# the body's outermost block, and two in a for's initializer. Shadowing in an
# inner block, extern twice, a for variable declared again in its body (C11
# 6.8.5p5: the body is an inner scope) and sibling blocks are not
lr_ok=1
printf 'int main(void) {\n    int x;\n    int x;\n    x = 1;\n    return x;\n}\n' > build/test/lredecl.c
lr_out=$($CC -c build/test/lredecl.c -o build/test/lredecl.o45 2>&1) && lr_ok=0
echo "$lr_out" | grep -q "lredecl.c:3:.*error: redeclaration of 'x' (previous declaration at line 2)" || lr_ok=0
for src in 'int main(void){int x; char *x; x = 0; return 0;}' 'int f(int a){int a = 2; return a;}' \
           'int main(void){int i = 0; {int j; static int j;} return i;}' \
           'int main(void){for (int i = 0, i = 1; i < 2; i++) {} return 0;}' \
           'int main(void){extern int e; int e; return 0;}'; do
    printf "$src\n" > build/test/lredecl.c
    $CC -c build/test/lredecl.c -o build/test/lredecl.o45 >/dev/null 2>&1 && { lr_ok=0; echo "  accepted: $src"; }
done
for src in 'int main(void){int x = 1; {int x = 2; x++;} return x;}' 'int f(int a){{int a = 2; return a;}}' \
           'int e;\nint main(void){extern int e; extern int e; return e;}' \
           'int main(void){int s = 0; for (int i = 0; i < 2; i++) {int i = 5; s += i;} return s;}' \
           'int main(void){{int t = 1; t++;} {int t = 2; return t;}}'; do
    printf "$src\n" > build/test/lredecl.c
    $CC -c build/test/lredecl.c -o build/test/lredecl.o45 >/dev/null 2>&1 || { lr_ok=0; echo "  rejected: $src"; }
done
if [ $lr_ok -eq 1 ]; then
    echo "SUCCESS: a local declared twice in one block is an error"
else
    echo "FAIL: a local declared twice in one block is an error"
    failed=$((failed + 1))
fi

# A function defined with extern is a definition (Issue #832): its body was
# dropped (no _g in the object, undefined at link); extern inline followed by
# the plain definition stays gnu89's (the plain one exported)
ed_ok=1
printf 'extern int g(int a){return a+1;}\nextern inline int h(int a){return a;}\nint h(int a){return a+2;}\nint main(void){return g(1)+h(1);}\n' > build/test/externdef.c
$CC -c build/test/externdef.c -o build/test/externdef.o45 >/dev/null 2>&1 || ed_ok=0
./bin/nm45 build/test/externdef.o45 2>/dev/null | grep -q " T _g$" || ed_ok=0
./bin/nm45 build/test/externdef.o45 2>/dev/null | grep -q " T _h$" || ed_ok=0
$CC -S build/test/externdef.c -o build/test/externdef.s45 >/dev/null 2>&1 && grep -q "adc #2" build/test/externdef.s45 || ed_ok=0
$CC build/test/externdef.c -o build/test/externdef.prg >/dev/null 2>&1 || ed_ok=0
if [ $ed_ok -eq 1 ]; then
    echo "SUCCESS: a function defined with extern is a definition (#832)"
else
    echo "FAIL: a function defined with extern is a definition (#832)"
    failed=$((failed + 1))
fi

# The constants of byte operations are bytes (Issue #288): p & ~0x80 on an
# unsigned char is and #127, with no "8-bit operand overflow" from ca45
printf 'unsigned char r;\nvoid f(unsigned char p) { r = p & ~0x80; r = p - 300; }\n' > build/test/byteimm.c
if $CC -S build/test/byteimm.c -o build/test/byteimm.s45 2>/dev/null &&
   grep -q "and #127" build/test/byteimm.s45 && ! grep -qE "#-|#300" build/test/byteimm.s45 &&
   ! $CC -c build/test/byteimm.c -o build/test/byteimm.o45 2>&1 | grep -q "operand overflow"; then
    echo "SUCCESS: byte operations have byte constants"
else
    echo "FAIL: byte operations have byte constants"
    failed=$((failed + 1))
fi

# __unlikely / __likely (Issue #75): the branch not expected to run comes
# after the function's rts, the expected path falls through; -O0 and
# -fno-reorder-blocks keep the source order
cat > build/test/likely.c <<'EOF'
void fail(void);
unsigned char n;
void f(unsigned char x) {
    if (__unlikely(x == 0)) fail();
    n = x;
}
EOF
cold_after_rts() {   # does the jsr _fail come after the function's rts?
    awk '/rts/ { r = 1 } /jsr _fail/ { print (r ? "after" : "before"); exit }' "$1"
}
if $CC -S build/test/likely.c -o build/test/likely.s45 2>/dev/null &&
   [ "$(cold_after_rts build/test/likely.s45)" = after ] &&
   $CC -O0 -S build/test/likely.c -o build/test/likely0.s45 2>/dev/null &&
   [ "$(cold_after_rts build/test/likely0.s45)" = before ] &&
   $CC -fno-reorder-blocks -S build/test/likely.c -o build/test/likelyn.s45 2>/dev/null &&
   [ "$(cold_after_rts build/test/likelyn.s45)" = before ]; then
    echo "SUCCESS: __unlikely code after the function's return"
else
    echo "FAIL: __unlikely code after the function's return"
    failed=$((failed + 1))
fi

# Character constants (Issue #300): capitals are $C1-$DA ('S' $D3), and a
# constant is its byte read as a char: negative from $80 up when plain char
# is signed (-fsigned-default without -funsigned-char), as in GCC
cc_ok=1
printf '_Static_assert('"'"'S'"'"' == 0xD3 && '"'"'s'"'"' == 0x53 && '"'"'\\xff'"'"' == 255, "u");\nint x;\n' > build/test/charconst.c
$CC -c build/test/charconst.c -o build/test/charconst.o45 >/dev/null 2>&1 || cc_ok=0
$CC -fsigned-default -funsigned-char -c build/test/charconst.c -o build/test/charconst.o45 >/dev/null 2>&1 || cc_ok=0
printf '_Static_assert('"'"'S'"'"' == -45 && '"'"'s'"'"' == 0x53 && '"'"'\\xff'"'"' == -1, "s");\nint x;\n' > build/test/charconst.c
$CC -fsigned-default -c build/test/charconst.c -o build/test/charconst.o45 >/dev/null 2>&1 || cc_ok=0
if [ $cc_ok -eq 1 ]; then
    echo "SUCCESS: character constants: capitals \$C1-\$DA, signed with a signed char"
else
    echo "FAIL: character constants: capitals \$C1-\$DA, signed with a signed char"
    failed=$((failed + 1))
fi

# Function pointer parameters with attributes after the name and array
# suffixes (int *p __attribute__((noescape)), const int a[]): accepted
printf 'void (*cb)(int *p __attribute__((noescape)));\nint (*sum)(const int a[], int n __attribute__((unused)));\nint x;\n' > build/test/fpattr.c
if $CC -c build/test/fpattr.c -o build/test/fpattr.o45 >/dev/null 2>&1; then
    echo "SUCCESS: function pointer parameters with attributes and array suffixes"
else
    echo "FAIL: function pointer parameters with attributes and array suffixes"
    failed=$((failed + 1))
fi

# Size (Issues #296, #297): no ldx #0 (the high byte of a char) before a
# ZP-convention call, whose arguments are in $10-$2F; no inx / dex
# restoring the flags of a dropped load at a label whose code sets them
cat > build/test/szchk.c <<'SRC'
unsigned int buf_len(unsigned int l);
void put(unsigned char c);
unsigned int cur_col, cur_line;
unsigned char k;
void f(unsigned char c) { if (c) cur_col = buf_len(cur_line); cur_line = 0; put(k); }
SRC
if $CC -S build/test/szchk.c -o build/test/szchk.s45 2>/dev/null &&
   ! grep -qE '^\s*inx$' build/test/szchk.s45 &&
   grep -A1 'lda _k' build/test/szchk.s45 | grep -q 'sta \$10'; then
    echo "SUCCESS: no dead ldx before ZP calls, no dead flag restores"
else
    echo "FAIL: no dead ldx before ZP calls, no dead flag restores"
    failed=$((failed + 1))
fi

# Purity inference (-fipa-pure-const): a static function computing only from
# its argument is const, so sq(a) + sq(a) calls it once; not with
# -fno-ipa-pure-const, nor for one that reads a global
printf '__attribute__((noinline)) static int sq(int x) { return x * x; }\nunsigned char g;\n__attribute__((noinline)) static int rd(int x) { return x + g; }\nint f(int a) { return sq(a) + sq(a) + rd(a) + rd(a); }\n' > build/test/pinfer.c
if $CC -Roptir -c build/test/pinfer.c -o build/test/pinfer.o45 2>&1 | grep -q "reuses the result of a call of _sq" &&
   ! $CC -Roptir -c build/test/pinfer.c -o build/test/pinfer.o45 2>&1 | grep -q "reuses the result of a call of _rd" &&
   ! $CC -fno-ipa-pure-const -Roptir -c build/test/pinfer.c -o build/test/pinfer.o45 2>&1 | grep -q "reuses the result"; then
    echo "SUCCESS: purity inference"
else
    echo "FAIL: purity inference"
    failed=$((failed + 1))
fi

# break N (Issue #71): more levels than the loops/switches around it, 0 or
# a level over 255 are errors; break 1 and a switch as a level are not
bn_ok=1
for src in 'int f(void){ int i; for(i=0;i<3;i++) break 2; return i; }' \
           'int f(int x){ int i; for(i=0;i<3;i++) switch(x){ case 1: break 3; } return i; }' \
           'int f(void){ int i; for(i=0;i<3;i++) break 0; return i; }' \
           'int f(void){ int i; for(i=0;i<3;i++) break 256; return i; }' \
           'int f(void){ int i; for(i=0;i<3;i++){ int g(void){ break 2; return 0; } g(); } return i; }'; do
    printf '%s\n' "$src" > build/test/breakn.c
    $CC -c build/test/breakn.c -o build/test/breakn.o45 >/dev/null 2>&1 && bn_ok=0
done
for src in 'int f(void){ int i; for(i=0;i<3;i++) break 1; return i; }' \
           'int f(int x){ int i; for(i=0;i<3;i++) switch(x){ case 1: break 2; } return i; }' \
           'int f(void){ int i, j; for(i=0;i<3;i++) for(j=0;j<3;j++) break 2; return i + j; }'; do
    printf '%s\n' "$src" > build/test/breakn.c
    $CC -c build/test/breakn.c -o build/test/breakn.o45 >/dev/null 2>&1 || bn_ok=0
done
if [ $bn_ok -eq 1 ]; then
    echo "SUCCESS: break N levels are checked"
else
    echo "FAIL: break N levels are checked"
    failed=$((failed + 1))
fi

# A local or parameter that shadows a const global is writable (Issue #285);
# the global is read-only again when the local's scope ends
sh_ok=1
for src in "const char cr = 13; unsigned char f(unsigned char c) { unsigned char cr; cr = c; cr++; return cr; }" \
           "extern const char cr; unsigned char f(unsigned char cr) { cr = 1; return cr; }" \
           "const char i = 3; int f(void) { int s = 0; for (int i = 0; i < 4; i++) s += i; return s; }"; do
    printf '%s\n' "$src" > build/test/cshadow.c
    $CC -c build/test/cshadow.c -o build/test/cshadow.o45 >/dev/null 2>&1 || sh_ok=0
done
for src in "const char cr = 13; void f(void) { { char cr; cr = 2; } cr = 1; }" \
           "const char cr = 13; void g(char cr) { cr = 1; } void f(void) { cr = 1; }" \
           "const char i = 3; void f(void) { for (int i = 0; i < 4; i++) ; i = 1; }"; do
    printf '%s\n' "$src" > build/test/cshadow.c
    $CC -c build/test/cshadow.c -o build/test/cshadow.o45 2>&1 | grep -q "read-only location" || sh_ok=0
done
if [ $sh_ok -eq 1 ]; then
    echo "SUCCESS: a local shadowing a const global is writable"
else
    echo "FAIL: a local shadowing a const global is writable"
    failed=$((failed + 1))
fi

# A directory as input: an error (it was read as an empty file); a directory
# with a header's name is skipped by the include search
mkdir -p build/test/dirinput_c/stdio.h
printf '#include "stdio.h"\nint main(void) { printf("x"); return 0; }\n' > build/test/dirinput_c/t.c
dir_out=$($CC build/test/dirinput_c 2>&1)
if ! $CC build/test/dirinput_c >/dev/null 2>&1 && grep -q "is a directory" <<< "$dir_out" &&
   $CC -c build/test/dirinput_c/t.c -o build/test/dirinput_c.o45 >/dev/null 2>&1; then
    echo "SUCCESS: a directory as input"
else
    echo "FAIL: a directory as input ($dir_out)"
    failed=$((failed + 1))
fi

# A macro redefined differently (#311): a warning at the redefinition and a
# note at the previous one; none for an identical redefinition (white space
# aside); parameter names count; -D and predefined macros too; #warning's
# line is its own
mkdir -p build/test/macroredef
mr=build/test/macroredef/m.c
printf '#define REG_SMALL 2\n#define REG_SMALL 1024\n#define SAME 5\n#define SAME  5\n#define F(a) a\n#define F(b) b\n#define G(a) (a +  1)\n#define G(a) (a + 1)\n#define DX 3\n#define __STDC_HOSTED__ 1\n#warning on line 11\nint f(void) { return REG_SMALL + SAME + F(1) + G(2) + DX; }\n' > $mr
mr_out=$($CC -O2 -DDX=4 -c $mr -o build/test/macroredef/m.o45 2>&1)
if grep -q "m.c:2: warning: macro 'REG_SMALL' redefined differently" <<< "$mr_out" &&
   grep -q "m.c:1: note: the previous definition of 'REG_SMALL'" <<< "$mr_out" &&
   grep -q "m.c:6: warning: macro 'F' redefined" <<< "$mr_out" && grep -q "m.c:5: note: the previous definition of 'F'" <<< "$mr_out" &&
   grep -q "m.c:9: warning: macro 'DX' redefined" <<< "$mr_out" && grep -q "'DX' was defined on the command line" <<< "$mr_out" &&
   grep -q "m.c:10: warning: macro '__STDC_HOSTED__' redefined" <<< "$mr_out" && grep -q "is predefined" <<< "$mr_out" &&
   [ "$(grep -c 'redefined differently' <<< "$mr_out")" = 4 ] && grep -q "on line 11 at .*m.c:11" <<< "$mr_out"; then
    echo "SUCCESS: a macro redefined differently is warned about (both places); identical ones are not"
    passed=$((passed + 1))
else
    echo "FAIL: macro redefinition warnings ($mr_out)"
    failed=$((failed + 1))
fi

# #639: --help lists the options cc45 takes, the base-page block area right,
# cp45's log prefix; -floop-idioms is implemented; __CC45_VERSION__ follows the
# suite's version; offsetof in every constant expression, sizeof(typeof(x)),
# __builtin_abs / __builtin_labs with <stdlib.h> (inline: no call)
T639=build/test/t639
mkdir -p $T639
hlp=$(./bin/cc45 --help)
h639=1
for o in -fstack-size -foverlay -ffunction-sections -floop-idioms -Rcodegen -fimplicit-function-declaration \
         -fsigned-char -fstack16 -V -fno-staticalloc; do
    echo "$hlp" | grep -q -- "^  $o\b" || { h639=0; echo "  (--help lacks $o)"; }
done
echo "$hlp" | grep -q '\$80-\$F1' && ! echo "$hlp" | grep -q 'E9' || h639=0
./bin/cp45 --help | grep -q '\[cp45:INFO\]' || h639=0
printf 'int main(void) { return 0; }\n' > $T639/m.c
fut=$(./bin/cc45 -O2 --future -floop-idioms -c $T639/m.c -o $T639/m.o45 2>&1)
[ -z "$fut" ] || h639=0
ver=$(sed -n 's/^#define SUITE_VERSION "\([0-9]*\)\.\([0-9]*\)\.\([0-9]*\).*/\1 \2 \3/p' include/Version.hpp)
printf 'v=__CC45_VERSION__\n' > $T639/v.c
./bin/cc45 -O2 -E $T639/v.c -o $T639/v.i 2>/dev/null
[ "$(grep -o 'v=[0-9]*' $T639/v.i)" = "v=$(echo $ver | awk '{ print $1 * 10000 + $2 * 100 + $3 }')" ] || h639=0
cat > $T639/c.c <<'EOF'
#include <stddef.h>
#include <stdlib.h>
struct s { char a; int b[3]; long c; };
_Static_assert(offsetof(struct s, c) == 7, "c");
_Static_assert(__builtin_offsetof(struct s, b[2]) == 5, "b[2]");
char pad[offsetof(struct s, b)];
enum { E = offsetof(struct s, c) };
struct bf { unsigned w : offsetof(struct s, b) + 3; };
long l;
int f(int x, long y) {
    _Static_assert(sizeof(typeof(l)) == 4 && sizeof(typeof(pad)) == 1 && sizeof(typeof(l) *) == 2, "typeof");
    switch (x) { case offsetof(struct s, c): return 1; case E + 1: return 2; }
    return __builtin_abs(x) + (int)__builtin_labs(y) + abs(x);
}
EOF
if ./bin/cc45 -O2 -c $T639/c.c -o $T639/c.o45 > $T639/c.log 2>&1 && ! ./bin/nm45 $T639/c.o45 | grep -q 'U _*\(__builtin_\)\?l\?abs'; then :; else
    h639=0; head -3 $T639/c.log
fi
if [ $h639 = 1 ]; then
    echo "SUCCESS: --help, cp45's prefix, -floop-idioms, __CC45_VERSION__, offsetof constants, sizeof(typeof), __builtin_abs (#639)"
    passed=$((passed + 1))
else
    echo "FAIL: #639 checks (--help / cp45 / --future -floop-idioms / __CC45_VERSION__ / offsetof / typeof / __builtin_abs)"
    failed=$((failed + 1))
fi

# #367: cc45 stopped while its trial assemblies run leaves no files behind
# (its temporary files are in a private directory under $TMPDIR) and no ca45
mkdir -p build/test_cc45_kill/tmp
rm -rf build/test_cc45_kill/tmp/* build/test_cc45_kill/w
mkdir -p build/test_cc45_kill/w
# (a file whose trial assemblies take a second or more: test_tgi_xemu.c's
# took under 0.1 s once ca45 stopped sweeping to its limit, #946)
for i in $(seq 1 600); do
    echo "unsigned char f$i(unsigned char *p, unsigned char n) { unsigned char i, s = 0; for (i = 0; i < n; i++) s += p[i] ^ i; return s; }"
done > build/test_cc45_kill/w/big.c
kd=$(cd build/test_cc45_kill && pwd)
# the ca45s running on its temp files (from /proc: no ps in minimal systems)
count_ca45s() {
    local n=0 p a
    for p in /proc/[0-9]*; do
        a=$(tr '\0' ' ' < "$p/cmdline" 2>/dev/null)
        case "$a" in *ca45\ "$kd"/tmp/cc45-*) n=$((n + 1)) ;; esac
    done
    echo $n
}
kseen=0
(cd build/test_cc45_kill/w && TMPDIR=$kd/tmp exec ../../../bin/cc45 -O2 -c big.c -o big.o45 >/dev/null 2>&1) & KP=$!
for i in $(seq 1 300); do
    [ "$(count_ca45s)" != 0 ] && { kseen=1; break; }
    sleep 0.1
done
kill -TERM $KP 2>/dev/null; wait $KP; krc=$?
sleep 0.5
kleft="$(ls build/test_cc45_kill/w | grep -v '^big.c$') $(ls -A build/test_cc45_kill/tmp)"
kca=$(count_ca45s)
if [ "$kseen" = 1 ] && [ "$krc" = 143 ] && [ -z "${kleft// /}" ] && [ "$kca" = 0 ]; then
    echo "SUCCESS: cc45 stopped during its trial assemblies leaves no files or ca45 behind"
    passed=$((passed + 1))
else
    echo "FAIL: cc45 stopped (#367): trial ca45 seen $kseen, status $krc, left '$kleft', $kca ca45 running"
    failed=$((failed + 1))
fi

# #721: a call's argument count checked against a prototype (too many, too
# few, (void)); () and K&R declarations and a variadic's extra arguments not
T721=build/test/args721; mkdir -p $T721; ok721=1
printf 'int f(int a, int b);\nint g(void){ return f(1, 2, 3); }\n' > $T721/many.c
printf 'int f(int a, int b);\nint g(void){ return f(1); }\n' > $T721/few.c
printf 'int v(void);\nint g(void){ return v(1); }\n' > $T721/void.c
printf 'int printf(const char *, ...);\nint k();\nint kr(a) int a; { return a; }\nint g(void){ printf("x", 1, 2); k(1, 2); return kr(1, 2); }\n' > $T721/ok.c
$CC -c $T721/many.c -o $T721/m.o45 2>&1 | grep -q "too many arguments to 'f': 3 given, 2 expected" || ok721=0
$CC -c $T721/few.c -o $T721/f.o45 2>&1 | grep -q "too few arguments to 'f': 1 given, 2 expected" || ok721=0
$CC -c $T721/void.c -o $T721/v.o45 2>&1 | grep -q "too many arguments to 'v': 1 given, 0 expected" || ok721=0
$CC -c $T721/ok.c -o $T721/ok.o45 >/dev/null 2>&1 || ok721=0
if [ $ok721 = 1 ]; then echo "SUCCESS: argument counts checked against prototypes (#721)"; else echo "FAIL: argument count check (#721)"; failed=$((failed + 1)); fi

# #724: a #pragma (or _Pragma) in a skipped #if group is not applied
printf '#if 0\n#pragma cc45 signed_default\n_Pragma("cc45 recurse")\n#endif\n#if 1\n#pragma cc45 unsigned_default\n#endif\nint x;\n' > $T721/pr.c
./bin/cp45 $T721/pr.c -o $T721/pr.i 2>/dev/null
if ! grep -q 'signed_default"\|recurse' <(grep -v unsigned_default $T721/pr.i) && grep -q '\.unsigned_default' $T721/pr.i; then
    echo "SUCCESS: pragmas in a skipped #if group ignored (#724)"
else echo "FAIL: pragma in a skipped group (#724): $(tr '\n' ' ' < $T721/pr.i)"; failed=$((failed + 1)); fi

# #727: no unused 4-byte buffer before a long-returning function
printf 'long lo(long a){ return a + 1; }\n' > $T721/lo.c
if $CC -c $T721/lo.c -o $T721/lo.o45 >/dev/null 2>&1 && ./bin/objdump45 -d $T721/lo.o45 | grep -q '^00000000 <_lo>' &&
   ! ./bin/nm45 $T721/lo.o45 | grep -q struct_buf; then
    echo "SUCCESS: a long-returning function starts its text, no __struct_buf (#727)"
else echo "FAIL: __struct_buf before a long-returning function (#727)"; failed=$((failed + 1)); fi

# [[attributes]] (#803): nodiscard warns when a call's result is dropped (not
# for (void)f()), deprecated at each use with its message, an unknown one is
# ignored with a warning, maybe_unused silences the unused warning
mkdir -p build/test/stdattr
sa=build/test/stdattr/a.c
printf '[[nodiscard("check")]] int f(void);\n[[deprecated("use g2")]] int g(void);\nint f(void) { return 1; }\nint g(void) { return 2; }\n[[frob]] int z;\nint h(void) {\n    [[maybe_unused]] int quiet;\n    int loud;\n    f();\n    (void)f();\n    return g();\n}\n' > $sa
sa_out=$($CC -O2 -c $sa -o build/test/stdattr/a.o45 2>&1)
if grep -q "a.c:9:5: warning: ignoring the result of 'f', declared nodiscard: check" <<< "$sa_out" &&
   [ "$(grep -c 'declared nodiscard' <<< "$sa_out")" = 1 ] &&
   grep -q "a.c:11:12: warning: 'g' is deprecated: use g2" <<< "$sa_out" && [ "$(grep -c 'is deprecated' <<< "$sa_out")" = 1 ] &&
   grep -q "a.c:5:3: warning: unknown attribute 'frob' ignored" <<< "$sa_out" &&
   grep -q "unused variable 'loud'" <<< "$sa_out" && ! grep -q "'quiet'" <<< "$sa_out"; then
    echo "SUCCESS: [[nodiscard]], [[deprecated]], [[maybe_unused]] and an unknown attribute warn as they should (#803)"
    passed=$((passed + 1))
else
    echo "FAIL: [[attribute]] warnings (#803): $sa_out"
    failed=$((failed + 1))
fi

# constexpr (#804): an initializer that is no constant, one missing, a value its
# type does not hold, are errors
ce_err() { printf '%s\n' "$1" > build/test/stdattr/c.c; $CC -O2 -c build/test/stdattr/c.c -o build/test/stdattr/c.o45 2>&1; }
if ce_err 'int y; constexpr int S = y;' | grep -q "constexpr variable 'S' initializer is not a constant expression" &&
   ce_err 'constexpr int T;' | grep -q "constexpr variable 'T' needs an initializer" &&
   ce_err 'constexpr unsigned char Q = 300;' | grep -q "constexpr variable 'Q': 300 does not fit in its type 'unsigned char'" &&
   ce_err 'constexpr int R = -1;' | grep -q "'R': -1 does not fit in its type 'int' (plain integers are unsigned in cc45" &&
   ! ce_err 'constexpr signed int K = -1; int a[K + 3];' | grep -q error; then
    echo "SUCCESS: constexpr initializers are checked (#804)"
    passed=$((passed + 1))
else
    echo "FAIL: constexpr initializer checks (#804)"
    failed=$((failed + 1))
fi

# & of a value that is not an lvalue is an error (#986: it compiled to a
# wrong pointer); lvalues, [] / unary *, functions and compound literals are not
addr_ok=1
addr_pre='float g(int i); int gi(void); void h(float *p); void hi(int *p); int a, b;'
for bad in 'h(&g(1));' 'hi(&gi());' 'hi(&(a + b));' 'hi(&(a = 3));' 'hi(&a++);' 'hi(&--a);' 'hi(&-a);' \
           'hi(&(a ? a : b));' 'hi(&(int)b);' 'hi(&(a, b));'; do
    printf '%s void t(void) { %s }\n' "$addr_pre" "$bad" > build/test/test_addr_bad.c
    if ./bin/cc45 -O2 -c build/test/test_addr_bad.c -o build/test/test_addr_bad.o45 > build/test/test_addr_bad.log 2>&1 ||
       ! grep -qF "lvalue required as unary '&' operand" build/test/test_addr_bad.log; then
        echo "  accepted: $bad"; addr_ok=0
    fi
done
printf '%s\nstruct S { int m; } s, *ps; int arr[4]; void (*fp)(int *);\nvoid t(void) { hi(&a); hi(&arr[1]); hi(&*&b); hi(&s.m); hi(&ps->m); hi(&(a)); fp = &hi; h(&(float){ 1.5 }); hi(&*(int *)0x1000); }\n' "$addr_pre" > build/test/test_addr_ok.c
./bin/cc45 -O2 -c build/test/test_addr_ok.c -o build/test/test_addr_ok.o45 || addr_ok=0
if [ $addr_ok = 1 ]; then
    echo "SUCCESS: & of a non-lvalue is an error (#986)"
    passed=$((passed + 1))
else
    echo "FAIL: & of a non-lvalue (#986)"
    failed=$((failed + 1))
fi

# x[i] with neither operand an array or a pointer is an error (#1033: a local
# int hiding a global array compiled to a read of garbage); arrays, pointers,
# i[a], typedefs of both, far / near pointers, vectors and struct members are not
sub_ok=1
sub_pre='typedef unsigned long u32; typedef unsigned char u8; typedef int row[4]; typedef char *cp; u32 rad[16]; int k2[2][3];'
for bad in 'u32 rad = 5; return rad[p];' 'int k = 3; return k[1];' 'int k = 3; return 1[k];' 'int k = 3; return k[p + 1];' \
           'float f = 1; return f[0];' 'u8 c = 2; int q = 1; return c[q];'; do
    printf '%s int t(u8 p) { %s }\n' "$sub_pre" "$bad" > build/test/test_sub_bad.c
    if ./bin/cc45 -O2 -c build/test/test_sub_bad.c -o build/test/test_sub_bad.o45 > build/test/test_sub_bad.log 2>&1 ||
       ! grep -qF "subscripted value is neither array nor pointer" build/test/test_sub_bad.log; then
        echo "  accepted: $bad"; sub_ok=0
    fi
done
grep -qF "the local 'rad' hides the global array 'rad'" build/test/test_sub_bad.log 2>/dev/null ||
    { printf '%s int t(u8 p) { u32 rad = 5; return rad[p]; }\n' "$sub_pre" > build/test/test_sub_bad.c
      ./bin/cc45 -O2 -c build/test/test_sub_bad.c -o build/test/test_sub_bad.o45 2>&1 |
          grep -qF "the local 'rad' hides the global array 'rad'" || { echo "  no hint about the hidden global"; sub_ok=0; }; }
printf '%s\nstruct S { int m[3]; } s, *ps; char * __far fp; char __near *np; typedef int v4 __attribute__((vector_size(8)));\nint t(u8 p, int *ip, int a2[][3]) { row r; cp c = "ab"; v4 v = {1, 2, 3, 4}; int loc[3]; int i = 1;\n  return rad[p] + p[rad] + ip[i] + i[ip] + a2[1][i] + k2[1][2] + r[i] + c[1] + s.m[i] + ps->m[1] + fp[i] + np[1] + v[i] + loc[i] + i[loc] + "xy"[i] + (&loc[0])[1] + ((int *)0x1000)[i]; }\n' "$sub_pre" > build/test/test_sub_ok.c
./bin/cc45 -O2 -c build/test/test_sub_ok.c -o build/test/test_sub_ok.o45 || sub_ok=0
if [ $sub_ok = 1 ]; then
    echo "SUCCESS: subscript of a value neither array nor pointer is an error (#1033)"
    passed=$((passed + 1))
else
    echo "FAIL: subscript of a value neither array nor pointer (#1033)"
    failed=$((failed + 1))
fi

# --save-temps / -save-temps (#946): the assembly given to ca45 and each
# loop-rotation trial's kept in the current directory, each assembling with
# ca45 -c (a directory of its own: the names have cc45's pid)
stdir=build/test/save_temps
rm -rf $stdir; mkdir -p $stdir
printf 'unsigned char a[10];\nvoid f(void) { unsigned char i; for (i = 0; i < 10; i++) a[i] = i; }\n' > $stdir/t.c
st_ok=1
(cd $stdir && ../../../bin/cc45 -O2 -save-temps -c t.c -o t.o45 > out.txt 2>&1) || st_ok=0
ls $stdir/temp_*.s45 >/dev/null 2>&1 || st_ok=0
ls $stdir/temp_*.trial0.s45 >/dev/null 2>&1 || st_ok=0
for f in $stdir/temp_*.s45; do
    [ -f "$f" ] && ./bin/ca45 -c "$f" -o "$f.o45" >/dev/null 2>&1 || st_ok=0
done
grep -q "kept temp_.*\.trial0\.s45" $stdir/out.txt || st_ok=0
if [ $st_ok = 1 ]; then
    echo "SUCCESS: -save-temps keeps the assembly and the loop-rotation trials' (#946)"
    passed=$((passed + 1))
else
    echo "FAIL: -save-temps (#946)"
    failed=$((failed + 1))
fi

# __striped arrays (#767): an element has no address; only one-dimensional
# arrays of static storage, at most 256 elements; the planes indexed with X (a 16-bit read: Y, #1272)
st_ok=1
st_pre='#include <string.h>
struct M { unsigned char x; unsigned int hp; }; struct F { unsigned int b : 3; };
__striped struct M mob[4]; __striped unsigned int w[3]; __striped struct F fl[2];'
st_err() { printf '%s\n%s\n' "$st_pre" "$1" > build/test/test_striped_bad.c
           ./bin/cc45 -O2 -c build/test/test_striped_bad.c -o build/test/test_striped_bad.o45 2>&1; }
st_err 'void t(void) { struct M *p = &mob[1]; (void)p; }' | grep -qF "an element of a __striped array has no address" || { echo "  &a[i] accepted"; st_ok=0; }
st_err 'void t(void) { unsigned char *r = &mob[2].x; (void)r; }' | grep -qF "an element of a __striped array has no address" || { echo "  &a[i].m accepted"; st_ok=0; }
st_err 'void t(void) { memset(mob, 0, sizeof mob); }' | grep -qF "a __striped array has no address: index it" || { echo "  the array as a pointer accepted"; st_ok=0; }
st_err 'void t(void) { __striped int loc[4]; loc[0] = 1; }' | grep -qF "only an array of static storage can be striped" || { echo "  a local accepted"; st_ok=0; }
st_err 'void t(void) { fl[1].b = 2; }' | grep -qF "a bit-field in a __striped array's element is not supported" || { echo "  a bit-field accepted"; st_ok=0; }
st_err '__striped int big[300];' | grep -qF "at most 256 elements (300)" || { echo "  300 elements accepted"; st_ok=0; }
st_err '__striped int two[2][3];' | grep -qF "only a one-dimensional array can be striped" || { echo "  two dimensions accepted"; st_ok=0; }
st_err '__striped const char *names[2] = {"a", "b"};' | grep -qF "an initializer with addresses or strings cannot be striped" || { echo "  strings accepted"; st_ok=0; }
# an extern one: the planes, and sizeof unchanged
printf 'struct M { unsigned char x; unsigned int hp; };\nextern __striped struct M mob[4];\nunsigned int g(unsigned char i) { return mob[i].hp; }\nunsigned int s(void) { return sizeof mob + sizeof mob[0]; }\n' > build/test/test_striped_ext.c
./bin/cc45 -O2 -S build/test/test_striped_ext.c -o build/test/test_striped_ext.s45 &&
    grep -q 'lda _mob+4,y' build/test/test_striped_ext.s45 && grep -q 'lda _mob+8,y' build/test/test_striped_ext.s45 && ! grep -q plx build/test/test_striped_ext.s45 &&
    grep -qE '#15|#\$0F|#<15' build/test/test_striped_ext.s45 || { echo "  extern: planes or sizeof"; st_ok=0; }
if [ $st_ok = 1 ]; then
    echo "SUCCESS: __striped arrays: planes, errors (#767)"
    passed=$((passed + 1))
else
    echo "FAIL: __striped arrays (#767)"
    failed=$((failed + 1))
fi

# An unknown -O level: compiled at -O0 with a warning that says so, and the
# level meant for another compiler's spelling (#1004); the known ones silent
olvl_ok=1
printf 'int main(void) { return 0; }\n' > build/test/test_olevel.c
for c in "-Ospace|using -O0; did you mean -Os?" "-Oz|did you mean -Os?" "-Ofast|did you mean -Ospeed?" \
         "-Og|did you mean -O1?" "-O|without a level is -O0" "-O2x|(using -O2)" "-Oxyz|the levels: -O0 to -O9"; do
    ./bin/cc45 "${c%%|*}" -c build/test/test_olevel.c -o build/test/test_olevel.o45 2>&1 | grep -qF "${c##*|}" ||
        { echo "  no warning for ${c%%|*}"; olvl_ok=0; }
done
for o in -O0 -O2 -O9 -Os -Osize -Ospeed; do
    [ -z "$(./bin/cc45 $o -c build/test/test_olevel.c -o build/test/test_olevel.o45 2>&1)" ] || { echo "  $o warned"; olvl_ok=0; }
done
printf '10 PRINT 1\n' > build/test/test_olevel.bas
./bin/basic45 -Ofast build/test/test_olevel.bas -o build/test/test_olevel.prg 2>&1 | grep -qF "did you mean -Ospeed?" || olvl_ok=0
if [ $olvl_ok = 1 ]; then
    echo "SUCCESS: an unknown -O level is warned about (#1004)"
    passed=$((passed + 1))
else
    echo "FAIL: unknown -O level warnings (#1004)"
    failed=$((failed + 1))
fi

# ca45 .bpbyte (#1003): a base-page address as a byte, counted in cc45.bptop
# as an operand reaching N bytes; a symbol of another segment refused
bpb_ok=1
printf '    .cpu 45gs02\nproc _t\n    jsr _t\n    .bpbyte $34, 5\n    rts\nendproc\n' > build/test/test_bpbyte.s45
./bin/ca45 -c build/test/test_bpbyte.s45 -o build/test/test_bpbyte.o45 >/dev/null 2>&1 &&
    ./bin/nm45 build/test/test_bpbyte.o45 | grep -q '^00000039 . cc45.bptop' || { echo "  .bpbyte \$34, 5: cc45.bptop not \$39"; bpb_ok=0; }
od -An -tx1 build/test/test_bpbyte.o45 | tr -d '\n' | grep -q '20 00 00 34 60' || { echo "  .bpbyte: the byte not \$34"; bpb_ok=0; }
printf '    .cpu 45gs02\n    .extern ext\nproc _t\n    jsr _t\n    .bpbyte ext\n    rts\nendproc\n' > build/test/test_bpbyte2.s45
./bin/ca45 -c build/test/test_bpbyte2.s45 -o build/test/test_bpbyte2.o45 2>&1 | grep -q 'needs a constant base-page address' ||
    { echo "  .bpbyte ext: no error"; bpb_ok=0; }
if [ $bpb_ok = 1 ]; then
    echo "SUCCESS: ca45 .bpbyte (#1003)"
    passed=$((passed + 1))
else
    echo "FAIL: ca45 .bpbyte (#1003)"
    failed=$((failed + 1))
fi

# Float constant expressions folded (#1002): (real)(1.0 / 4096.0) and
# (real)(1.0 / 16) one constant, as (real)0.0625 is: no __float_div, no
# __float_utof, one multiply each (__f32scale: powers of two, #1011)
printf 'typedef float real;\nreal r, s;\nvoid g(void) { r = s * (real)(1.0 / 4096.0); }\nvoid h(void) { r = s * (real)(1.0 / 16); }\nvoid k(void) { r = s * (real)0.0625; }\nint n(void) { return (int)(7.5 * 2); }\n' > build/test/test_float_fold.c
if ./bin/cc45 -O2 -S build/test/test_float_fold.c -o build/test/test_float_fold.s45 2>/dev/null &&
   ! grep -qE '(jsr|jmp) __float_(div|utof|ftol|ftoi)' build/test/test_float_fold.s45 &&
   [ "$(grep -cE 'jsr __(float_mul|f32scale)' build/test/test_float_fold.s45)" = 3 ]; then
    echo "SUCCESS: float constant expressions folded (#1002)"
    passed=$((passed + 1))
else
    echo "FAIL: float constant expressions not folded (#1002)"
    failed=$((failed + 1))
fi

# -ffloat-copy-call=auto|always|never (#1008): a file with too few copies to
# pay for the helpers keeps its loops at auto, makes them calls at always
# (smaller), never as -fno-float-copy-call; another value refused
printf 'typedef float real;\nreal ax[8], bx[8];\nreal f(real x);\nreal dist(unsigned char i, unsigned char k) {\n    real dx = ax[i] - bx[k], dy = ax[i + 1] - bx[k + 1], dz = ax[i + 2] - bx[k + 2];\n    return dx * dx + dy * dy + dz * dz;\n}\n' > build/test/test_fcc.c
fcc_ok=1
for m in auto always never; do
    ./bin/cc45 -O2 -ffloat-copy-call=$m -c build/test/test_fcc.c -o build/test/test_fcc_$m.o45 2>/dev/null || fcc_ok=0
done
fcc_size() { printf '%d' "0x$(./bin/objdump45 -h "$1" | awk '/TEXT/{print $3}')"; }
if [ $fcc_ok = 1 ]; then
    sa=$(fcc_size build/test/test_fcc_auto.o45); sl=$(fcc_size build/test/test_fcc_always.o45); sn=$(fcc_size build/test/test_fcc_never.o45)
    [ "$sl" -lt "$sa" ] && [ "$sa" -le "$sn" ] || { echo "  sizes auto $sa, always $sl, never $sn"; fcc_ok=0; }
    ./bin/objdump45 -d build/test/test_fcc_always.o45 | grep -q '__f32' || { echo "  always: no helper calls"; fcc_ok=0; }
fi
./bin/cc45 -O2 -ffloat-copy-call=often -c build/test/test_fcc.c -o build/test/test_fcc_x.o45 2>&1 | grep -q 'auto, always or never' ||
    { echo "  -ffloat-copy-call=often: no error"; fcc_ok=0; }
if [ $fcc_ok = 1 ]; then
    echo "SUCCESS: -ffloat-copy-call=auto|always|never (#1008)"
    passed=$((passed + 1))
else
    echo "FAIL: -ffloat-copy-call=auto|always|never (#1008)"
    failed=$((failed + 1))
fi

# ca45: stq X / clc / ldq X, the ldq left out (#1012); kept when the flags it
# sets are read next, for an I/O register, across a label
printf '    .cpu 45gs02\nproc _t\n    stq $38\n    clc\n    ldq $38\n    adcq $30\n    stq $3c\n    ldq $3c\n    beq @x\n    stq $D770\n    ldq $D770\n    adcq $30\n    stq $40\n@x:\n    ldq $40\n    adcq $30\n    rts\nendproc\n' > build/test/test_stqldq.s45
if ./bin/ca45 -c build/test/test_stqldq.s45 -o build/test/test_stqldq.o45 >/dev/null 2>&1 &&
   [ "$(./bin/objdump45 -d build/test/test_stqldq.o45 | grep -cP '\tldq\t')" = 3 ] &&
   ! ./bin/objdump45 -d build/test/test_stqldq.o45 | grep -q 'ldq	\$38'; then
    echo "SUCCESS: ca45 stq X / clc / ldq X: the reload left out (#1012)"
    passed=$((passed + 1))
else
    echo "FAIL: ca45 stq X / ldq X reload (#1012)"
    failed=$((failed + 1))
fi

# ca45: sta x / lda x, the reload left out when N/Z are A's (after rol a, eor,
# adc ...), a symbol too, other stores between (#1121); kept for an I/O
# register and after a label. jsr / .loc / bra to an rts: a jmp (#1122)
printf '    .cpu 45gs02\n    .segment "bss"\n_g: .res 1\n    .segment "text"\n    .extern _ext\nproc _t\n    rol a\n    sta $32\n    lda $32\n    beq @a\n    eor #1\n    sta _g\n    sta $34\n    lda _g\n    beq @a\n    adc #1\n    sta $D020\n    lda $D020\n    beq @a\n    asl a\n    sta $36\n@l:\n    lda $36\n    bne @l\n@a:\n    jsr _ext\n    .loc "t.c", 9\n    bra @r\n    inc $20\n@r:\n    rts\nendproc\n' > build/test/test_stalda.s45
if ./bin/ca45 -c build/test/test_stalda.s45 -o build/test/test_stalda.o45 >/dev/null 2>&1; then
    stalda=$(./bin/objdump45 -d build/test/test_stalda.o45)
else
    stalda=""
fi
if [ -n "$stalda" ] && [ "$(grep -cP '\tlda\t' <<<"$stalda")" = 2 ] &&
   grep -qP '\tlda\tVIC4_BORDER' <<<"$stalda" && grep -qP '\tlda\t\$36' <<<"$stalda" &&
   grep -qP '\tjmp\t.*<_ext>' <<<"$stalda" && ! grep -qP '\tjsr\t' <<<"$stalda"; then
    echo "SUCCESS: ca45 sta x / lda x: the reload left out when N/Z are A's (#1121); jsr / bra to rts: jmp (#1122)"
    passed=$((passed + 1))
else
    echo "FAIL: ca45 sta x / lda x reload (#1121), jsr / bra to rts (#1122)"
    failed=$((failed + 1))
fi

# A float times / divided by a constant power of two: its exponent adjusted
# (__f32scale, #1011), no __float_div / __float_mul
printf '#pragma cc45 signed_default\ntypedef float real;\nreal pow2_div(long x) { return (real)x / (real)8388608.0; }\nreal pow2_mul(long x) { return (real)x * (real)(1.0 / 8388608.0); }\nreal pow2_lmul(real x) { return (real)65536.0 * x; }\n' > build/test/test_f32scale.c
if ./bin/cc45 -O2 -S build/test/test_f32scale.c -o build/test/test_f32scale.s45 2>/dev/null &&
   ! grep -qE '(jsr|jmp) __float_(div|mul)' build/test/test_f32scale.s45 &&
   [ "$(grep -c 'jsr __f32scale' build/test/test_f32scale.s45)" = 3 ]; then
    echo "SUCCESS: float * / by a power of two as __f32scale (#1011)"
    passed=$((passed + 1))
else
    echo "FAIL: float * / by a power of two (#1011)"
    failed=$((failed + 1))
fi

# A float read from a __bank array (#1010): a loop straight into __float_a /
# __float_b, not five ldz / lda / sta into a temporary copied after
printf '#pragma cc45 signed_default\ntypedef float real;\n__bank(0x800) real fa_[96], fb_[96];\nreal s;\nvoid far_read(unsigned char i) { s = fa_[i] * fb_[i]; }\n' > build/test/test_far_float.c
if ./bin/cc45 -O2 -S build/test/test_far_float.c -o build/test/test_far_float.s45 2>/dev/null &&
   [ "$(grep -c 'lda \[' build/test/test_far_float.s45)" = 2 ] &&
   grep -q 'sta __float_a,x' build/test/test_far_float.s45 && grep -q 'sta __float_b,x' build/test/test_far_float.s45 &&
   [ "$(grep -c '@__fcpy_[0-9]*:' build/test/test_far_float.s45)" -le 1 ]; then
    echo "SUCCESS: a far float read by a loop into __float_a / __float_b (#1010)"
    passed=$((passed + 1))
else
    echo "FAIL: far float reads (#1010)"
    failed=$((failed + 1))
fi

# && / || used as a value whose last operand is a _Bool (a variable, a
# function's result): that operand copied into the result, only the
# short-circuit path setting a constant (#932)
printf 'unsigned char x; _Bool flag;\n_Bool is_set(unsigned char);\n_Bool f(void) { return x && flag; }\n_Bool g(void) { return x || is_set(x); }\n' > build/test/test_andor_copy.c
if CC45_DUMP_IR=1 ./bin/cc45 -O2 -c build/test/test_andor_copy.c -o build/test/test_andor_copy.o45 2> build/test/test_andor_copy.ir &&
   [ "$(grep -c 'copy i8' build/test/test_andor_copy.ir)" = 2 ] &&
   [ "$(grep -c 'const i8' build/test/test_andor_copy.ir)" = 2 ]; then
    echo "SUCCESS: && / || copy a last operand that is a _Bool (#932)"
    passed=$((passed + 1))
else
    echo "FAIL: && / || with a _Bool last operand still branch to 1 / 0 (#932)"
    failed=$((failed + 1))
fi

# A range-based for (#809): an index of a byte for an array of at most 255
# elements; a pointer or an array parameter is an error
printf 'unsigned char a[4]; unsigned t;\nvoid f(void) { for (unsigned char v : a) t += v; }\n' > build/test/test_range_for.c
printf 'unsigned char *p; unsigned t;\nvoid f(void) { for (unsigned char v : p) t += v; }\n' > build/test/test_range_for_ptr.c
printf 'unsigned t;\nvoid f(unsigned char a[4]) { for (unsigned char v : a) t += v; }\n' > build/test/test_range_for_parm.c
if CC45_DUMP_IR=1 ./bin/cc45 -O2 -c build/test/test_range_for.c -o build/test/test_range_for.o45 2> build/test/test_range_for.ir &&
   grep -q 'cmp_ltu i8 .*, 4' build/test/test_range_for.ir &&
   ! ./bin/cc45 -O2 -c build/test/test_range_for_ptr.c -o build/test/test_range_for_ptr.o45 > build/test/test_range_for_ptr.err 2>&1 &&
   grep -q 'needs an array whose size is known' build/test/test_range_for_ptr.err &&
   ! ./bin/cc45 -O2 -c build/test/test_range_for_parm.c -o build/test/test_range_for_parm.o45 > build/test/test_range_for_parm.err 2>&1 &&
   grep -q 'needs an array whose size is known' build/test/test_range_for_parm.err; then
    echo "SUCCESS: range-based for: a byte index, a pointer or array parameter refused (#809)"
    passed=$((passed + 1))
else
    echo "FAIL: range-based for (#809)"
    failed=$((failed + 1))
fi

# Struct constructors (#814): a global or static object constructed with
# arguments, two constructors, a base without one are errors; T x(); stays a
# prototype
printf 'struct P { unsigned char x; P(unsigned char a) { this->x = a; } };\nstruct P g(3);\n' > build/test/test_ctor_g.c
printf 'struct P { unsigned char x; P(unsigned char a) { this->x = a; } };\nvoid f(void) { static struct P s(3); }\n' > build/test/test_ctor_s.c
printf 'struct P { unsigned char x; P(unsigned char a) { this->x = a; } P(void) { this->x = 0; } };\n' > build/test/test_ctor_two.c
printf 'struct B { unsigned char t; };\nstruct D : B { D(unsigned char a) : B(a) { } };\n' > build/test/test_ctor_base.c
printf 'struct P { unsigned char x; P(unsigned char a) { this->x = a; } };\nstruct P mk(unsigned char);\nvoid f(void) { struct P q(); }\n' > build/test/test_ctor_proto.c
ctor_err() { ! ./bin/cc45 -O2 -c "build/test/$1.c" -o "build/test/$1.o45" > "build/test/$1.err" 2>&1 && grep -q "$2" "build/test/$1.err"; }
if ctor_err test_ctor_g 'a global object constructed with arguments' &&
   ctor_err test_ctor_s 'a static object constructed with arguments' &&
   ctor_err test_ctor_two 'has a constructor already' &&
   ctor_err test_ctor_base "struct 'B' has no constructor" &&
   ./bin/cc45 -O2 -c build/test/test_ctor_proto.c -o build/test/test_ctor_proto.o45 2>/dev/null; then
    echo "SUCCESS: struct constructors: errors, T x(); a prototype (#814)"
    passed=$((passed + 1))
else
    echo "FAIL: struct constructors (#814)"
    failed=$((failed + 1))
fi

# Namespaces (#813): members mangled a__b__x (equal names in two namespaces
# link together); a::b::f defined out of its namespace; errors: a member not
# declared, ::x where a local x hides the file's, an unclosed namespace
printf 'namespace a { int f(void); }\nnamespace b { int f(void) { return 2; } }\nint a::f(void) { return 1; }\nint g(void) { return a::f() + b::f(); }\n' > build/test/test_ns.c
printf 'namespace a { int x; }\nint g(void) { return a::y; }\n' > build/test/test_ns_undecl.c
printf 'int v;\nint g(void) { int v = 1; return ::v; }\n' > build/test/test_ns_hide.c
printf 'namespace a { int x;\n' > build/test/test_ns_open.c
ns_err() { ! ./bin/cc45 -O2 -c "build/test/$1.c" -o "build/test/$1.o45" > "build/test/$1.err" 2>&1 && grep -q "$2" "build/test/$1.err"; }
if ./bin/cc45 -O2 -c build/test/test_ns.c -o build/test/test_ns.o45 2>/dev/null &&
   ./bin/nm45 build/test/test_ns.o45 | grep -q ' T _a__f$' && ./bin/nm45 build/test/test_ns.o45 | grep -q ' T _b__f$' &&
   ns_err test_ns_undecl "'a::y' is not declared" &&
   ns_err test_ns_hide "where a local 'v' hides it" &&
   ns_err test_ns_open "at the end of namespace 'a'"; then
    echo "SUCCESS: namespaces: mangled members, out-of-namespace definitions, errors (#813)"
    passed=$((passed + 1))
else
    echo "FAIL: namespaces (#813)"
    failed=$((failed + 1))
fi

# Character encodings as types (#778): one encoding converted to another is
# an error (argument, initializer, assignment, return, pointer comparison, a
# struct member); casts and plain char are accepted
enc_t() { printf '#include <stdio.h>\n%s\n' "$2" > "build/test/test_enc_$1.c"; }
enc_t arg  '__screen char row[4]; void f(void) { puts(row); }'
enc_t init 'void f(void) { __screen char c = p'"'"'A'"'"'; (void)c; }'
enc_t asg  '__petscii char *p; void f(void) { p = s"AB"; }'
enc_t ret  '__ascii char *f(void) { return p"X"; }'
enc_t cmp  '__ascii char *a; __screen char *b; int f(void) { return a == b; }'
enc_t mem  'struct L { __petscii char *t; }; void f(void) { struct L l; l.t = a"x"; }'
enc_t td   'typedef __screen char scr_t; scr_t *q; void f(void) { q = p"Z"; }'
enc_t bad  '__screen int n;'
enc_t ok   '__screen char row[4]; char plain[4]; __petscii char *p; void f(void) { puts((char *)row); puts("x"); p = plain; plain[0] = row[0]; p = (__petscii char *)row; puts(p"Y"); }'
enc_err() { ! ./bin/cc45 -O2 -c "build/test/test_enc_$1.c" -o "build/test/test_enc_$1.o45" > "build/test/test_enc_$1.err" 2>&1 && grep -q "$2" "build/test/test_enc_$1.err"; }
if enc_err arg "'__screen' characters where '__petscii' ones are expected (argument 1 of 'puts')" &&
   enc_err init "'__petscii' characters where '__screen' ones are expected (initializing 'c')" &&
   enc_err asg "'__screen' characters where '__petscii' ones are expected (assigning)" &&
   enc_err ret "'__petscii' characters where '__ascii' ones are expected (the result of 'f')" &&
   enc_err cmp "comparing a '__ascii' pointer with a '__screen' one" &&
   enc_err mem "'__ascii' characters where '__petscii' ones are expected (assigning)" &&
   enc_err td "'__petscii' characters where '__screen' ones are expected (assigning)" &&
   enc_err bad "qualify a character type, not 'int'" &&
   ./bin/cc45 -O2 -c build/test/test_enc_ok.c -o build/test/test_enc_ok.o45 2>/dev/null; then
    echo "SUCCESS: character encodings as types: conversions refused, casts and plain char accepted (#778)"
    passed=$((passed + 1))
else
    echo "FAIL: character encodings as types (#778)"
    failed=$((failed + 1))
fi

# Packed BCD (#771): constants encoded when compiled (a static one in its
# bytes), + - calls the decimal-mode routines; errors: a digit count, a
# constant that does not fit, * & -, a BCD value to an integer without a
# cast, a run-time integer in an operation
bcd_t() { printf '#include <bcd.h>\n%s\n' "$2" > "build/test/test_bcd_$1.c"; }
bcd_t ok   '__bcd(4) s = 1250; bcd16_t f(bcd16_t a) { return a + 1; }'
bcd_t dig  '__bcd(3) x;'
bcd_t fit  '__bcd(4) x = 12345;'
bcd_t mul  'bcd16_t s; void f(void) { s = s * 2; }'
bcd_t neg  'bcd16_t s; void f(void) { s = -s; }'
bcd_t conv 'bcd16_t s; int f(void) { int n = s; return n; }'
bcd_t mix  'bcd16_t s; unsigned n; void f(void) { s = s + n; }'
bcd_err() { ! ./bin/cc45 -O2 -c "build/test/test_bcd_$1.c" -o "build/test/test_bcd_$1.o45" > "build/test/test_bcd_$1.err" 2>&1 && grep -q "$2" "build/test/test_bcd_$1.err"; }
if ./bin/cc45 -O2 -S build/test/test_bcd_ok.c -o build/test/test_bcd_ok.s45 2>/dev/null &&
   grep -q '\$50, \$12\|\$1250\|4688' build/test/test_bcd_ok.s45 && grep -q '___bcd_add16' build/test/test_bcd_ok.s45 &&
   bcd_err dig '__bcd(D): D decimal digits, 2, 4 or 8' &&
   bcd_err fit '12345 does not fit __bcd(4) (0 to 9999)' &&
   bcd_err mul "operator '\*' on '__bcd(4)'" &&
   bcd_err neg "operator '-' on '__bcd(4)'" &&
   bcd_err conv "a '__bcd(4)' value converted to 'int' without a cast" &&
   bcd_err mix "an integer with a '__bcd(4)' value"; then
    echo "SUCCESS: packed BCD: constants encoded, decimal-mode +, errors (#771)"
    passed=$((passed + 1))
else
    echo "FAIL: packed BCD (#771)"
    failed=$((failed + 1))
fi

# A function that calls itself in static allocation (#1013): no stack-frame
# warning, its self-call marked for ln45, which still rejects a cycle
# through another file when the objects have no IR (-fno-lto; with it ln45
# gives the cycle's functions frames, B5 #1054)
printf 'typedef unsigned char u8;\nu8 oprim[16];\nunsigned long d(u8 i) { unsigned long v = i; if (oprim[i]) v += d(oprim[i]) * 3; return v; }\n' > build/test/test_selfrec.c
printf 'int g(int);\nint f(int n) { if (n == 0) return 0; return f(n - 1) + g(n) + 1; }\nint main(void) { return f(3); }\n' > build/test/test_selfrec_m1.c
printf 'int f(int);\nint g(int n) { return n > 5 ? f(n - 6) : n; }\n' > build/test/test_selfrec_m2.c
if ./bin/cc45 -O2 -S build/test/test_selfrec.c -o build/test/test_selfrec.s45 2> build/test/test_selfrec.err &&
   ! grep -q 'uses a stack frame' build/test/test_selfrec.err && grep -q 'cc45.selfrec._d = 1' build/test/test_selfrec.s45 &&
   grep -q 'self-call:' build/test/test_selfrec.s45 &&
   ./bin/cc45 -O2 -fno-lto -c build/test/test_selfrec_m1.c -o build/test/test_selfrec_m1.o45 2>/dev/null &&
   ./bin/cc45 -O2 -fno-lto -c build/test/test_selfrec_m2.c -o build/test/test_selfrec_m2.o45 2>/dev/null &&
   ! ./bin/ln45 -basic -o build/test/test_selfrec_m.prg build/test/test_selfrec_m1.o45 build/test/test_selfrec_m2.o45 lib/build/c45.lib > build/test/test_selfrec_m.log 2>&1 &&
   grep -q "'_f' uses static allocation but is recursive" build/test/test_selfrec_m.log; then
    echo "SUCCESS: a self-recursive function in static allocation (#1013)"
    passed=$((passed + 1))
else
    echo "FAIL: self-recursive static allocation (#1013)"
    failed=$((failed + 1))
fi

# hpos's shape (#1013 step 2): the addresses of its own locals given to its
# self-call: static allocation, the call given the locals' buffers
printf 'typedef signed long s32; typedef unsigned char u8;\nu8 oprim[16];\nvoid rel(u8 i, s32 *x, s32 *y);\nvoid hp(u8 i, s32 *x, s32 *y) { s32 rx, ry; u8 p; rel(i, x, y); p = oprim[i]; if (p) { hp(p, &rx, &ry); *x += rx; *y += ry; } }\n' > build/test/test_selfrec_buf.c
if ./bin/cc45 -O2 -S build/test/test_selfrec_buf.c -o build/test/test_selfrec_buf.s45 2> build/test/test_selfrec_buf.err &&
   ! grep -q 'uses a stack frame' build/test/test_selfrec_buf.err && grep -q 'cc45.selfrec._hp = 1' build/test/test_selfrec_buf.s45 &&
   grep -q 'ldax #_hp__srt_' build/test/test_selfrec_buf.s45 && ! grep -q 'ldax #_hp__local_' build/test/test_selfrec_buf.s45; then
    echo "SUCCESS: a self-call given the addresses of its caller's locals keeps static allocation (#1013)"
    passed=$((passed + 1))
else
    echo "FAIL: a self-call given the addresses of its caller's locals (#1013)"
    failed=$((failed + 1))
fi

# sim_state's shape: local arrays given to the self-call and indexed after it
# keep static allocation; an array also given to another function, an
# element's address given to the self-call, the address stored, or another
# pointer given to the self-call: a stack frame
printf 'typedef unsigned char u8;\nu8 oprim[16]; int *gp;\nvoid other(int *q);\nvoid st(u8 i, int *p) { int a[3]; u8 k; for (k = 0; k < 3; k++) p[k] = i + k; if (oprim[i]) { st(oprim[i], a); for (k = 0; k < 3; k++) p[k] += a[k]; } }\nvoid n1(u8 i, int *p) { int a[3]; a[0] = i; other(a); if (oprim[i]) { n1(oprim[i], a); p[0] = a[0]; } }\nvoid n2(u8 i, int *p) { int a[3]; a[1] = i; if (oprim[i]) { n2(oprim[i], &a[1]); p[0] = a[1]; } }\nvoid n3(u8 i, int *p) { int a[3]; gp = a; if (oprim[i]) { n3(oprim[i], a); p[0] = a[0]; } }\nvoid n4(u8 i, int *p) { int a[3]; if (oprim[i]) { n4(oprim[i], p); n4(oprim[i], a); p[0] = a[0]; } }\n' > build/test/test_selfrec_arr.c
if ./bin/cc45 -O2 -Ralloc -c build/test/test_selfrec_arr.c -o build/test/test_selfrec_arr.o45 > build/test/test_selfrec_arr.txt 2>&1 &&
   grep '^_st:' build/test/test_selfrec_arr.txt | grep -q 'static allocation' &&
   [ "$(grep -cE '^_n[1-4]: stack frame \(recursive\)' build/test/test_selfrec_arr.txt)" = 4 ]; then
    echo "SUCCESS: arrays given to a self-call keep static allocation, escaping ones a frame (#1013)"
    passed=$((passed + 1))
else
    echo "FAIL: arrays given to a self-call (#1013): $(grep -E '^_(st|n[1-4]):' build/test/test_selfrec_arr.txt | tr '\n' ' ')"
    failed=$((failed + 1))
fi

# A function that calls itself in static allocation keeps its block as laid
# out (its saves address it by offset): no slot sharing (#1013, #324)
printf 'typedef unsigned char u8; typedef unsigned long u32;\nu8 nx[8];\nu32 ext(u32 a);\nu32 sh(u8 i) { u32 t1 = ext(i), t2, keep; t2 = ext(t1 * 3); keep = t2 + t1 + 1000; if (nx[i]) keep += sh(nx[i]); return keep; }\nu32 flat(u8 i) { u32 t1 = ext(i), t2, keep; t2 = ext(t1 * 3); keep = t2 + t1 + 1000; if (nx[i]) keep += ext(nx[i]); return keep; }\n' > build/test/test_selfrec_share.c
if ./bin/cc45 -O2 -fno-zp-locals -Ralloc -c build/test/test_selfrec_share.c -o build/test/test_selfrec_share.o45 > build/test/test_selfrec_share.txt 2>&1 &&
   grep '^_sh:' build/test/test_selfrec_share.txt | grep -q 'static allocation' &&
   ! grep '^_sh:' build/test/test_selfrec_share.txt | grep -q 'before sharing' &&
   grep '^_flat:' build/test/test_selfrec_share.txt | grep -q 'before sharing'; then
    echo "SUCCESS: a self-recursive function's static block is not shared (#1013)"
    passed=$((passed + 1))
else
    echo "FAIL: a self-recursive function's static block was shared (#1013): $(grep -E '^_(sh|flat):' build/test/test_selfrec_share.txt)"
    failed=$((failed + 1))
fi

# A long sum (a + b + c ... is left-nested) compiles in linear time: the
# type of each operand asked for once, not twice (2^n steps: 18 terms took
# 15 s, test_sub_ok.c's 18 above 35 s; #1095, found under the sanitizers)
sum_e="ip[i]"
for k in $(seq 2 40); do sum_e="$sum_e + ip[i]"; done
printf 'int t(int *ip) { int i = 1;\n  return %s; }\n' "$sum_e" > build/test/test_long_sum.c
if timeout 10 ./bin/cc45 -O2 -c build/test/test_long_sum.c -o build/test/test_long_sum.o45 2>/dev/null; then
    echo "SUCCESS: a 40-term sum compiles in under 10 s"
    passed=$((passed + 1))
else
    echo "FAIL: a 40-term sum did not compile in 10 s (an operand's type computed more than once?)"
    failed=$((failed + 1))
fi

# ca45 (#1133): sta X / stx X+1 / sty X+2 / stz X+3 is stq X when the next
# instruction sets N/Z without reading them, a label on it too; then the
# stq $30 / ldq $30 reload before that stq is left out. Kept as four stores
# when a branch on a label reads the flags
printf '    .cpu 45gs02\nproc _t\n    .var cc45.fp = 0\n    stq $30\n    ldq $30\n    sta $1234\n    stx $1235\n    sty $1236\n    stz $1237\n@l:\n    lda $10\n    bne @l\n    rts\nendproc\nproc _u\n    .var cc45.fp = 0\n    sta $2234\n    stx $2235\n    sty $2236\n    stz $2237\n@m:\n    bne @m\n    rts\nendproc\n' > build/test/test_quad_label.s45
if ./bin/ca45 -O2 -c build/test/test_quad_label.s45 -o build/test/test_quad_label.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d build/test/test_quad_label.o45 > build/test/test_quad_label.txt &&
   grep -qP '\tstq\t\$1234' build/test/test_quad_label.txt &&
   ! grep -qP '\tldq\t' build/test/test_quad_label.txt &&
   grep -qP '\tstz\t\$2237' build/test/test_quad_label.txt; then
    echo "SUCCESS: ca45 quad store before a labelled lda, its reload left out (#1133)"
    passed=$((passed + 1))
else
    echo "FAIL: ca45 quad store before a labelled lda / stq-ldq reload (#1133)"
    failed=$((failed + 1))
fi

# cc45 -O2 (#1129): a dead ldx #0 before a call to a function of the same
# file (its liveness followed into the callee, past .loop / .zar / .sac /
# .local), and cmp #0 before the rts of a function whose caller reads no
# flags, both left out; ldx #0 kept before a call to another file's function
printf '#define R(a) (*(volatile unsigned char *)(a))\nvoid g(unsigned char c) { R(0xD081) = c; while (R(0xD082) & 0x80) ; }\nvoid f(unsigned char t, unsigned char n) { for (; n && !(R(0xD082) & 1); n--) g(t); }\n' > build/test/test_ldx_call.c
printf '#define R(a) (*(volatile unsigned char *)(a))\nextern void h(void);\nvoid f(unsigned char n) { for (; n && !(R(0xD082) & 1); n--) h(); }\n' > build/test/test_ldx_ext.c
if ./bin/cc45 -O2 -c build/test/test_ldx_call.c -o build/test/test_ldx_call.o45 2>/dev/null &&
   ./bin/cc45 -O2 -c build/test/test_ldx_ext.c -o build/test/test_ldx_ext.o45 2>/dev/null &&
   ! ./bin/objdump45 -d build/test/test_ldx_call.o45 | grep -qP '\tldx\t#\$00' &&
   ! ./bin/objdump45 -d build/test/test_ldx_call.o45 | grep -qP '\tcmp\t#\$00' &&
   ./bin/objdump45 -d build/test/test_ldx_ext.o45 | grep -qP '\tldx\t#\$00'; then
    echo "SUCCESS: dead ldx #0 before a same-file call and cmp #0 before rts left out (#1129)"
    passed=$((passed + 1))
else
    echo "FAIL: dead ldx #0 before a same-file call / cmp #0 before rts (#1129)"
    failed=$((failed + 1))
fi

# ca45 (#1129): the flags' record (#821) is not used in a round after
# another rewrote the statements: ldx $95 / txa made lda $95 in the txa's
# place kept its load (it was dropped as "N/Z already from $95", the record
# of the deleted ldx: bmi then tested $94; test_fixed_xemu.c's b < 0)
printf '    .cpu 45gs02\nproc _t\n    .var cc45.fp = 0\n    .loop 0\n    lda $94\n    ldx $95\n    txa\n    bmi @n\n    .loop 0\n    lda #1\n    sta $C0C0\n@n:\n    rts\nendproc\n' > build/test/test_nz_stale.s45
if ./bin/ca45 -O2 -c build/test/test_nz_stale.s45 -o build/test/test_nz_stale.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d build/test/test_nz_stale.o45 | grep -qP '\tlda\t\$95'; then
    echo "SUCCESS: ca45 keeps a load moved into a transfer's place before its branch (#1129)"
    passed=$((passed + 1))
else
    echo "FAIL: ca45 dropped lda \$95 before bmi: stale flags record (#1129)"
    failed=$((failed + 1))
fi

# cc45 (#1132): a symbol's address bytes as #<sym / #>sym (no and #$ff,
# no txa), p[k + i] as (p + k),y with Y = i (no 16-bit i + k)
cat > build/test/test_addr_fold.c <<'CEOF'
unsigned char secbuf[256], dmajob[18];
void f(void) {
    dmajob[12] = (unsigned)secbuf & 0xFF;
    dmajob[13] = (unsigned)secbuf >> 8;
}
unsigned char g(unsigned char *ent, unsigned char i) { return ent[5 + i]; }
CEOF
if ./bin/cc45 -O2 -c -fno-lto -o build/test/test_addr_fold.o45 build/test/test_addr_fold.c >/dev/null 2>&1; then
    dis=$(./bin/objdump45 -d build/test/test_addr_fold.o45)
    fdis=$(echo "$dis" | awk '/<_f>:/{p=1} /<_g>:/{p=0} p')
    gdis=$(echo "$dis" | awk '/<_g>:/{p=1} p')
    if ! echo "$fdis" | grep -qP '\t(and|txa|ldx)\b' && echo "$gdis" | grep -qP '\tldy\t\$' &&
       ! echo "$gdis" | grep -qP '\ttax\b'; then
        echo "SUCCESS: cc45 folds address bytes and p[k + i] (#1132)"
        passed=$((passed + 1))
    else
        echo "FAIL: cc45 address arithmetic not folded (#1132)"; echo "$dis"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: cc45 could not compile test_addr_fold.c (#1132)"
    failed=$((failed + 1))
fi

# cc45 (#1131): a for loop's && condition branches on each side (no 0 / 1
# made in $30 and tested); ca45: a store into the pool that sta $30+1 (an
# expression) overwrites, and one across #<_buf (a bss label), are dead
cat > build/test/test_for_and.c <<'CEOF'
#define R (*(volatile unsigned char *)0xD082)
void f(unsigned char c);
void s(void) { unsigned char n; for (n = 0x55; n && !(R & 1); n--) f(0x10); }
CEOF
printf '    .cpu 45gs02\n    .segment "code"\nproc _t\n    .var cc45.fp = 0\n    lda $10\n    sta $30\n    stx $31\n    lda #<_buf\n    sta $D000\n    lda $12\n    sta $30\n    sta $30+1\n    ldy #0\n    lda ($30),y\n    rts\nendproc\n    .segment "bss"\n_buf:\n    .res 4\n' > build/test/test_dead_scratch.s45
if ./bin/cc45 -O2 -c -fno-lto -o build/test/test_for_and.o45 build/test/test_for_and.c >/dev/null 2>&1 &&
   ! ./bin/objdump45 -d build/test/test_for_and.o45 | grep -qP '\tlda\t#\$01' &&
   ./bin/ca45 -O2 -c build/test/test_dead_scratch.s45 -o build/test/test_dead_scratch.o45 >/dev/null 2>&1 &&
   [ "$(./bin/objdump45 -d build/test/test_dead_scratch.o45 | grep -cP '\tst[ax]\t\$3[01]\b')" = 2 ]; then
    echo "SUCCESS: for's && branched on, dead pool stores across #<label and sta \$30+1 left out (#1131)"
    passed=$((passed + 1))
else
    echo "FAIL: for's && made a 0 / 1, or a dead pool store kept (#1131)"
    failed=$((failed + 1))
fi

# cc45 (#1140): a far pointer stepped in place keeps byte 3 (its 16 MB
# segment): lda/clc/adc/sta/bcc/inw, no inc of byte 3; -ffar-span carries it
printf 'unsigned char __far *sp;\nvoid f(unsigned char n, unsigned char v) { while (n--) { sp[0] = v; sp += 8; } }\n' > build/test/test_far_seg.c
if ./bin/cc45 -O2 -S -fno-lto build/test/test_far_seg.c -o build/test/test_far_seg.s >/dev/null 2>&1 &&
   grep -q 'inw \$31' build/test/test_far_seg.s && ! grep -q 'inc \$33' build/test/test_far_seg.s &&
   ./bin/cc45 -O2 -S -fno-lto -ffar-span build/test/test_far_seg.c -o build/test/test_far_seg_span.s >/dev/null 2>&1 &&
   grep -q 'inc \$33' build/test/test_far_seg_span.s; then
    echo "SUCCESS: a far pointer step stays in its 16 MB segment; -ffar-span carries into byte 3 (#1140)"
    passed=$((passed + 1))
else
    echo "FAIL: far pointer step: byte 3 carried by default, or not with -ffar-span (#1140)"
    failed=$((failed + 1))
fi

# cc45 (#1244): a byte of a global array at a 16-bit index: the index's low
# byte in Y, only the high bytes added (lda #<g / sta / lda i+1 / clc / adc
# #>g / sta / ldy i); i < a constant: the high bytes first (lda i+1 / cmp #31
# / bne)
printf 'unsigned char g[8192];\nvoid f(unsigned int p) { unsigned int k; for (k = p; k < 8191; k += p) g[k] = 0; }\n' > build/test/test_elem_hiy.c
if ./bin/cc45 -O2 -S -fno-lto build/test/test_elem_hiy.c -o build/test/test_elem_hiy.s >/dev/null 2>&1 &&
   grep -A6 'lda #<_g' build/test/test_elem_hiy.s | grep -q 'adc #>_g' &&
   grep -A6 'lda #<_g' build/test/test_elem_hiy.s | grep -q '^ *ldy ' &&
   grep -A2 'cmp #31' build/test/test_elem_hiy.s | grep -q 'bne'; then
    echo "SUCCESS: a byte array element: the index's low byte in Y; < a constant, high bytes first (#1244)"
    passed=$((passed + 1))
else
    echo "FAIL: byte array element by Y, or high-byte-first compare (#1244): $(grep -v '\.loc' build/test/test_elem_hiy.s | tr '\n' ';' | cut -c1-600)"
    failed=$((failed + 1))
fi

# cc45 (#1251): a counted loop whose variable only counts: down to 0 at the
# bottom (dec / bne, or dex / bne with the counter in X past lsrq $30, #1383;
# no cmp #8); crc32's bit test then c >> 1 on both paths
# as the shift's carry (lsrq / bcc, no bbr0); a loop whose counter is read
# after it: as written
printf 'unsigned long g;\nunsigned long f(const unsigned char *p, unsigned int n) { unsigned long c = 0xFFFFFFFFUL; unsigned char b; while (n--) { c ^= *p++; for (b = 0; b < 8; b++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : c >> 1; } return ~c; }\nunsigned char h(void) { unsigned char i; for (i = 3; i < 17; i++) g++; return i; }\n' > build/test/test_count_down.c
if ./bin/cc45 -O2 -fno-lto -c build/test/test_count_down.c -o build/test/test_count_down.o45 >/dev/null 2>&1 &&
   ./bin/objdump45 -d build/test/test_count_down.o45 > build/test/test_count_down.txt &&
   F=$(awk '/<_f>:/{on=1} /<_h>:/{on=0} on' build/test/test_count_down.txt) &&
   H=$(awk '/<_h>:/{on=1} on' build/test/test_count_down.txt) &&
   grep -qP '\tde[cx]\t' <<< "$F" && ! grep -qP '\tcmp\t#\$08' <<< "$F" &&
   grep -qP '\tlsrq\t' <<< "$F" && grep -qP '\tbcc\t' <<< "$F" && ! grep -qP '\tbbr0\t' <<< "$F" &&
   grep -qP '\tcmp\t#\$11' <<< "$H"; then
    echo "SUCCESS: a counter alone counted down (dec / bne); bit test then shift as the carry; a counter read after kept (#1251)"
    passed=$((passed + 1))
else
    echo "FAIL: count-down / bit-shift (#1251): $(tr '\n' ';' < build/test/test_count_down.txt | cut -c1-900)"
    failed=$((failed + 1))
fi

# cc45 (#1256): fib's self-calls copy the argument into its slots and call
# _fib__sac (not the thunk, __zp_args' loop), saving 2 bytes each (n, then
# the first result; not the result set on the other path); -O3 too, the
# copy not moved into a bsr routine
printf 'unsigned int fib(unsigned int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }\n' > build/test/test_selfcall.c
sc_ok=1; sc_why=""
for o in -O2 -O3; do
    if ./bin/cc45 $o -fno-lto -c build/test/test_selfcall.c -o build/test/test_selfcall.o45 >/dev/null 2>&1 &&
       ./bin/objdump45 -d build/test/test_selfcall.o45 > build/test/test_selfcall.txt; then
        B=$(awk '/<_fib__sac>:/{on=1} on' build/test/test_selfcall.txt)
        [ "$(grep -c 'jsr.*<_fib__sac>' <<< "$B")" -eq 2 ] || { sc_ok=0; sc_why+=" $o:sac"; }
        [ "$(grep -cP '\tpha\t' <<< "$B")" -eq 4 ] || { sc_ok=0; sc_why+=" $o:pha"; }
        ! grep -qP '\tbsr\t|__zp_args' <<< "$B" || { sc_ok=0; sc_why+=" $o:bsr"; }
    else sc_ok=0; sc_why+=" $o:build"; fi
done
if [ $sc_ok -eq 1 ]; then
    echo "SUCCESS: a self-call past the thunk, 2 bytes saved each (#1256)"
    passed=$((passed + 1))
else
    echo "FAIL: self-call (#1256):$sc_why: $(tr '\n' ';' < build/test/test_selfcall.txt | cut -c1-900)"
    failed=$((failed + 1))
fi

# cc45 (#1244): a byte array's index stepped by a variable and tested
# against a constant: a pointer stepped, tested against &fl[8190] as
# immediates (#>(_fl+8190), high bytes first), the step's carry past $FFFF
# tested once on the way in as the add's carry (lda #<(_fl+8190) / adc s /
# lda #>(_fl+8190) / adc s+1 / bcs); not at -Os (the loop twice)
printf 'unsigned char fl[8191];\nvoid mark(unsigned int k, unsigned int s) { for (; k <= 8190; k += s) fl[k] = 0; }\n' > build/test/test_ptrbound.c
pb_ok=1; pb_why=""
for o in -O2 -O3 -Os; do
    want=2; [ "$o" = -Os ] && want=0
    if ./bin/cc45 $o -fno-lto -c build/test/test_ptrbound.c -o build/test/test_ptrbound.o45 >/dev/null 2>&1 &&
       ./bin/objdump45 -d build/test/test_ptrbound.o45 > build/test/test_ptrbound.txt; then
        [ "$(grep -c '<_fl+8190> hi' build/test/test_ptrbound.txt)" -eq $want ] || { pb_ok=0; pb_why+=" $o:bound"; }
        if [ $want -eq 2 ]; then
            grep -A1 'lda.*<_fl+8190> lo' build/test/test_ptrbound.txt | grep -q 'clc' || { pb_ok=0; pb_why+=" $o:carry"; }
        fi
    else pb_ok=0; pb_why+=" $o:build"; fi
done
if [ $pb_ok -eq 1 ]; then
    echo "SUCCESS: a pointer stepped and tested against &fl[8190] (#1244)"
    passed=$((passed + 1))
else
    echo "FAIL: loop pointer bound (#1244):$pb_why: $(tr '\n' ';' < build/test/test_ptrbound.txt | cut -c1-900)"
    failed=$((failed + 1))
fi

# cc45 (matmul's size): mm's A[i][k] and B[k][j] through row pointers by
# byte counters are Y = k * 2 / lda (p),y, no 16-bit address computed
# (__mulc); the inner loop's start &B[0][j] after k = 0 is no hardware
# multiply ($D770); tb's long built from four bytes and taken apart is
# lda / eor #$FF / sta per byte, no long (stq / ldq)
cat > build/test/test_mms.c << 'EOF2'
typedef unsigned char u8; typedef unsigned int u16; typedef unsigned long u32;
extern void ext(void);
u16 A[20][20], B[20][20];
volatile u8 o[4];
u16 mm(void) { u8 i, j, k; u16 s = 0; ext(); for (i = 0; i < 20; i++) for (j = 0; j < 20; j++) for (k = 0; k < 20; k++) s += A[i][k] * B[k][j]; ext(); return s; }
void tb(u8 a, u8 b, u8 c, u8 d) { u32 t = ((u32)(u8)~d << 24) | ((u32)(u8)~c << 16) | ((u32)(u8)~b << 8) | (u8)~a; o[0] = (u8)t; o[1] = (u8)(t >> 8); o[2] = (u8)(t >> 16); o[3] = (u8)(t >> 24); }
EOF2
ms_ok=1; ms_why=""
for o in -O2 -Os; do
    if ./bin/cc45 $o -fno-lto -S build/test/test_mms.c -o build/test/test_mms.s45 >/dev/null 2>&1; then
        M=$(awk '/proc _mm$/{p=1} /endproc/{p=0} p' build/test/test_mms.s45)
        T=$(awk '/proc _tb/{p=1} /endproc/{p=0} p' build/test/test_mms.s45)
        { ! grep -q '__mulc' <<< "$M" && [ "$(grep -c 'lda (.*),y' <<< "$M")" -ge 4 ]; } || { ms_ok=0; ms_why+=" $o:index"; }
        ! grep -qi 'd77[0-9]\|MATH_' <<< "$M" || { ms_ok=0; ms_why+=" $o:start"; }
        { ! grep -qi 'stq\|ldq' <<< "$T" && [ "$(grep -ci 'eor #\$FF' <<< "$T")" -eq 4 ]; } || { ms_ok=0; ms_why+=" $o:bytes"; }
    else ms_ok=0; ms_why+=" $o:build"; fi
done
if [ $ms_ok -eq 1 ]; then
    echo "SUCCESS: a row through a pointer by a byte counter as lda (p),y; a loop start after k = 0 unmultiplied; a long's bytes read themselves"
    passed=$((passed + 1))
else
    echo "FAIL: matmul size cases:$ms_why: $(tr '\n' ';' < build/test/test_mms.s45 | cut -c1-900)"
    failed=$((failed + 1))
fi

# cc45 (dispatch's size): g's sei / cli asm leaves its parameters in the
# parameter block (no entry thunk: g starts with sei); h's (u8)(x >> 8) of
# a long parameter is lda $11; k's call through a pointer sets the jsr's
# operand before the arguments are copied into $10-$13; n's long set to a
# constant is lda #b / sta per byte, not the constant in A/X/Y/Z first
cat > build/test/test_dsz.c << 'EOF2'
typedef unsigned int (*op_t)(unsigned int, unsigned int);
extern op_t tab[4];
volatile unsigned char out[8];
unsigned int g(unsigned int a, unsigned int b) { __asm__("sei"); a = a * 3u + b; __asm__("cli"); return a + b; }
void h(unsigned long x) { unsigned long y = x ^ 0x01020304UL; out[0] = (unsigned char)(x >> 8); out[1] = (unsigned char)(y >> 24); }
unsigned int k(unsigned int v, unsigned int i) { return tab[i & 3](v, i); }
extern unsigned int ext(unsigned char);
unsigned long n(unsigned char c) { unsigned long s = 0x12345678UL; while (c--) s += ext(c); return s; }
EOF2
dz_ok=1; dz_why=""
for o in -O2 -Os; do
    if ./bin/cc45 $o -fno-lto -c build/test/test_dsz.c -o build/test/test_dsz.o45 >/dev/null 2>&1 &&
       ./bin/objdump45 -d build/test/test_dsz.o45 > build/test/test_dsz.txt &&
       ./bin/cc45 $o -fno-lto -S build/test/test_dsz.c -o build/test/test_dsz.s45 >/dev/null 2>&1; then
        awk '/<_g>:/{p=1;next} p && /^ +[0-9a-f]+:/{print; exit}' build/test/test_dsz.txt | grep -qP '\tsei' || { dz_ok=0; dz_why+=" $o:g"; }
        awk '/<_h>:/{p=1} /<_k>:/{p=0} p' build/test/test_dsz.txt | grep -qP 'lda\t\$11' || { dz_ok=0; dz_why+=" $o:h"; }
        K=$(awk '/proc _k/{p=1} /endproc/{p=0} p' build/test/test_dsz.s45)
        cs=$(grep -n 'sta @__call_site' <<< "$K" | head -1 | cut -d: -f1); a0=$(grep -n 'sta \$10' <<< "$K" | head -1 | cut -d: -f1)
        [ -n "$cs" ] && [ -n "$a0" ] && [ "$cs" -lt "$a0" ] || { dz_ok=0; dz_why+=" $o:k"; }
        N=$(awk '/proc _n/{p=1} /endproc/{p=0} p' build/test/test_dsz.s45 | awk '/^@entry/{p=1} p && /bra /{exit} p')
        { grep -q 'lda #18' <<< "$N" && grep -q 'sta _n__local_1+3' <<< "$N" && ! grep -q 'ldz' <<< "$N"; } || { dz_ok=0; dz_why+=" $o:n"; }
    else dz_ok=0; dz_why+=" $o:build"; fi
done
if [ $dz_ok -eq 1 ]; then
    echo "SUCCESS: sei / cli keep parameters in place; a long's byte read in place; a pointer call's jsr set first; a long constant byte by byte"
    passed=$((passed + 1))
else
    echo "FAIL: dispatch size cases:$dz_why: $(tr '\n' ';' < build/test/test_dsz.txt | cut -c1-900)"
    failed=$((failed + 1))
fi

if [ $failed -eq 0 ]; then
    echo "All tests passed!"
    exit 0
else
    echo "$failed tests failed."
    exit 1
fi
