#!/bin/bash

# run_gte_all.sh — Run all GTE (GCC torture) tests on xemu-xmega65 and report failures
#
# Programs run at full emulation speed (-sleepless) and return to BASIC's READY.
# prompt (xemu -prgexit then exits) both on success and on abort(): crt0 leaves
# the exit status in the ROM's zero page at $FD/$FE ($FFFE after abort, $FFFF
# if __exit was never reached). A test passes when xemu exits at READY. and the
# status is 0 (and the program ran: crt0's return address from main is on the
# stack at $CFF0-$CFFF, which is zero in a program that never started); a hang
# or crash runs into the timeout.
#
# Usage: run_gte_all.sh [-j N] [-l names.txt]   (default: all tests, one job per CPU)

CC="./bin/cc45 -O2"
# LTO=0: compiled with -fno-lto (by default ln45 generates the code again for the program, #1052)
[ "${LTO:-1}" = 0 ] && CC="$CC -fno-lto"
LD="./bin/ln45"
CRT0="lib/build/crt0.o45"
LIB="lib/build/c45.lib"
XEMU="xemu-xmega65"
GTE_DIR="src/test-resources/gte"
BUILD_DIR="build/test/gte"
RUN_TIMEOUT=15
# tests not reasonable on this platform: skipped, with the reason
IGNORE="src/test/known_ignore/gte.txt"
# GTE tests are standard (often C89) C: plain char/int/long are signed and
# functions may be called without a declaration
GTE_CFLAGS="${GTE_CFLAGS--fsigned-default -fimplicit-function-declaration}"
# cc45 defaults to the ZP calling convention (c45.lib); stack-convention runs
# (-fno-zpcall) link the stack runtime and use their own build dir
case " $GTE_CFLAGS " in
    *" -fno-zpcall "*) LIB="lib/build/c45_stack.lib"; BUILD_DIR="build/test/gte_stack" ;;
    *) CRT0="lib/build/crt0_zp.o45" ;;
esac

JOBS=$(nproc 2>/dev/null || echo 4)
LIST=""
while [ $# -gt 0 ]; do
    case "$1" in
        -j) JOBS=$2; shift 2 ;;
        -l) LIST=$2; shift 2 ;;   # only run the test names listed in this file
        *) shift ;;
    esac
done

if ! command -v $XEMU &>/dev/null; then
    echo "xemu-xmega65 not found — skipping GTE tests"
    exit 0
fi

mkdir -p "$BUILD_DIR"

run_one() {
    local f="$1"
    local name; name=$(basename "$f" .c)
    local obj="$BUILD_DIR/$name.o45"
    local prg="$BUILD_DIR/$name.prg"

    # Not reasonable on this platform (known_ignore/gte.txt): skipped with the reason
    local why
    why=$(awk -v n="$name" '$1 == n { $1 = ""; sub(/^ +/, ""); print; exit }' "$IGNORE" 2>/dev/null)
    if [ -n "$why" ]; then
        echo "SKIP: $name ($why)"
        return
    fi

    if ! $CC -c -O2 $GTE_CFLAGS -I"$GTE_DIR" "$f" -o "$obj" > "$BUILD_DIR/$name.compile.log" 2>&1; then
        echo "COMPILE FAIL: $name"; return
    fi
    if ! $LD -basic -o "$prg" "$CRT0" "$obj" "$LIB" > "$BUILD_DIR/$name.link.log" 2>&1; then
        echo "LINK FAIL: $name"; return
    fi
    # SPLIT=1 (#1095): the program built again from one file per function
    # (src/test/split_tu.py) and that one run; one the splitter leaves alone,
    # or whose parts do not build, runs as one file ($BUILD_DIR/split.log)
    if [ "${SPLIT:-0}" = 1 ]; then
        local sd="$BUILD_DIR/$name.split" parts p objs="" err why=""
        rm -rf "$sd"
        if ! parts=$(python3 src/test/split_tu.py --cc "$CC -O2 $GTE_CFLAGS -I$GTE_DIR" "$f" "$sd" 2>"$BUILD_DIR/$name.split.err"); then
            why=$(head -1 "$BUILD_DIR/$name.split.err" | sed 's/^SKIP: //')
        else
            for p in $parts; do
                if ! err=$($CC -c -O2 $GTE_CFLAGS -I"$GTE_DIR" "$p" -o "${p%.c}.o45" 2>&1); then
                    why="part $(basename "$p") does not compile: $(echo "$err" | grep -m1 -i error | cut -c1-160)"; break
                fi
                objs="$objs ${p%.c}.o45"
            done
            if [ -z "$why" ] && ! err=$($LD -basic -o "$sd/$name.prg" "$CRT0" $objs "$LIB" 2>&1); then
                why="the parts do not link: $(echo "$err" | grep -m1 -i error | cut -c1-160)"
            fi
        fi
        if [ -z "$why" ]; then
            prg="$sd/$name.prg"
            echo "SPLIT $name: $(echo $parts | wc -w) parts" >> "$BUILD_DIR/split.log"
        else
            echo "WHOLE $name: $why" >> "$BUILD_DIR/split.log"
        fi
    fi
    local mem="$BUILD_DIR/$name.mem" res status attempt ran
    # A run that times out or leaves no memory dump is retried once: under a
    # fully loaded machine that is the emulator, not the program
    for attempt in 1 2; do
        rm -f "$mem"
        # (its own xemu preferences directory: xemu_pref.sh)
        xemu_pref "$BUILD_DIR/$name.pref"
        XEMU_PREF_DIR="$PWD/$BUILD_DIR/$name.pref" timeout "$RUN_TIMEOUT" $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "$mem" -prg "$prg" </dev/null >/dev/null 2>&1
        res=$?
        status=""
        [ -f "$mem" ] && status=$(od -An -tx1 -j 253 -N 2 "$mem" | tr -d ' \n')
        # (a status of 0 is also what a program that never ran leaves: xemu's RAM
        # is zero at boot; crt0's jsr main leaves its return address at the top
        # of the 16-bit stack, $CFF0-$CFFF ($BFF0-$BFFF for a stack top set there),
        # all zero otherwise)
        ran=1
        [ -f "$mem" ] && [ -z "$(od -An -tx1 -j $((0xBFF0)) -N 16 "$mem" | tr -d ' 0\n')" ] &&
            [ -z "$(od -An -tx1 -j $((0xCFF0)) -N 16 "$mem" | tr -d ' 0\n')" ] && ran=0
        rm -f "$mem"
        if [ $res -ne 124 ] && { [ $res -ne 0 ] || [ ${#status} -eq 4 ]; }; then break; fi
    done
    if [ $res -eq 124 ]; then
        echo "RUN FAIL (hang or crash): $name"
    elif [ $res -ne 0 ]; then
        echo "RUN FAIL (xemu exit $res): $name"
    elif [ "$status" = "0000" ] && [ $ran = 0 ]; then
        echo "RUN FAIL (never ran: exit status 0, \$CFF0-\$CFFF and \$BFF0-\$BFFF clear): $name"
    elif [ "$status" = "0000" ]; then
        echo "PASS: $name"
    elif [ "$status" = "feff" ]; then
        echo "RUN FAIL (abort): $name"
    elif [ "$status" = "ffff" ]; then
        echo "RUN FAIL (no exit status): $name"
    elif [ ${#status} -ne 4 ]; then
        echo "RUN FAIL (no memory dump): $name"
    else
        echo "RUN FAIL (exit status \$${status:2:2}${status:0:2}): $name"
    fi
}
source src/test/xemu_pref.sh
xemu_pref_init "$BUILD_DIR/xemu_pref_farm"
export -f run_one xemu_pref
export XEMU_PREF_FARM
export CC LD CRT0 LIB XEMU GTE_DIR BUILD_DIR RUN_TIMEOUT GTE_CFLAGS IGNORE

if [ -n "$LIST" ]; then
    TEST_FILES=$(grep -v '^\s*\(#\|$\)' "$LIST" | sed "s|^|$GTE_DIR/|; s|$|.c|")
else
    TEST_FILES=$(ls "$GTE_DIR"/*.c)
fi
TOTAL=$(echo "$TEST_FILES" | wc -l)
echo "Running $TOTAL GTE tests ($JOBS parallel)..."

RESULTS="$BUILD_DIR/results.txt"
[ "${SPLIT:-0}" = 1 ] && : > "$BUILD_DIR/split.log"
echo "$TEST_FILES" | xargs -P "$JOBS" -I{} bash -c 'run_one "$@"' _ {} | sort -t: -k2 > "$RESULTS"
grep -v "^PASS" "$RESULTS"

passed=$(grep -c "^PASS" "$RESULTS")
skipped=$(grep -c "^SKIP" "$RESULTS")
failed_compile=$(grep -c "^COMPILE FAIL" "$RESULTS")
failed_link=$(grep -c "^LINK FAIL" "$RESULTS")
failed_run=$(grep -c "^RUN FAIL" "$RESULTS")

echo ""
echo "Summary:"
echo "Total: $TOTAL"
echo "Passed: $passed"
echo "Skipped: $skipped"
echo "Failed Compile: $failed_compile"
echo "Failed Link: $failed_link"
echo "Failed Run: $failed_run"
if [ "${SPLIT:-0}" = 1 ]; then
    echo "SPLIT=1: $(grep -c '^SPLIT' "$BUILD_DIR/split.log") run from one file per function," \
         "$(grep -c '^WHOLE' "$BUILD_DIR/split.log") as one file ($BUILD_DIR/split.log):"
    grep '^WHOLE' "$BUILD_DIR/split.log" | sed 's/^WHOLE [^:]*: //' | sed 's/[0-9][0-9]*/N/g' | cut -c1-70 |
        sort | uniq -c | sort -rn | head -12
fi

if [ $((failed_compile + failed_link + failed_run)) -gt 0 ]; then
    exit 1
fi
exit 0
