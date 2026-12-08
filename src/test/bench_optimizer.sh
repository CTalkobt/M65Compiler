#!/bin/bash
# bench_optimizer.sh — the optimizer's effect on code size, and the results
# checked in xemu (make bench-optimizer)
#
# Builds src/test-resources/bench_optimizer.c at -O2 and at -O0: the
# standalone assembly's instruction lines and the programs' sizes (one-step
# builds, the library linked). Then runs both in xemu-xmega65 (#982: never
# mmemu) and checks the 16 result bytes at $C0C0 and the exit status at
# $FD/$FE, as test_xemu.sh does. Exit status 1 when a build or a check
# failed; without xemu the runs are skipped.
cd "$(dirname "$0")/../.." || exit 1

CC=bin/cc45
SRC=src/test-resources/bench_optimizer.c
BUILD=build/bench
XEMU=${XEMU:-xemu-xmega65}
# LICM 00 02 2B, strength reduction 90 0C 04, type narrowing 0A 15 04,
# algebraic 2A 00 2A, branch folding 42 43, array loop 26, the marker AA
EXPECTED="00 02 2b 90 0c 04 0a 15 04 2a 00 2a 42 43 26 aa"

mkdir -p $BUILD
fail=0

echo "==================================================================="
echo "  cc45 Optimizer Benchmark"
echo "==================================================================="
echo ""

for lv in 2 0; do
    echo "Compiling at -O$lv..."
    $CC -O$lv -S $SRC -o $BUILD/bench_O$lv.s45 2>/dev/null &&
        $CC -O$lv $SRC -o $BUILD/bench_O$lv.prg 2>/dev/null || { echo "FAIL: -O$lv does not build"; exit 1; }
done
OPT_SIZE=$(wc -c < $BUILD/bench_O2.prg)
NOOPT_SIZE=$(wc -c < $BUILD/bench_O0.prg)
SAVED=$((NOOPT_SIZE - OPT_SIZE))
PCT=$((SAVED * 100 / NOOPT_SIZE))

echo ""
echo "=== Program Size (the library linked) ==="
echo "  -O0: $NOOPT_SIZE bytes"
echo "  -O2: $OPT_SIZE bytes"
echo "  Savings: $SAVED bytes ($PCT%)"
echo ""
echo "=== Assembly Instruction Lines (standalone -S) ==="
echo "  -O0: $(grep -cE '^\s+[a-z]{3}' $BUILD/bench_O0.s45) lines"
echo "  -O2: $(grep -cE '^\s+[a-z]{3}' $BUILD/bench_O2.s45) lines"
echo ""

if command -v $XEMU &>/dev/null; then
    echo "=== Runtime Verification (xemu) ==="
    for lv in 2 0; do
        mem=$BUILD/bench_O$lv.mem
        rm -f $mem
        timeout 30 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
            -dumpmem $mem -prg $BUILD/bench_O$lv.prg >/dev/null 2>&1
        if [ ! -s $mem ]; then
            echo "  -O$lv: FAIL (no memory dump: xemu did not finish)"; fail=1; continue
        fi
        got=$(od -An -tx1 -j $((0xC0C0)) -N 16 $mem | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')
        status=$(od -An -tu2 --endian=little -j $((0xFD)) -N 2 $mem | tr -d ' ')
        # (a program that never ran also leaves 0 at $FD/$FE: crt0's return
        # address from main at $CFF0-$CFFF, or $BFF0-$BFFF, says it did)
        ran=$(od -An -tx1 -j $((0xBFF0)) -N 16 $mem; od -An -tx1 -j $((0xCFF0)) -N 16 $mem)
        ran=$(tr -d ' 0\n' <<< "$ran")
        if [ "$got" = "$EXPECTED" ] && [ "$status" = 0 ] && [ -n "$ran" ]; then
            echo "  -O$lv: PASS ($got)"
        else
            echo "  -O$lv: FAIL (results $got, exit status $status$([ -n "$ran" ] || echo ", never ran"))"; fail=1
        fi
    done
else
    echo "($XEMU not found: the runtime verification skipped)"
fi

echo ""
echo "=== Optimizer Passes Active ==="
echo "  1. Strength Reduction (#131) — MUL→SHL, DIV_U→SHR, MOD_U→AND"
echo "  2. Algebraic Simplification (#132) — x+0, x-x, x|0"
echo "  3. Type Narrowing (#137) — I16→I8 when truncated"
echo "  4. Branch Folding (#134) — constant condition elimination"
echo "  5. CSE + Copy Propagation"
echo "  6. LICM (#130) — loop-invariant hoisting"
echo "  7. COPY Chain Elimination (#136)"
echo "  8. ADDR_ELEM Fusion (#139)"
echo ""
exit $fail
