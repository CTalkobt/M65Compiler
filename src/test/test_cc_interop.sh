#!/bin/bash
# test_cc_interop.sh — Comprehensive tests for calling convention interoperability
#
# Tests safe and unsafe calling convention combinations:
#   1. Stack → ZP calls (ALLOWED — fastcall interop)
#   2. ZP → Stack calls across modules (linker thunk; error with --no-thunks);
#      a variadic callee, or one with more than 32 bytes of parameters: the
#      call is a stack call already, no thunk (#1060); with LTO (both objects
#      with IR) the calls are made in the callee's convention, no thunk (#1055)
#   3. Indirect calls through function pointers
#   4. Struct returns across conventions
#   5. Long (32-bit) returns across conventions
#   6. Parameter passing edge cases
#   7. Variadic calls from ZP functions
#   8. .func_flags records from hand-written assembly

CC="./bin/cc45 -O2 -fno-zpcall"  # interop tests mark ZP functions __fastcall__; the rest is stack
AS="./bin/ca45"
LD="./bin/ln45"
XEMU="xemu-xmega65"
CRT0="lib/build/crt0.o45"
LIB="lib/build/c45_stack.lib"
NM="./bin/nm45"
mkdir -p build/test

failed=0
passed=0

pass() { echo "  ✓ PASS: $1"; passed=$((passed + 1)); }
fail() { echo "  ✗ FAIL: $1"; if [ -n "$2" ]; then echo "         $2"; fi; failed=$((failed + 1)); }

# run_xemu NAME SRC EXPECTED — build SRC, run it on xemu, compare the bytes at $4000
# (results[] in each test program) with EXPECTED (space-separated hex)
run_xemu() {
    local name=$1 src=$2 expected=$3
    local base="build/test/test_cc_$name"
    local n; n=$(echo "$expected" | wc -w)
    if ! $CC -c "$src" -o "$base.o45" 2>"$base.err"; then
        fail "$name compilation" "Compiler failed: $(head -3 "$base.err")"; return 1
    fi
    if ! $LD -basic -o "$base.prg" "$CRT0" "$base.o45" "$LIB" >/dev/null 2>"$base.lderr"; then
        fail "$name link" "Linker failed: $(head -3 "$base.lderr")"; return 1
    fi
    rm -f "$base.mem"
    timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$base.mem" -prg "$base.prg" </dev/null >/dev/null 2>&1
    if [ ! -f "$base.mem" ]; then fail "$name execution" "no memory dump"; return 1; fi
    ACTUAL=$(xxd -s $((16#4000)) -l "$n" -p "$base.mem" | sed 's/../& /g; s/ $//' | tr '[:lower:]' '[:upper:]')
    [ "$ACTUAL" = "$expected" ]
}

if ! command -v $XEMU &>/dev/null; then
    echo "xemu-xmega65 not found — skipping calling convention interop tests"
    exit 0
fi

echo "=========================================================================="
echo "  Calling Convention Interoperability Tests"
echo "=========================================================================="

# Test 1: Stack → ZP calls (ALLOWED)
# ===================================================================
echo ""
echo "=== Test 1: Stack → ZP calls (ALLOWED — fastcall interop) ==="

if run_xemu stack_to_zp src/test-resources/test_cc_stack_to_zp.c "1E 00 9B 00 23 FF"; then
    pass "Stack→ZP: zp_add(10,20)=30, zp_add(100,55)=155, zp_char_mul(5,7)=35"
elif [ -n "$ACTUAL" ]; then
    fail "stack_to_zp execution" "Expected: 1E 00 9B 00 23 FF, Got: $ACTUAL"
fi

# Test 2: ZP → Stack calls across modules (thunked; an error with --no-thunks)
# (-fno-lto: the machine code's calls; with LTO no thunk is needed, Test 2c)
# ===================================================================
echo ""
echo "=== Test 2: ZP → Stack calls (linker thunk; --no-thunks rejects) ==="

ZS=build/test/test_cc_zp_to_stack
if ./bin/cc45 -O2 -fno-lto -c -fzpcall src/test-resources/test_cc_zp_to_stack.c -o $ZS.o45 >/dev/null 2>$ZS.err &&
   ./bin/cc45 -O2 -fno-lto -c -fno-zpcall src/test-resources/test_cc_zp_to_stack_callee.c -o ${ZS}_callee.o45 >/dev/null 2>>$ZS.err; then
    if $LD --no-thunks -basic -o $ZS.prg "$CRT0" $ZS.o45 ${ZS}_callee.o45 "$LIB" >/dev/null 2>$ZS.lderr; then
        fail "ZP→Stack --no-thunks" "Linker should have rejected the zp_call -> stack_call calls, but succeeded"
    elif grep -q "calling convention mismatch: '_main' calls '_stack_add' (zp_call -> stack_call)" $ZS.lderr; then
        pass "ZP→Stack --no-thunks: calling convention mismatch reported"
    else
        fail "ZP→Stack --no-thunks" "Wrong linker message: $(grep -v '^INFO\|^DEBUG' $ZS.lderr | head -1)"
    fi
    rm -f $ZS.prg $ZS.mem
    if ! $LD -basic -o $ZS.prg "$CRT0" $ZS.o45 ${ZS}_callee.o45 "$LIB" >/dev/null 2>$ZS.lderr; then
        fail "ZP→Stack thunk link" "Linker failed: $(grep -v '^INFO\|^DEBUG' $ZS.lderr | head -1)"
    else
        timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $ZS.mem -prg $ZS.prg </dev/null >/dev/null 2>&1
        ACTUAL=$(xxd -s $((16#4000)) -l 7 -p $ZS.mem 2>/dev/null | sed 's/../& /g; s/ $//' | tr '[:lower:]' '[:upper:]')
        if [ "$ACTUAL" = "D2 04 73 57 34 12 FF" ]; then
            pass "ZP→Stack thunks: stack_add(1000,234)=1234, stack_mix(5,0x12345678,0x100)=0x12345773"
        else
            fail "ZP→Stack thunk execution" "Expected: D2 04 73 57 34 12 FF, Got: $ACTUAL"
        fi
    fi
else
    fail "ZP→Stack compilation" "Compiler failed: $(head -1 $ZS.err)"
fi

# Test 2b: a ZP-mode call to a variadic function of a stack-mode object (or one
# with more than 32 bytes of parameters): cc45
# makes it in the stack convention, cc45.stackcall.<callee> says so, and ln45
# makes no thunk (#1060); it links with --no-thunks and computes right
# ===================================================================
echo ""
echo "=== Test 2b: ZP → variadic Stack callee (no thunk, #1060) ==="

ZV=build/test/test_cc_zp_to_stack_va
if ./bin/cc45 -O2 -c -fzpcall src/test-resources/test_cc_zp_to_stack_va.c -o $ZV.o45 >/dev/null 2>$ZV.err &&
   ./bin/cc45 -O2 -c -fno-zpcall src/test-resources/test_cc_zp_to_stack_va_callee.c -o ${ZV}_callee.o45 >/dev/null 2>>$ZV.err; then
    rm -f $ZV.prg $ZV.mem
    if ! $LD --no-thunks -basic -o $ZV.prg "$CRT0" $ZV.o45 ${ZV}_callee.o45 "$LIB" >/dev/null 2>$ZV.lderr; then
        fail "ZP→variadic Stack --no-thunks" "Linker rejected it: $(grep -v '^INFO\|^DEBUG' $ZV.lderr | head -1)"
    else
        timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $ZV.mem -prg $ZV.prg </dev/null >/dev/null 2>&1
        ACTUAL=$(xxd -s $((16#4000)) -l 6 -p $ZV.mem 2>/dev/null | sed 's/../& /g; s/ $//' | tr '[:lower:]' '[:upper:]')
        if [ "$ACTUAL" = "3C 00 34 12 2D FF" ]; then
            pass "ZP→variadic / 36-byte Stack: no thunk, vsum(3,10,20,30)=60, vsum(1,0x1234)=0x1234, l9(1..9)=45"
        else
            fail "ZP→variadic Stack execution" "Expected: 3C 00 34 12 2D FF, Got: $ACTUAL"
        fi
    fi
else
    fail "ZP→variadic Stack compilation" "Compiler failed: $(head -1 $ZV.err)"
fi

# Test 2c: the same with LTO (both objects with IR): ln45 generates the calls
# in the callee's convention, no thunk (#1055): links with --no-thunks, and
# the same results
echo ""
echo "=== Test 2c: ZP → Stack with LTO (no thunk, #1055) ==="
ZL=build/test/test_cc_zp_to_stack_lto
if ./bin/cc45 -O2 -c -fzpcall src/test-resources/test_cc_zp_to_stack.c -o $ZL.o45 >/dev/null 2>$ZL.err &&
   ./bin/cc45 -O2 -c -fno-zpcall src/test-resources/test_cc_zp_to_stack_callee.c -o ${ZL}_callee.o45 >/dev/null 2>>$ZL.err; then
    rm -f $ZL.prg $ZL.mem
    if ! $LD --no-thunks -basic -o $ZL.prg "$CRT0" $ZL.o45 ${ZL}_callee.o45 "$LIB" >/dev/null 2>$ZL.lderr; then
        fail "ZP→Stack LTO --no-thunks" "Linker rejected it: $(grep -v '^INFO\|^DEBUG' $ZL.lderr | head -1)"
    else
        timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $ZL.mem -prg $ZL.prg </dev/null >/dev/null 2>&1
        ACTUAL=$(xxd -s $((16#4000)) -l 7 -p $ZL.mem 2>/dev/null | sed 's/../& /g; s/ $//' | tr '[:lower:]' '[:upper:]')
        if [ "$ACTUAL" = "D2 04 73 57 34 12 FF" ]; then
            pass "ZP→Stack LTO: no thunk (--no-thunks links), the same results"
        else
            fail "ZP→Stack LTO execution" "Expected: D2 04 73 57 34 12 FF, Got: $ACTUAL"
        fi
    fi
else
    fail "ZP→Stack LTO compilation" "Compiler failed: $(head -1 $ZL.err)"
fi

# Test 3: Struct returns across conventions
# ===================================================================
echo ""
echo "=== Test 3: Struct returns across conventions ==="

if run_xemu struct_return src/test-resources/test_cc_struct_return.c "0A 14 00 01 00 02 FF"; then
    pass "Struct returns: stack Point(10,20) and ZP Rect(256,512)"
elif [ -n "$ACTUAL" ]; then
    fail "struct_return execution" "Expected: 0A 14 00 01 00 02 FF, Got: $ACTUAL"
fi

# Test 4: Long (32-bit) returns across conventions
# ===================================================================
echo ""
echo "=== Test 4: Long (32-bit) returns across conventions ==="

if run_xemu long_return src/test-resources/test_cc_long_return.c "78 56 34 12 01 EF CD AB FF"; then
    pass "Long returns: stack (0x12345678) and ZP (0xABCDEF01)"
elif [ -n "$ACTUAL" ]; then
    fail "long_return execution" "Expected: 78 56 34 12 01 EF CD AB FF, Got: $ACTUAL"
fi

# Test 5: Parameter passing edge cases
# ===================================================================
echo ""
echo "=== Test 5: Parameter passing edge cases ==="

if run_xemu param_edge_cases src/test-resources/test_cc_param_edge_cases.c "0A 96 69 6E FF"; then
    pass "Parameter edge cases: 4-param ZP, 5-param stack, mixed types"
elif [ -n "$ACTUAL" ]; then
    fail "param_edge_cases execution" "Expected: 0A 96 69 6E FF, Got: $ACTUAL"
fi

# Test 6: Variadic calls from ZP functions
# ===================================================================
echo ""
echo "=== Test 6: Variadic calls from ZP functions ==="

if run_xemu zp_variadic src/test-resources/test_cc_zp_variadic.c "1E 00 14 00 38 01 FF"; then
    pass "Variadic from ZP: auto-fallback to stack convention"
elif [ -n "$ACTUAL" ]; then
    fail "zp_variadic execution" "Expected: 1E 00 14 00 38 01 FF, Got: $ACTUAL"
fi

# Test 7: Function attribute verification in .o45 objects
# ===================================================================
echo ""
echo "=== Test 7: Function attribute verification in .o45 objects ==="

$CC -c src/test-resources/test_cc_stack_to_zp.c -o build/test/test_cc_stack_to_zp.o45 2>/dev/null
if [ $? -eq 0 ]; then
    NM_OUT=$($NM -f build/test/test_cc_stack_to_zp.o45 2>/dev/null)

    if echo "$NM_OUT" | grep -q "zp_add.*zp_call"; then
        pass "ZP function attribute: zp_add has zp_call flag"
    else
        fail "ZP function attribute" "zp_add missing zp_call flag in .o45 object"
    fi

    if echo "$NM_OUT" | grep -q "main.*stack_call"; then
        pass "Stack function attribute: main has stack_call flag"
    else
        fail "Stack function attribute" "main missing stack_call flag in .o45 object"
    fi
else
    fail "Function attribute verification" "Could not create .o45 object"
fi

# Test 8: Assembly-level .func_flags directive and attributes
# ===================================================================
echo ""
echo "=== Test 8: Assembly-level .func_flags directive ==="

$AS -c src/test-resources/test_cc_asm.s45 -o build/test/test_cc_asm.o45 2>build/test/test_cc_asm.err
if [ $? -eq 0 ]; then
    NM_OUT=$($NM -f build/test/test_cc_asm.o45 2>/dev/null)

    if echo "$NM_OUT" | grep -q "zp_add.*zp_call"; then
        pass "Assembly: zp_add has zp_call from .func_flags directive"
    else
        fail "Assembly: zp_add .func_flags" "zp_add missing zp_call flag"
    fi

    if echo "$NM_OUT" | grep -q "zp_mul.*zp_call.*leaf"; then
        pass "Assembly: zp_mul has zp_call and leaf from .func_flags"
    else
        fail "Assembly: zp_mul .func_flags" "zp_mul missing zp_call or leaf flag"
    fi

    if echo "$NM_OUT" | grep -q "stack_answer.*stack_call"; then
        pass "Assembly: stack_answer has stack_call from .func_flags"
    else
        fail "Assembly: stack_answer .func_flags" "stack_answer missing stack_call flag"
    fi
else
    fail "Assembly: .func_flags directive parsing" "Assembler failed: $(cat build/test/test_cc_asm.err | head -1)"
fi

# A bare `proc` cannot carry .func_flags: ca45 warns
if $AS -c src/test-resources/test_cc_asm_unnamed.s45 -o build/test/test_cc_asm_unnamed.o45 >/dev/null 2>build/test/test_cc_asm_unnamed.err &&
   grep -q "func_flags in an unnamed 'proc' is ignored" build/test/test_cc_asm_unnamed.err; then
    pass "Assembly: .func_flags in a bare proc warns"
else
    fail "Assembly: .func_flags in a bare proc" "no warning: $(head -1 build/test/test_cc_asm_unnamed.err)"
fi

# Summary
# ===================================================================
echo ""
echo "=========================================================================="
echo "  Summary: $passed passed, $failed failed"
echo "=========================================================================="

if [ $failed -eq 0 ]; then
    echo "All tests PASSED ✓"
    exit 0
else
    echo "Some tests FAILED ✗"
    exit 1
fi
