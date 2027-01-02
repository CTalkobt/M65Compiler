#!/bin/bash

# Test script for xemu-xmega65 validation with ca45 and cc45
# Alternative to mmemu-cli with better MEGA65 hardware emulation

CC="./bin/cc45 -O2"
# LTO=0: every C file compiled with -fno-lto (by default the code is
# generated again by ln45 for the program linked, #1052); both must pass
[ "${LTO:-1}" = 0 ] && CC="$CC -fno-lto"
AS="./bin/ca45"
LD="./bin/ln45"
CRT0="lib/build/crt0.o45"
STDLIB="lib/build/c45.lib"            # ZP calling convention (cc45 default)
STDLIB_STACK="lib/build/c45_stack.lib" # -fno-zpcall
XEMU="xemu-xmega65"
mkdir -p build/test

# XEMU_CASE_LIST=FILE (src/test/hw/run_xemu_hw.sh, #782): the cases listed,
# not run: each xemu_case's arguments (X), compile_link_test's (C; it still
# builds) and run_xemu_test's (R), one per line, fields split by \x1f; xemu
# itself not run (the special-purpose sections' checks then fail: ignored)
case_list() { local t="$1"; shift; { printf '%s' "$t"; printf '\x1f%s' "$@"; printf '\n'; } >> "$XEMU_CASE_LIST"; }
if [ -n "${XEMU_CASE_LIST:-}" ]; then
    : > "$XEMU_CASE_LIST"
    XEMU=true
fi

# ── xemu-xmega65 availability check ──────────────────────────────────────
if ! command -v "$XEMU" &>/dev/null; then
    echo ""
    echo "╔══════════════════════════════════════════════════════════════╗"
    echo "║  WARNING: xemu-xmega65 is not installed or not on PATH      ║"
    echo "║                                                             ║"
    echo "║  Xemu-based execution tests CANNOT run without it.          ║"
    echo "║  These tests verify runtime correctness of generated code.  ║"
    echo "║                                                             ║"
    echo "║  Install from: https://github.com/lgblgblgb/xemu            ║"
    echo "╚══════════════════════════════════════════════════════════════╝"
    echo ""
    exit 1
fi

failed=0
passed=0

# Helper: Run PRG with xemu and check memory via binary dump
# Usage: run_xemu_test "name" "prg_file" "memory_addr_hex" "num_bytes" "expected_hex" [xemu args...]
#   memory_addr_hex: e.g. "4000" (without 0x prefix)
#   expected_hex: space-separated hex bytes e.g. "01 02 03 04 AA"
# The runs are parallel: xemu starts in the background (up to XEMU_JOBS at
# once, default one per core but one) on a copy of the program, and the
# results are checked in launch order as the oldest runs finish (the rest
# by xemu_drain at the end). XEMU_SYNC=1 runs and checks one at once, on
# the files themselves (a test that looks at what the program wrote to its
# disk or SD card image afterwards).
XEMU_JOBS=${XEMU_JOBS:-$(( $(nproc 2>/dev/null || echo 2) > 1 ? $(nproc 2>/dev/null || echo 2) - 1 : 1 ))}
XJ_DIR=build/test/xemu_jobs
rm -rf "$XJ_DIR"
mkdir -p "$XJ_DIR"
# (each run's own xemu preferences directory: src/test/xemu_pref.sh)
source src/test/xemu_pref.sh
xemu_pref_init build/test/xemu_pref_farm
xj_pids=(); xj_names=(); xj_args=(); xj_seq=0

# the result of a run: its exit code and memory dump against what is expected
xemu_check() {
    local name="$1" dump_file="$2" mem_addr="$3" num_bytes="$4" expected="$5" exit_code="$6"
    local actual expected_upper
    # xemu exits at READY.: a timeout (124) is a program that never got back
    # to BASIC (a hang or a crash on its way out), a failure even when its
    # results were written -- unless the test is one that stays in its own
    # loop by design (XEMU_TIMEOUT_OK, names)
    if [ $exit_code -eq 124 ] && [[ " $XEMU_TIMEOUT_OK " != *" $name "* ]]; then
        echo "FAIL: $name (timed out: never returned to READY.)"
        failed=$((failed + 1))
        return 1
    fi
    if [ $exit_code -ne 0 ] && [ $exit_code -ne 124 ]; then
        echo "FAIL: $name (xemu exit code $exit_code)"
        failed=$((failed + 1))
        return 1
    fi

    if [ ! -f "$dump_file" ]; then
        echo "FAIL: $name (no memory dump generated)"
        failed=$((failed + 1))
        return 1
    fi

    # Extract bytes from raw binary dump using xxd
    local addr_dec=$((16#$mem_addr))
    actual=$(xxd -s $addr_dec -l $num_bytes -p -c 256 "$dump_file" 2>/dev/null | \
             sed 's/\(..\)/\1 /g' | sed 's/ $//' | tr '[:lower:]' '[:upper:]')

    if [ -z "$actual" ]; then
        echo "FAIL: $name (could not read memory at \$$mem_addr)"
        failed=$((failed + 1))
        return 1
    fi

    expected_upper=$(echo "$expected" | tr '[:lower:]' '[:upper:]')

    # an exit status of 0 is also what a program that never ran leaves (xemu's
    # RAM is zero at boot): crt0's jsr main leaves its return address at the
    # top of the 16-bit stack, $CFF0-$CFFF ($BFF0-$BFFF for a stack top set
    # there), which is all zero otherwise
    if [ "$expected_upper" = "00 00" ] && { [ $addr_dec -eq 253 ]; } &&
       [ -z "$(xxd -s $((16#BFF0)) -l 16 -p "$dump_file" | tr -d '0\n')" ] &&
       [ -z "$(xxd -s $((16#CFF0)) -l 16 -p "$dump_file" | tr -d '0\n')" ]; then
        echo "FAIL: $name (exit status 0 but the program never ran: \$CFF0-\$CFFF and \$BFF0-\$BFFF clear)"
        failed=$((failed + 1))
        return 1
    fi

    if [ "$actual" = "$expected_upper" ]; then
        echo "SUCCESS: $name"
        passed=$((passed + 1))
        return 0
    else
        echo "FAIL: $name"
        echo "  Expected at \$$mem_addr: $expected_upper"
        echo "  Actual:                $actual"
        failed=$((failed + 1))
        return 1
    fi
}

# the oldest run waited for and checked
xemu_reap() {
    # (all local: a caller's own name / expected must not change -- bash
    # variables are dynamically scoped, and run_xemu_test drains first)
    local rc a name dump addr n expected failmsg
    wait "${xj_pids[0]}" 2>/dev/null
    a="${xj_args[0]}"
    IFS=$'\x1f' read -r name dump addr n expected failmsg <<< "$a"
    local jd="$XJ_DIR/${xj_names[0]}"
    rc=$(cat "$jd/xemu_rc" 2>/dev/null || echo 1)
    # (an xemu_case job: its compile result too)
    if [ -f "$jd/compile_rc" ]; then
        if [ "$(cat "$jd/compile_rc")" != 0 ]; then
            echo "$failmsg"
            failed=$((failed + 1))
            xj_pids=("${xj_pids[@]:1}"); xj_names=("${xj_names[@]:1}"); xj_args=("${xj_args[@]:1}")
            return
        fi
    fi
    xemu_check "$name" "$dump" "$addr" "$n" "$expected" $rc
    xj_pids=("${xj_pids[@]:1}"); xj_names=("${xj_names[@]:1}"); xj_args=("${xj_args[@]:1}")
}

# every run still going waited for and checked
xemu_drain() {
    while [ ${#xj_pids[@]} -gt 0 ]; do xemu_reap; done
}

# the finished runs at the head of the queue checked (in launch order);
# while XEMU_JOBS are still going, wait for any one of them to end (not the
# oldest: a run that takes its whole timeout would hold the others back)
xemu_pool() {
    local running i
    while :; do
        while [ ${#xj_pids[@]} -gt 0 ] && [ -f "$XJ_DIR/${xj_names[0]}/done" ]; do xemu_reap; done
        running=0
        for ((i = 0; i < ${#xj_names[@]}; i++)); do
            [ -f "$XJ_DIR/${xj_names[$i]}/done" ] || running=$((running + 1))
        done
        [ "$running" -lt "$XEMU_JOBS" ] && return
        wait -n 2>/dev/null || true
    done
}

run_xemu_test() {
    if [ -n "${XEMU_CASE_LIST:-}" ]; then case_list R "$@"; return 0; fi
    local name="$1"
    local prg_file="$2"
    local mem_addr="$3"
    local num_bytes="$4"
    local expected="$5"
    shift 5   # any further arguments go to xemu (e.g. -prgtest "RUN : A")

    local dump_file="build/test/${name}_memdump.bin"
    rm -f "$dump_file"
    if [ "${XEMU_SYNC:-0}" = 1 ]; then
        xemu_drain
        flock "$XJ_DIR/../xemu_disk.lock" timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit "$@" -dumpmem "$dump_file" -prg "$prg_file" </dev/null >/dev/null 2>&1
        xemu_check "$name" "$dump_file" "$mem_addr" "$num_bytes" "$expected" $?
        return
    fi
    # (copies of the program and of a disk in drive 8: the script may build
    # the next ones at their paths while this run goes on)
    xj_seq=$((xj_seq + 1))
    local jd="$XJ_DIR/$xj_seq"
    mkdir -p "$jd"
    cp "$prg_file" "$jd/prog.prg" 2>/dev/null
    local args=() a prev=""
    for a in "$@"; do
        if [ "$prev" = "-8" ]; then cp "$a" "$jd/drive8.d81" 2>/dev/null; a="$PWD/$jd/drive8.d81"; fi
        args+=("$a"); prev="$a"
    done
    # -prgmode 65 forces MEGA65 mode without dialog; -prgexit runs the
    # program and exits at the next READY prompt
    # a run with a disk waits for any other's to end (xemu instances using
    # disks at once interfere: a file test reads what it did not write)
    # (flock only for a disk: a lock on one file -- even /dev/null -- would
    # make every run wait for the others)
    local lock=""
    case " $* " in *" -8 "*|*" -sdimg "*) lock="$XJ_DIR/../xemu_disk.lock" ;; esac
    (
        xemu_pref "$jd/pref"
        XEMU_PREF_DIR="$PWD/$jd/pref" ${lock:+flock "$lock"} timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit "${args[@]}" -dumpmem "$dump_file" -prg "$jd/prog.prg" </dev/null >/dev/null 2>&1
        echo $? > "$jd/xemu_rc"
        touch "$jd/done"
    ) &
    xj_pids+=($!)
    xj_names+=("$xj_seq")
    xj_args+=("$name"$'\x1f'"$dump_file"$'\x1f'"$mem_addr"$'\x1f'"$num_bytes"$'\x1f'"$expected")
    xemu_pool
    return 0
}

# Helper: compile, link and run a test as one background job (the common
# block: compile_link_test, then run_xemu_test, else a FAIL line)
# Usage: xemu_case "fail message" <compile_link_test args...> -- <run_xemu_test args...>
xemu_case() {
    if [ -n "${XEMU_CASE_LIST:-}" ]; then case_list X "$@"; return 0; fi
    local failmsg="$1"; shift
    local cargs=() rargs=()
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do cargs+=("$1"); shift; done
    shift
    rargs=("$@")
    local name="${rargs[0]}" prg="${rargs[1]}" mem_addr="${rargs[2]}" num_bytes="${rargs[3]}" expected="${rargs[4]}"
    local xargs_=("${rargs[@]:5}")
    local dump_file="build/test/${name}_memdump.bin"
    xj_seq=$((xj_seq + 1))
    local jd="$XJ_DIR/$xj_seq"
    rm -f "$dump_file"
    mkdir -p "$jd"
    local lock=""
    case " ${xargs_[*]} " in *" -8 "*|*" -sdimg "*) lock="$XJ_DIR/../xemu_disk.lock" ;; esac
    (
        compile_link_test "${cargs[@]}" || { echo 1 > "$jd/compile_rc"; touch "$jd/done"; exit 0; }
        echo 0 > "$jd/compile_rc"
        # (copies of the program and a disk in drive 8, as run_xemu_test's)
        cp "$prg" "$jd/prog.prg"
        local a prev="" runargs=()
        for a in "${xargs_[@]}"; do
            if [ "$prev" = "-8" ]; then cp "$a" "$jd/drive8.d81"; a="$PWD/$jd/drive8.d81"; fi
            runargs+=("$a"); prev="$a"
        done
        xemu_pref "$jd/pref"
        XEMU_PREF_DIR="$PWD/$jd/pref" ${lock:+flock "$lock"} timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit "${runargs[@]}" -dumpmem "$dump_file" -prg "$jd/prog.prg" </dev/null >/dev/null 2>&1
        echo $? > "$jd/xemu_rc"
        touch "$jd/done"
    ) &
    xj_pids+=($!)
    xj_names+=("$xj_seq")
    xj_args+=("$name"$'\x1f'"$dump_file"$'\x1f'"$mem_addr"$'\x1f'"$num_bytes"$'\x1f'"$expected"$'\x1f'"$failmsg")
    xemu_pool
    return 0
}

# SPLIT=1 (#1095): each C file of a test built by compile_link_test is
# split one function per file (src/test/split_tu.py) and the parts linked,
# so the link-time passes that act across files run on the suite (with LTO;
# LTO=0 SPLIT=1 the same parts without it); the results must be the one-file
# build's. A file the splitter leaves alone, or whose parts do not build, is
# built as one file: build/test/split.log says which and why (summed up at
# the end).
SPLIT_LOG=build/test/split.log
[ "${SPLIT:-0}" = 1 ] && : > "$SPLIT_LOG"
split_link_test() {   # compile_link_test's arguments; 0: the program built from the parts
    local src="$1" prg_out="$2" flags="${3:-}" extra="${4:-}"
    local name; name=$(basename "${prg_out%.prg}")
    local dir="${prg_out%.prg}_split" objs="" s p parts n=0 err
    rm -rf "$dir"; mkdir -p "$dir"
    for s in "$src" $extra; do
        if [[ "$s" != *.c ]]; then
            local b; b=$(basename "${s%.s45}")
            $AS -c "$s" -o "$dir/$b.o45" >/dev/null 2>&1 || { echo "WHOLE $name: $s does not assemble" >> "$SPLIT_LOG"; return 1; }
            objs="$objs $dir/$b.o45"; continue
        fi
        if ! parts=$(python3 src/test/split_tu.py --cc "$CC $flags" "$s" "$dir/$(basename "${s%.c}")" 2>"$dir/split.err"); then
            echo "WHOLE $name: $(basename "$s"): $(head -1 "$dir/split.err" | sed 's/^SKIP: //')" >> "$SPLIT_LOG"
            return 1
        fi
        for p in $parts; do
            if ! err=$($CC -c $flags "$p" -o "${p%.c}.o45" 2>&1); then
                echo "WHOLE $name: part $(basename "$p") does not compile: $(echo "$err" | grep -m1 -i error | cut -c1-160)" >> "$SPLIT_LOG"
                return 1
            fi
            objs="$objs ${p%.c}.o45"; n=$((n + 1))
        done
    done
    local lib=$STDLIB
    [[ "$flags" == *"-fno-zpcall"* ]] && lib=$STDLIB_STACK
    if ! err=$($LD -basic -o "$prg_out" $CRT0 $objs $lib 2>&1); then
        echo "WHOLE $name: the parts do not link: $(echo "$err" | grep -m1 -i error | cut -c1-160)" >> "$SPLIT_LOG"
        return 1
    fi
    echo "SPLIT $name: $n parts" >> "$SPLIT_LOG"
    return 0
}

# Helper: compile and link test
compile_link_test() {
    [ -n "${XEMU_CASE_LIST:-}" ] && case_list C "$@"
    [ "${SPLIT:-0}" = 1 ] && split_link_test "$@" && return 0
    local src="$1"
    local prg_out="$2"
    local flags="${3:-}"
    local extra="${4:-}"     # more objects to link (.s45 sources assembled, .c compiled)
    local o_file="${prg_out%.prg}.o45"

    $CC -c $flags "$src" -o "$o_file" 2>/dev/null
    if [ $? -ne 0 ]; then return 1; fi

    local extra_o=""
    for s in $extra; do
        local b; b=$(basename "$s"); b="${b%.s45}"; b="${b%.c}"
        local eo="${prg_out%.prg}_$b.o45"
        if [[ "$s" == *.c ]]; then
            $CC -c $flags "$s" -o "$eo" 2>/dev/null || return 1
        else
            $AS -c "$s" -o "$eo" >/dev/null 2>&1 || return 1
        fi
        extra_o="$extra_o $eo"
    done

    if [[ "$flags" == *"-fno-zpcall"* ]]; then
        $LD -basic -o "$prg_out" $CRT0 "$o_file" $extra_o $STDLIB_STACK 2>/dev/null
    else
        $LD -basic -o "$prg_out" $CRT0 "$o_file" $extra_o $STDLIB 2>/dev/null
    fi
    if [ $? -ne 0 ]; then return 2; fi

    return 0
}

# dbg45's tests (see "Test: dbg45" below), in the background from the start
DBG_DIR=build/test/dbg45_bg
rm -rf "$DBG_DIR"; mkdir -p "$DBG_DIR"
[ -n "${XEMU_CASE_LIST:-}" ] || (
    xemu_pref "$DBG_DIR/pref"
    export XEMU_PREF_DIR="$PWD/$DBG_DIR/pref"
    for dbmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r dbname dbflags <<< "$dbmode"
        bash src/test/test_dbg45.sh $dbflags > "$DBG_DIR/$dbname.log" 2>&1
        echo $? > "$DBG_DIR/$dbname.rc"
    done
) &
DBG_PID=$!

echo "Testing with xemu-xmega65 (MEGA65 Hardware Emulator)"
echo "======================================================"
echo ""

# Test 1: test_short.c (short type, arithmetic, function params/returns)
echo "Testing test_short.c (short type)..."
xemu_case "FAIL: test_short.c (compilation/linking failed)" "src/test-resources/test_short.c" "build/test/test_short_xemu.prg" -- "test_short" "build/test/test_short_xemu.prg" "C010" 7 "1E 05 02 0C 0A 14 AA"

# Test 2: test_struct_return.c (struct return by value)
echo "Testing test_struct_return.c (struct return)..."
xemu_case "FAIL: test_struct_return.c (compilation/linking failed)" "src/test-resources/test_struct_return.c" "build/test/test_struct_return_xemu.prg" -- "test_struct_return" "build/test/test_struct_return_xemu.prg" "C010" 7 "01 02 03 04 0A 14 AA"

# Test 3: test_array_init.c (global array initializers)
# NOTE: may fail until #262 (initialized globals in BSS) is fixed
echo "Testing test_array_init.c (array initialization)..."
xemu_case "FAIL: test_array_init.c (compilation/linking failed)" "src/test-resources/test_array_init.c" "build/test/test_array_init_xemu.prg" -- "test_array_init" "build/test/test_array_init_xemu.prg" "C010" 11 "10 40 64 2C 0B 16 00 00 00 00 AA"

# Test 4: test_compound_literal.c (struct/scalar compound literals)
echo "Testing test_compound_literal.c (compound literals)..."
xemu_case "FAIL: test_compound_literal.c (compilation/linking failed)" "src/test-resources/test_compound_literal.c" "build/test/test_compound_literal_xemu.prg" -- "test_compound_literal" "build/test/test_compound_literal_xemu.prg" "C010" 8 "1E 2A 07 2C 01 14 00 AA"

# Test 5: test_long_mmemu.c (32-bit long type)
# NOTE: may fail until #262 (initialized globals in BSS) is fixed
echo "Testing test_long_mmemu.c (long type)..."
xemu_case "FAIL: test_long_mmemu.c (compilation/linking failed)" "src/test-resources/test_long_mmemu.c" "build/test/test_long_mmemu_xemu.prg" -- "test_long_mmemu" "build/test/test_long_mmemu_xemu.prg" "C010" 12 "04 C0 01 A0 2A A0 00 E0 93 04 00 AA"

# Test 6: test_alloca_xemu.c (stack-based dynamic allocation)
echo "Testing test_alloca_xemu.c (alloca)..."
xemu_case "FAIL: test_alloca_xemu.c (compilation/linking failed)" "src/test-resources/test_alloca_xemu.c" "build/test/test_alloca_xemu.prg" -- "test_alloca" "build/test/test_alloca_xemu.prg" "C000" 4 "01 02 03 AA"

# Test 7: test_mem_ops_xemu.c (stdlib memset/memcpy/memcmp/memmove)
echo "Testing test_mem_ops_xemu.c (memory operations)..."
xemu_case "FAIL: test_mem_ops_xemu.c (compilation/linking failed)" "src/test-resources/test_mem_ops_xemu.c" "build/test/test_mem_ops_xemu.prg" -- "test_mem_ops" "build/test/test_mem_ops_xemu.prg" "C000" 11 "01 02 03 04 05 06 07 08 09 0A AA"

# Test 8: test_string_xemu.c (string.h functions)
echo "Testing test_string_xemu.c (string operations)..."
xemu_case "FAIL: test_string_xemu.c (compilation/linking failed)" "src/test-resources/test_string_xemu.c" "build/test/test_string_xemu.prg" -- "test_string" "build/test/test_string_xemu.prg" "C020" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"

# Test 9: test_ctype_xemu.c (ctype.h functions)
echo "Testing test_ctype_xemu.c (character classification)..."
xemu_case "FAIL: test_ctype_xemu.c (compilation/linking failed)" "src/test-resources/test_ctype_xemu.c" "build/test/test_ctype_xemu.prg" -- "test_ctype" "build/test/test_ctype_xemu.prg" "C030" 9 "01 02 03 04 05 06 07 08 AA"

# Test 10: test_stdlib_xemu.c (stdlib.h functions)
echo "Testing test_stdlib_xemu.c (stdlib functions)..."
xemu_case "FAIL: test_stdlib_xemu.c (compilation/linking failed)" "src/test-resources/test_stdlib_xemu.c" "build/test/test_stdlib_xemu.prg" -- "test_stdlib" "build/test/test_stdlib_xemu.prg" "C040" 6 "01 02 03 04 05 AA"

# Test 11: test_math_xemu.c (integer math + hardware divider)
echo "Testing test_math_xemu.c (integer math)..."
xemu_case "FAIL: test_math_xemu.c (compilation/linking failed)" "src/test-resources/test_math_xemu.c" "build/test/test_math_xemu.prg" -- "test_math" "build/test/test_math_xemu.prg" "C070" 8 "01 02 03 04 05 06 07 AA"

# Test 12: test_misc_xemu.c (setjmp, time, errno)
echo "Testing test_misc_xemu.c (setjmp/time/errno)..."
xemu_case "FAIL: test_misc_xemu.c (compilation/linking failed)" "src/test-resources/test_misc_xemu.c" "build/test/test_misc_xemu.prg" -- "test_misc" "build/test/test_misc_xemu.prg" "C080" 7 "01 02 03 04 05 06 AA"

# Test 13: test_stdio_xemu.c (sprintf, snprintf)
# NOTE: sprintf hangs with -fno-staticalloc (stack overflow from vsprintf frame nesting).
# This test is expected to FAIL until SAC calling convention thunks are implemented.
echo "Testing test_stdio_xemu.c (formatted I/O)..."
xemu_case "FAIL: test_stdio_xemu.c (compilation/linking failed)" "src/test-resources/test_stdio_xemu.c" "build/test/test_stdio_xemu.prg" -- "test_stdio" "build/test/test_stdio_xemu.prg" "C090" 9 "01 02 03 04 05 06 07 08 AA"

# Test 14: test_float_xemu.c (float arithmetic)
echo "Testing test_float_xemu.c (float arithmetic)..."
xemu_case "FAIL: test_float_xemu.c (compilation/linking failed)" "src/test-resources/test_float_xemu.c" "build/test/test_float_xemu.prg" -- "test_float" "build/test/test_float_xemu.prg" "C090" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_float_xemu.c -ffast-float (compilation/linking failed)" "src/test-resources/test_float_xemu.c" "build/test/test_float_fastf_xemu.prg" "-ffast-float" -- "test_float_fastf" "build/test/test_float_fastf_xemu.prg" "C090" 10 "01 02 03 04 05 06 07 08 09 AA"

# Test: floating constants without digits before or after the point (.5, 1.)
for fqmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fqname fqflags <<< "$fqmode"
    echo "Testing test_float_literal_xemu.c ($fqname)..."
    xemu_case "FAIL: test_float_literal_xemu.c $fqname (compilation/linking failed)" "src/test-resources/test_float_literal_xemu.c" "build/test/test_float_literal_${fqname}_xemu.prg" "$fqflags" -- "test_float_literal_$fqname" "build/test/test_float_literal_${fqname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the RAM float routines (-ffast-float, float_fast.s45) bit for bit:
# + - * / and comparisons, rounding, saturation; both conventions
for ffmode in "zp|-ffast-float" "stack|-ffast-float -fno-zpcall"; do
    IFS='|' read -r ffname ffflags <<< "$ffmode"
    echo "Testing test_float_fast_xemu.c ($ffname)..."
    xemu_case "FAIL: test_float_fast_xemu.c $ffname (compilation/linking failed)" "src/test-resources/test_float_fast_xemu.c" "build/test/test_float_fast_${ffname}_xemu.prg" "$ffflags" -- "test_float_fast_$ffname" "build/test/test_float_fast_${ffname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: signed comparisons where the operands have different signs
echo "Testing test_signed_compare_xemu.c (signed compare)..."
xemu_case "FAIL: test_signed_compare_xemu.c (compilation/linking failed)" "src/test-resources/test_signed_compare_xemu.c" "build/test/test_signed_compare_xemu.prg" -- "test_signed_compare" "build/test/test_signed_compare_xemu.prg" "C0C0" 10 "01 00 01 00 01 01 01 00 00 AA"

# Test: library functions returning negative values
echo "Testing test_stdlib_signed_xemu.c (atoi/min/max/div)..."
xemu_case "FAIL: test_stdlib_signed_xemu.c (compilation/linking failed)" "src/test-resources/test_stdlib_signed_xemu.c" "build/test/test_stdlib_signed_xemu.prg" -- "test_stdlib_signed" "build/test/test_stdlib_signed_xemu.prg" "C0C0" 11 "85 FF F4 FF 05 00 FD FF FF FF AA"

# Test: struct copies (assignment / initialisation) of sizes other than 1, 2, 4
echo "Testing test_struct_copy_xemu.c (struct copy)..."
xemu_case "FAIL: test_struct_copy_xemu.c (compilation/linking failed)" "src/test-resources/test_struct_copy_xemu.c" "build/test/test_struct_copy_xemu.prg" -- "test_struct_copy" "build/test/test_struct_copy_xemu.prg" "C0C0" 10 "07 08 09 0A 03 03 07 0A 08 AA"

# Test: a declarator's name in parentheses, void (f)(int), past a macro f (#376)
# Test: a signed operand with a narrower unsigned one stays signed (#377)
for pdmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r pdname pdflags <<< "$pdmode"
    echo "Testing test_paren_declarator_xemu.c ($pdname)..."
    xemu_case "FAIL: test_paren_declarator_xemu.c $pdname (compilation/linking failed)" "src/test-resources/test_paren_declarator_xemu.c" "build/test/test_paren_declarator_${pdname}_xemu.prg" "$pdflags" -- "test_paren_declarator_$pdname" "build/test/test_paren_declarator_${pdname}_xemu.prg" "C0C0" 8 "01 03 02 05 07 09 0B AA"
    echo "Testing test_signed_mixed_xemu.c ($pdname)..."
    xemu_case "FAIL: test_signed_mixed_xemu.c $pdname (compilation/linking failed)" "src/test-resources/test_signed_mixed_xemu.c" "build/test/test_signed_mixed_${pdname}_xemu.prg" "$pdflags" -- "test_signed_mixed_$pdname" "build/test/test_signed_mixed_${pdname}_xemu.prg" "C0C0" 14 "F0 FF 70 FE FF FC FF F0 FF 01 01 3D FF AA"
done

# Test: members of a struct at a cast constant address, (*(struct s *)ADDR).m (#378)
echo "Testing test_struct_at_addr_xemu.c (struct at a constant address)..."
xemu_case "FAIL: test_struct_at_addr_xemu.c (compilation/linking failed)" "src/test-resources/test_struct_at_addr_xemu.c" "build/test/test_struct_at_addr_xemu.prg" -- "test_struct_at_addr" "build/test/test_struct_at_addr_xemu.prg" "C0C0" 11 "65 01 78 56 34 12 66 03 65 01 AA"

# Test: struct results via the hidden result pointer, struct arguments by copy
echo "Testing test_sret_xemu.c (struct results/arguments)..."
xemu_case "FAIL: test_sret_xemu.c (compilation/linking failed)" "src/test-resources/test_sret_xemu.c" "build/test/test_sret_xemu.prg" -- "test_sret" "build/test/test_sret_xemu.prg" "C0C0" 22 "44 11 88 55 07 08 09 07 08 09 0A 14 0B 0D 0F 02 06 05 07 06 07 AA"

# Test: float arguments/results, negative values, ROM math functions
echo "Testing test_licm_rotate_xemu.c (a value hoisted out of a rotated loop, live across its calls; #464)..."
# Test: copies sharing a location, and post-increments sunk (#1353)
for comode in "zp|" "stack|-fno-zpcall" "off|-fno-sink-increments"; do
    IFS='|' read -r coname coflags <<< "$comode"
    echo "Testing test_coalesce_xemu.c ($coname)..."
    xemu_case "FAIL: test_coalesce_xemu.c $coname (compilation/linking failed)" "src/test-resources/test_coalesce_xemu.c" "build/test/test_coalesce_${coname}_xemu.prg" "$coflags" -- "test_coalesce_$coname" "build/test/test_coalesce_${coname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: nested member offsets from a parameter (#1371)
for mcmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r mhname mhflags <<< "$mcmode"
    echo "Testing test_member_chain_xemu.c ($mhname)..."
    xemu_case "FAIL: test_member_chain_xemu.c $mhname (compilation/linking failed)" "src/test-resources/test_member_chain_xemu.c" "build/test/test_member_chain_${mhname}_xemu.prg" "$mhflags" -- "test_member_chain_$mhname" "build/test/test_member_chain_${mhname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: multiplies by constants and variables (#1368)
for mrmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r mrname mrflags <<< "$mrmode"
    echo "Testing test_mulrounds_xemu.c ($mrname)..."
    xemu_case "FAIL: test_mulrounds_xemu.c $mrname (compilation/linking failed)" "src/test-resources/test_mulrounds_xemu.c" "build/test/test_mulrounds_${mrname}_xemu.prg" "$mrflags" -- "test_mulrounds_$mrname" "build/test/test_mulrounds_${mrname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: the heap's end and malloc's split (C64: over BASIC's ROM; $02 written, #1393)
for hemode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r hename heflags <<< "$hemode"
    echo "Testing test_heap_end_xemu.c ($hename)..."
    xemu_case "FAIL: test_heap_end_xemu.c $hename (compilation/linking failed)" "src/test-resources/test_heap_end_xemu.c" "build/test/test_heap_end_${hename}_xemu.prg" "$heflags" -- "test_heap_end_$hename" "build/test/test_heap_end_${hename}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: 16-bit division with both operands below 256 (C64 byte path, #1390)
echo "Testing test_udiv8_xemu.c..."
xemu_case "FAIL: test_udiv8_xemu.c (compilation/linking failed)" "src/test-resources/test_udiv8_xemu.c" "build/test/test_udiv8_xemu.prg" "" -- "test_udiv8" "build/test/test_udiv8_xemu.prg" "C0C0" 5 "01 01 01 01 AA"

# Test: 32-bit division by a byte or a word, 32-bit multiplies (the C64's fast paths, #1398)
for dsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dsname dsflags <<< "$dsmode"
    echo "Testing test_div32_small_xemu.c ($dsname)..."
    xemu_case "FAIL: test_div32_small_xemu.c $dsname (compilation/linking failed)" "src/test-resources/test_div32_small_xemu.c" "build/test/test_div32_small_${dsname}_xemu.prg" "$dsflags" -- "test_div32_small_$dsname" "build/test/test_div32_small_${dsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a loop's transfer sunk, dead transfers, a commuted memory operand (#1398)
for lsmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r lsname lsflags <<< "$lsmode"
    echo "Testing test_loop_sink_xemu.c ($lsname)..."
    xemu_case "FAIL: test_loop_sink_xemu.c $lsname (compilation/linking failed)" "src/test-resources/test_loop_sink_xemu.c" "build/test/test_loop_sink_${lsname}_xemu.prg" "$lsflags" -- "test_loop_sink_$lsname" "build/test/test_loop_sink_${lsname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: crc16's shift-XOR and byte-into-high-byte in place; bit branches (#1396)
for c6mode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r c6name c6flags <<< "$c6mode"
    echo "Testing test_crc16_fuse_xemu.c ($c6name)..."
    xemu_case "FAIL: test_crc16_fuse_xemu.c $c6name (compilation/linking failed)" "src/test-resources/test_crc16_fuse_xemu.c" "build/test/test_crc16_fuse_${c6name}_xemu.prg" "$c6flags" -- "test_crc16_fuse_$c6name" "build/test/test_crc16_fuse_${c6name}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a sign test as the shift's carry; dead stores to locals (#1388, #1390)
for ssmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r ssname ssflags <<< "$ssmode"
    echo "Testing test_sign_shift_xemu.c ($ssname)..."
    xemu_case "FAIL: test_sign_shift_xemu.c $ssname (compilation/linking failed)" "src/test-resources/test_sign_shift_xemu.c" "build/test/test_sign_shift_${ssname}_xemu.prg" "$ssflags" -- "test_sign_shift_$ssname" "build/test/test_sign_shift_${ssname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: x = (x << 1) ^ K a byte at a time (#1383)
for sxmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r sxname sxflags <<< "$sxmode"
    echo "Testing test_shl_xor_xemu.c ($sxname)..."
    xemu_case "FAIL: test_shl_xor_xemu.c $sxname (compilation/linking failed)" "src/test-resources/test_shl_xor_xemu.c" "build/test/test_shl_xor_${sxname}_xemu.prg" "$sxflags" -- "test_shl_xor_$sxname" "build/test/test_shl_xor_${sxname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a struct with run-time member sizes in an inlined function (#1359)
for vsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vsname vsflags <<< "$vsmode"
    echo "Testing test_vla_struct_inline_xemu.c ($vsname)..."
    xemu_case "FAIL: test_vla_struct_inline_xemu.c $vsname (compilation/linking failed)" "src/test-resources/test_vla_struct_inline_xemu.c" "build/test/test_vla_struct_inline_${vsname}_xemu.prg" "$vsflags" -- "test_vla_struct_inline_$vsname" "build/test/test_vla_struct_inline_${vsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

xemu_case "FAIL: test_licm_rotate_xemu.c (compilation/linking failed)" "src/test-resources/test_licm_rotate_xemu.c" "build/test/test_licm_rotate_xemu.prg" -- "test_licm_rotate" "build/test/test_licm_rotate_xemu.prg" "C0C0" 4 "01 02 03 AA"
xemu_case "FAIL: test_licm_rotate_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_licm_rotate_xemu.c" "build/test/test_licm_rotate_stack_xemu.prg" "-fno-zpcall" -- "test_licm_rotate_stack" "build/test/test_licm_rotate_stack_xemu.prg" "C0C0" 4 "01 02 03 AA"
xemu_case "FAIL: test_licm_rotate_xemu.c -frotate-loops (compilation/linking failed)" "src/test-resources/test_licm_rotate_xemu.c" "build/test/test_licm_rotate_rot_xemu.prg" "-frotate-loops" -- "test_licm_rotate_rot" "build/test/test_licm_rotate_rot_xemu.prg" "C0C0" 4 "01 02 03 AA"
xemu_case "FAIL: test_licm_rotate_xemu.c -frotate-loops -fno-zpcall (compilation/linking failed)" "src/test-resources/test_licm_rotate_xemu.c" "build/test/test_licm_rotate_rotstack_xemu.prg" "-frotate-loops -fno-zpcall" -- "test_licm_rotate_rotstack" "build/test/test_licm_rotate_rotstack_xemu.prg" "C0C0" 4 "01 02 03 AA"
echo "Testing test_float_cmpbool_xemu.c (a float comparison's value by one call)..."
xemu_case "FAIL: test_float_cmpbool_xemu.c (compilation/linking failed)" "src/test-resources/test_float_cmpbool_xemu.c" "build/test/test_float_cmpbool_xemu.prg" -- "test_float_cmpbool" "build/test/test_float_cmpbool_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_float_cmpbool_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_float_cmpbool_xemu.c" "build/test/test_float_cmpbool_stack_xemu.prg" "-fno-zpcall" -- "test_float_cmpbool_stack" "build/test/test_float_cmpbool_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_float_cmpbool_xemu.c -ffast-float (compilation/linking failed)" "src/test-resources/test_float_cmpbool_xemu.c" "build/test/test_float_cmpbool_fast_xemu.prg" "-ffast-float" -- "test_float_cmpbool_fast" "build/test/test_float_cmpbool_fast_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
echo "Testing test_float_ptr_xemu.c (floats through a pointer by __f32ldp / __f32stp)..."
xemu_case "FAIL: test_float_ptr_xemu.c (compilation/linking failed)" "src/test-resources/test_float_ptr_xemu.c" "build/test/test_float_ptr_xemu.prg" -- "test_float_ptr" "build/test/test_float_ptr_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_float_ptr_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_float_ptr_xemu.c" "build/test/test_float_ptr_stack_xemu.prg" "-fno-zpcall" -- "test_float_ptr_stack" "build/test/test_float_ptr_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_float_ptr_xemu.c -fno-float-copy-call (compilation/linking failed)" "src/test-resources/test_float_ptr_xemu.c" "build/test/test_float_ptr_loop_xemu.prg" "-fno-float-copy-call" -- "test_float_ptr_loop" "build/test/test_float_ptr_loop_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_cmp_const_xemu.c (comparisons of two constants folded in the IR)..."
xemu_case "FAIL: test_cmp_const_xemu.c (compilation/linking failed)" "src/test-resources/test_cmp_const_xemu.c" "build/test/test_cmp_const_xemu.prg" -- "test_cmp_const" "build/test/test_cmp_const_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_cmp_const_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_cmp_const_xemu.c" "build/test/test_cmp_const_stack_xemu.prg" "-fno-zpcall" -- "test_cmp_const_stack" "build/test/test_cmp_const_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_offsetof_abs_xemu.c (offsetof in constant expressions, __builtin_abs/labs with <stdlib.h>; #639)..."
xemu_case "FAIL: test_offsetof_abs_xemu.c (compilation/linking failed)" "src/test-resources/test_offsetof_abs_xemu.c" "build/test/test_offsetof_abs_xemu.prg" -- "test_offsetof_abs" "build/test/test_offsetof_abs_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_offsetof_abs_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_offsetof_abs_xemu.c" "build/test/test_offsetof_abs_stack_xemu.prg" "-fno-zpcall" -- "test_offsetof_abs_stack" "build/test/test_offsetof_abs_stack_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
echo "Testing test_typeof_xemu.c (typeof: a global's signedness, at file scope, in a cast and a for declaration; #707)..."
xemu_case "FAIL: test_typeof_xemu.c (compilation/linking failed)" "src/test-resources/test_typeof_xemu.c" "build/test/test_typeof_xemu.prg" -- "test_typeof" "build/test/test_typeof_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_typeof_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_typeof_xemu.c" "build/test/test_typeof_stack_xemu.prg" "-fno-zpcall" -- "test_typeof_stack" "build/test/test_typeof_stack_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
echo "Testing test_rotate_backedge_xemu.c (a value read round a rotated loop's back-edge)..."
xemu_case "FAIL: test_rotate_backedge_xemu.c (compilation/linking failed)" "src/test-resources/test_rotate_backedge_xemu.c" "build/test/test_rotate_backedge_xemu.prg" "-frotate-loops" -- "test_rotate_backedge" "build/test/test_rotate_backedge_xemu.prg" "C0C0" 4 "01 02 03 AA"
xemu_case "FAIL: test_rotate_backedge_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_rotate_backedge_xemu.c" "build/test/test_rotate_backedge_stack_xemu.prg" "-frotate-loops -fno-zpcall" -- "test_rotate_backedge_stack" "build/test/test_rotate_backedge_stack_xemu.prg" "C0C0" 4 "01 02 03 AA"
echo "Testing test_schar_cmp_xemu.c (signed char comparisons on the bytes; #826)..."
xemu_case "FAIL: test_schar_cmp_xemu.c (compilation/linking failed)" "src/test-resources/test_schar_cmp_xemu.c" "build/test/test_schar_cmp_xemu.prg" -- "test_schar_cmp" "build/test/test_schar_cmp_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_schar_cmp_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_schar_cmp_xemu.c" "build/test/test_schar_cmp_stack_xemu.prg" "-fno-zpcall" -- "test_schar_cmp_stack" "build/test/test_schar_cmp_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_bit7_branch_xemu.c (bit 7 / bit 6 tests on N / V; #820)..."
xemu_case "FAIL: test_bit7_branch_xemu.c (compilation/linking failed)" "src/test-resources/test_bit7_branch_xemu.c" "build/test/test_bit7_branch_xemu.prg" -- "test_bit7_branch" "build/test/test_bit7_branch_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_bit7_branch_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_bit7_branch_xemu.c" "build/test/test_bit7_branch_stack_xemu.prg" "-fno-zpcall" -- "test_bit7_branch_stack" "build/test/test_bit7_branch_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_inline_later_xemu.c (functions defined after their callers; #822)..."
xemu_case "FAIL: test_inline_later_xemu.c (compilation/linking failed)" "src/test-resources/test_inline_later_xemu.c" "build/test/test_inline_later_xemu.prg" -- "test_inline_later" "build/test/test_inline_later_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
xemu_case "FAIL: test_inline_later_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_inline_later_xemu.c" "build/test/test_inline_later_stack_xemu.prg" "-fno-zpcall" -- "test_inline_later_stack" "build/test/test_inline_later_stack_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
echo "Testing test_const_arg_spec_xemu.c (a static function's constant arguments; #823)..."
xemu_case "FAIL: test_const_arg_spec_xemu.c (compilation/linking failed)" "src/test-resources/test_const_arg_spec_xemu.c" "build/test/test_const_arg_spec_xemu.prg" -- "test_const_arg_spec" "build/test/test_const_arg_spec_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_const_arg_spec_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_const_arg_spec_xemu.c" "build/test/test_const_arg_spec_stack_xemu.prg" "-fno-zpcall" -- "test_const_arg_spec_stack" "build/test/test_const_arg_spec_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_store_forward_ptr_xemu.c (a load through a pointer of the value just stored; #825)..."
xemu_case "FAIL: test_store_forward_ptr_xemu.c (compilation/linking failed)" "src/test-resources/test_store_forward_ptr_xemu.c" "build/test/test_store_forward_ptr_xemu.prg" -- "test_store_forward_ptr" "build/test/test_store_forward_ptr_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_store_forward_ptr_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_store_forward_ptr_xemu.c" "build/test/test_store_forward_ptr_stack_xemu.prg" "-fno-zpcall" -- "test_store_forward_ptr_stack" "build/test/test_store_forward_ptr_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
echo "Testing test_store_forward_global_xemu.c (stored values across stores to other addresses, unread parameters; #841, #840)..."
xemu_case "FAIL: test_store_forward_global_xemu.c (compilation/linking failed)" "src/test-resources/test_store_forward_global_xemu.c" "build/test/test_store_forward_global_xemu.prg" -- "test_store_forward_global" "build/test/test_store_forward_global_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_store_forward_global_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_store_forward_global_xemu.c" "build/test/test_store_forward_global_stack_xemu.prg" "-fno-zpcall" -- "test_store_forward_global_stack" "build/test/test_store_forward_global_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"

echo "Testing test_elem_offset_ptr_xemu.c (element addresses a constant index apart, through pointers; #824)..."
xemu_case "FAIL: test_elem_offset_ptr_xemu.c (compilation/linking failed)" "src/test-resources/test_elem_offset_ptr_xemu.c" "build/test/test_elem_offset_ptr_xemu.prg" -- "test_elem_offset_ptr" "build/test/test_elem_offset_ptr_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_elem_offset_ptr_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_elem_offset_ptr_xemu.c" "build/test/test_elem_offset_ptr_stack_xemu.prg" "-fno-zpcall" -- "test_elem_offset_ptr_stack" "build/test/test_elem_offset_ptr_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"

echo "Testing test_tgi_bitplane_xemu.c (<tgi.h>'s bitplane drivers; #656)..."
xemu_case "FAIL: test_tgi_bitplane_xemu.c (compilation/linking failed)" "src/test-resources/test_tgi_bitplane_xemu.c" "build/test/test_tgi_bitplane_xemu.prg" -- "test_tgi_bitplane" "build/test/test_tgi_bitplane_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_tgi_bitplane_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tgi_bitplane_xemu.c" "build/test/test_tgi_bitplane_stack_xemu.prg" "-fno-zpcall" -- "test_tgi_bitplane_stack" "build/test/test_tgi_bitplane_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"

echo "Testing test_mouse_xemu.c (<mouse.h>, input_paddle; #851)..."
xemu_case "FAIL: test_mouse_xemu.c (compilation/linking failed)" "src/test-resources/test_mouse_xemu.c" "build/test/test_mouse_xemu.prg" -- "test_mouse" "build/test/test_mouse_xemu.prg" "C0C0" 11 "01 02 03 04 05 06 07 08 09 0A AA"
xemu_case "FAIL: test_mouse_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_mouse_xemu.c" "build/test/test_mouse_stack_xemu.prg" "-fno-zpcall" -- "test_mouse_stack" "build/test/test_mouse_stack_xemu.prg" "C0C0" 11 "01 02 03 04 05 06 07 08 09 0A AA"

echo "Testing test_net_xemu.c (<net.h> on a simulated network; #855; net_sntp #879; ICMP errors #881; DHCP host name, release, DNS cache #884)..."
xemu_case "FAIL: test_net_xemu.c (compilation/linking failed)" "src/test-resources/test_net_xemu.c" "build/test/test_net_xemu.prg" -- "test_net" "build/test/test_net_xemu.prg" "C0C0" 15 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E AA"
xemu_case "FAIL: test_net_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_xemu.c" "build/test/test_net_stack_xemu.prg" "-fno-zpcall" -- "test_net_stack" "build/test/test_net_stack_xemu.prg" "C0C0" 15 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E AA"
echo "Testing test_net_select_xemu.c (<net.h>'s net_select; #886)..."
xemu_case "FAIL: test_net_select_xemu.c (compilation/linking failed)" "src/test-resources/test_net_select_xemu.c" "build/test/test_net_select_xemu.prg" -- "test_net_select" "build/test/test_net_select_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_net_select_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_select_xemu.c" "build/test/test_net_select_stack_xemu.prg" "-fno-zpcall" -- "test_net_select_stack" "build/test/test_net_select_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_net_dns_xemu.c (<net.h>'s second DNS server, domain name, gratuitous ARP, ARP probe, DNS cache of 4, gethostbyaddr; #899)..."
xemu_case "FAIL: test_net_dns_xemu.c (compilation/linking failed)" "src/test-resources/test_net_dns_xemu.c" "build/test/test_net_dns_xemu.prg" -- "test_net_dns" "build/test/test_net_dns_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
xemu_case "FAIL: test_net_dns_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_dns_xemu.c" "build/test/test_net_dns_stack_xemu.prg" "-fno-zpcall" -- "test_net_dns_stack" "build/test/test_net_dns_stack_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
# the ARP probe only with NET_DHCP_PROBE or net_arp_probe, gethostbyaddr only when called (#899)
mkdir -p build/test/net899m
printf '#include <net.h>\nint main(void) { net_init(); net_dhcp(); return gethostbyname("x") != 0; }\n' > build/test/net899m/plain.c
printf '#include <net.h>\nNET_DHCP_PROBE;\nint main(void) { net_init(); return net_dhcp(); }\n' > build/test/net899m/probe.c
printf '#include <net.h>\nint main(void) { unsigned char a[4] = {1, 2, 3, 4}; net_init(); return gethostbyaddr(a, 4, AF_INET) != 0; }\n' > build/test/net899m/ptr.c
if $CC build/test/net899m/plain.c -o build/test/net899m/plain.prg -Wl,-m 2>/dev/null > build/test/net899m/plain.map &&
   $CC build/test/net899m/probe.c -o build/test/net899m/probe.prg -Wl,-m 2>/dev/null > build/test/net899m/probe.map &&
   $CC build/test/net899m/ptr.c -o build/test/net899m/ptr.prg -Wl,-m 2>/dev/null > build/test/net899m/ptr.map &&
   grep -q " _gethostbyname$" build/test/net899m/plain.map && ! grep -qE " (_net_arp_probe|_gethostbyaddr)$" build/test/net899m/plain.map &&
   grep -q " _net_arp_probe$" build/test/net899m/probe.map &&
   grep -q " _gethostbyaddr$" build/test/net899m/ptr.map && ! grep -qE " (_gethostbyname|_net_arp_probe)$" build/test/net899m/ptr.map; then
    echo "PASS: net_arp_probe linked only by NET_DHCP_PROBE (or a call), gethostbyaddr only when called"
    passed=$((passed + 1))
else
    echo "FAIL: net_arp_probe or gethostbyaddr linked where not used (or no map)"
    failed=$((failed + 1))
fi
echo "Testing test_net_frag_xemu.c (<net.h>'s IPv4 fragment reassembly; #888)..."
xemu_case "FAIL: test_net_frag_xemu.c (compilation/linking failed)" "src/test-resources/test_net_frag_xemu.c" "build/test/test_net_frag_xemu.prg" -- "test_net_frag" "build/test/test_net_frag_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_net_frag_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_frag_xemu.c" "build/test/test_net_frag_stack_xemu.prg" "-fno-zpcall" -- "test_net_frag_stack" "build/test/test_net_frag_stack_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
# reassembly only with NET_REASSEMBLY (#888)
mkdir -p build/test/net888m
printf '#include <net.h>\nint main(void) { net_init(); return socket(AF_INET, SOCK_DGRAM, 0); }\n' > build/test/net888m/plain.c
printf '#include <net.h>\nNET_REASSEMBLY(2048);\nint main(void) { net_init(); return socket(AF_INET, SOCK_DGRAM, 0); }\n' > build/test/net888m/reasm.c
if $CC build/test/net888m/plain.c -o build/test/net888m/plain.prg -Wl,-m 2>/dev/null > build/test/net888m/plain.map &&
   $CC build/test/net888m/reasm.c -o build/test/net888m/reasm.prg -Wl,-m 2>/dev/null > build/test/net888m/reasm.map &&
   ! grep -q " ___net_reasm$" build/test/net888m/plain.map && grep -q " ___net_reasm$" build/test/net888m/reasm.map &&
   printf '#include <net.h>\nNET_REASSEMBLY(100);\nint main(void) { return 0; }\n' > build/test/net888m/bad.c &&
   ! $CC build/test/net888m/bad.c -o build/test/net888m/bad.prg >/dev/null 2>&1; then
    echo "PASS: net_reasm linked only by NET_REASSEMBLY; NET_REASSEMBLY(100) refused"
    passed=$((passed + 1))
else
    echo "FAIL: net_reasm linked without NET_REASSEMBLY, or not with it, or NET_REASSEMBLY(100) taken (or no map)"
    failed=$((failed + 1))
fi
echo "Testing test_net_mcast_xemu.c (<net.h>'s multicast and IGMPv2; #887)..."
xemu_case "FAIL: test_net_mcast_xemu.c (compilation/linking failed)" "src/test-resources/test_net_mcast_xemu.c" "build/test/test_net_mcast_xemu.prg" -- "test_net_mcast" "build/test/test_net_mcast_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
xemu_case "FAIL: test_net_mcast_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_mcast_xemu.c" "build/test/test_net_mcast_stack_xemu.prg" "-fno-zpcall" -- "test_net_mcast_stack" "build/test/test_net_mcast_stack_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
echo "Testing test_inet6_xemu.c (<net.h>'s IPv6 addresses: inet_pton, inet_ntop, IN6_IS_ADDR_*; #889)..."
xemu_case "FAIL: test_inet6_xemu.c (compilation/linking failed)" "src/test-resources/test_inet6_xemu.c" "build/test/test_inet6_xemu.prg" -- "test_inet6" "build/test/test_inet6_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
xemu_case "FAIL: test_inet6_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_inet6_xemu.c" "build/test/test_inet6_stack_xemu.prg" "-fno-zpcall" -- "test_inet6_stack" "build/test/test_inet6_stack_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
# Each a member of its own (#889): a program calling inet_pton links neither
# inet_ntop nor the constants nor the stack, and one calling inet_ntop no inet_pton
mkdir -p build/test/inet6m
printf '#include <net.h>\nunsigned char a[16];\nint main(void) { return inet_pton(AF_INET6, "::1", a); }\n' > build/test/inet6m/pton.c
printf '#include <net.h>\nunsigned char a[16];\nchar t[INET6_ADDRSTRLEN];\nint main(void) { return inet_ntop(AF_INET6, a, t, sizeof t) != 0; }\n' > build/test/inet6m/ntop.c
if $CC build/test/inet6m/pton.c -o build/test/inet6m/pton.prg -Wl,-m 2>/dev/null > build/test/inet6m/pton.map &&
   $CC build/test/inet6m/ntop.c -o build/test/inet6m/ntop.prg -Wl,-m 2>/dev/null > build/test/inet6m/ntop.map &&
   grep -q " _inet_pton$" build/test/inet6m/pton.map && ! grep -qE " (_inet_ntop|_in6addr_any|_net_poll|_socket)$" build/test/inet6m/pton.map &&
   grep -q " _inet_ntop$" build/test/inet6m/ntop.map && ! grep -qE " (_inet_pton|_in6addr_any|_net_poll|_socket)$" build/test/inet6m/ntop.map; then
    echo "PASS: inet_pton and inet_ntop are members of their own (neither links the other, the constants or the stack)"
    passed=$((passed + 1))
else
    echo "FAIL: inet_pton / inet_ntop: the other function, the constants or the stack in a map (or no map)"
    failed=$((failed + 1))
fi
echo "Testing test_net6_xemu.c / test_net6b_xemu.c / test_net6c_xemu.c (<net.h>'s IPv6 on net6_sim.h's simulated network: SLAAC, Neighbor Discovery, ICMPv6 echo, MLD, net_ping6, UDP; TCP; gethostbyname2; #889)..."
xemu_case "FAIL: test_net6_xemu.c (compilation/linking failed)" "src/test-resources/test_net6_xemu.c" "build/test/test_net6_xemu.prg" "-Isrc/test-resources" -- "test_net6" "build/test/test_net6_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_net6_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net6_xemu.c" "build/test/test_net6_stack_xemu.prg" "-fno-zpcall -Isrc/test-resources" -- "test_net6_stack" "build/test/test_net6_stack_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_net6b_xemu.c (compilation/linking failed)" "src/test-resources/test_net6b_xemu.c" "build/test/test_net6b_xemu.prg" "-Isrc/test-resources" -- "test_net6b" "build/test/test_net6b_xemu.prg" "C0C0" 3 "01 01 AA"
xemu_case "FAIL: test_net6b_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net6b_xemu.c" "build/test/test_net6b_stack_xemu.prg" "-fno-zpcall -Isrc/test-resources" -- "test_net6b_stack" "build/test/test_net6b_stack_xemu.prg" "C0C0" 3 "01 01 AA"
xemu_case "FAIL: test_net6c_xemu.c (compilation/linking failed)" "src/test-resources/test_net6c_xemu.c" "build/test/test_net6c_xemu.prg" "-Isrc/test-resources" -- "test_net6c" "build/test/test_net6c_xemu.prg" "C0C0" 4 "01 01 01 AA"
xemu_case "FAIL: test_net6c_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net6c_xemu.c" "build/test/test_net6c_stack_xemu.prg" "-fno-zpcall -Isrc/test-resources" -- "test_net6c_stack" "build/test/test_net6c_stack_xemu.prg" "C0C0" 4 "01 01 01 AA"
# IPv6 is linked only by a program that sets it up (#889): an IPv4 program
# has its weak stub alone, and net_config6 links no router advertisements
printf '#include <net.h>\nint main(void) { net_init(); net_poll(); return socket(AF_INET, SOCK_DGRAM, 0); }\n' > build/test/inet6m/v4.c
printf '#include <net.h>\nint main(void) { net_init(); return net_config6(0, 0, 0, 0); }\n' > build/test/inet6m/cfg6.c
if $CC build/test/inet6m/v4.c -o build/test/inet6m/v4.prg -Wl,-m 2>/dev/null > build/test/inet6m/v4.map &&
   $CC build/test/inet6m/cfg6.c -o build/test/inet6m/cfg6.prg -Wl,-m 2>/dev/null > build/test/inet6m/cfg6.map &&
   grep -q " _net_poll$" build/test/inet6m/v4.map && ! grep -qE " (___net6_out|___net6_cfg|_net_slaac|___net6_nd_in)$" build/test/inet6m/v4.map &&
   grep -q " ___net6_out$" build/test/inet6m/cfg6.map && ! grep -qE " (___net6_ra_seen|_net_slaac)$" build/test/inet6m/cfg6.map; then
    echo "PASS: IPv6 linked only when set up (an IPv4 program: the stub alone; net_config6: no router advertisements)"
    passed=$((passed + 1))
else
    echo "FAIL: IPv6 code in an IPv4 program's map, or router advertisements with net_config6 (or no map)"
    failed=$((failed + 1))
fi
echo "Testing test_tcp_xemu.c / test_tcp_ka_xemu.c / test_tcp_listen_xemu.c (<net.h>'s TCP on a simulated network; #855; #885)..."
xemu_case "FAIL: test_tcp_xemu.c (compilation/linking failed)" "src/test-resources/test_tcp_xemu.c" "build/test/test_tcp_xemu.prg" -- "test_tcp" "build/test/test_tcp_xemu.prg" "C0C0" 17 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 AA"
xemu_case "FAIL: test_tcp_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tcp_xemu.c" "build/test/test_tcp_stack_xemu.prg" "-fno-zpcall" -- "test_tcp_stack" "build/test/test_tcp_stack_xemu.prg" "C0C0" 17 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 AA"
xemu_case "FAIL: test_tcp_ka_xemu.c (compilation/linking failed)" "src/test-resources/test_tcp_ka_xemu.c" "build/test/test_tcp_ka_xemu.prg" -- "test_tcp_ka" "build/test/test_tcp_ka_xemu.prg" "C0C0" 5 "01 02 03 04 AA"
xemu_case "FAIL: test_tcp_ka_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tcp_ka_xemu.c" "build/test/test_tcp_ka_stack_xemu.prg" "-fno-zpcall" -- "test_tcp_ka_stack" "build/test/test_tcp_ka_stack_xemu.prg" "C0C0" 5 "01 02 03 04 AA"
xemu_case "FAIL: test_tcp_listen_xemu.c (compilation/linking failed)" "src/test-resources/test_tcp_listen_xemu.c" "build/test/test_tcp_listen_xemu.prg" -- "test_tcp_listen" "build/test/test_tcp_listen_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_tcp_listen_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tcp_listen_xemu.c" "build/test/test_tcp_listen_stack_xemu.prg" "-fno-zpcall" -- "test_tcp_listen_stack" "build/test/test_tcp_listen_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
# NET_SOCKETS (#883): the same tests with the socket table and rings of other sizes
echo "Testing <net.h>'s NET_SOCKETS: 12 sockets of 1024, 6 of 4096, 2 of 512 (#883)..."
xemu_case "FAIL: test_net_xemu.c NET_SOCKETS(12, 1024) (compilation/linking failed)" "src/test-resources/test_net_xemu.c" "build/test/test_net12_xemu.prg" "-DTEST_NSK=12 -DTEST_NBUF=1024" -- "test_net12" "build/test/test_net12_xemu.prg" "C0C0" 15 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E AA"
xemu_case "FAIL: test_net_xemu.c NET_SOCKETS(12, 1024) -fno-zpcall (compilation/linking failed)" "src/test-resources/test_net_xemu.c" "build/test/test_net12_stack_xemu.prg" "-fno-zpcall -DTEST_NSK=12 -DTEST_NBUF=1024" -- "test_net12_stack" "build/test/test_net12_stack_xemu.prg" "C0C0" 15 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E AA"
xemu_case "FAIL: test_tcp_xemu.c NET_SOCKETS(6, 4096) (compilation/linking failed)" "src/test-resources/test_tcp_xemu.c" "build/test/test_tcp6_xemu.prg" "-DTEST_NSK=6 -DTEST_NBUF=4096" -- "test_tcp6" "build/test/test_tcp6_xemu.prg" "C0C0" 17 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 AA"
xemu_case "FAIL: test_tcp_listen_xemu.c NET_SOCKETS(2, 512) -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tcp_listen_xemu.c" "build/test/test_tcp_listen2_stack_xemu.prg" "-fno-zpcall -DTEST_NSK=2 -DTEST_NBUF=512" -- "test_tcp_listen2_stack" "build/test/test_tcp_listen2_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"

echo "Testing test_std_attributes_xemu.c ([[attribute]] syntax; #803)..."
xemu_case "FAIL: test_std_attributes_xemu.c (compilation/linking failed)" "src/test-resources/test_std_attributes_xemu.c" "build/test/test_std_attributes_xemu.prg" -- "test_std_attributes" "build/test/test_std_attributes_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_std_attributes_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_std_attributes_xemu.c" "build/test/test_std_attributes_stack_xemu.prg" "-fno-zpcall" -- "test_std_attributes_stack" "build/test/test_std_attributes_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"

echo "Testing test_constexpr_xemu.c (constexpr variables; #804)..."
xemu_case "FAIL: test_constexpr_xemu.c (compilation/linking failed)" "src/test-resources/test_constexpr_xemu.c" "build/test/test_constexpr_xemu.prg" -- "test_constexpr" "build/test/test_constexpr_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_constexpr_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_constexpr_xemu.c" "build/test/test_constexpr_stack_xemu.prg" "-fno-zpcall" -- "test_constexpr_stack" "build/test/test_constexpr_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"

echo "Testing test_using_alias_xemu.c (using Name = type; #798)..."
xemu_case "FAIL: test_using_alias_xemu.c (compilation/linking failed)" "src/test-resources/test_using_alias_xemu.c" "build/test/test_using_alias_xemu.prg" -- "test_using_alias" "build/test/test_using_alias_xemu.prg" "C0C0" 12 "01 02 03 04 05 06 07 08 09 0A 0B AA"
xemu_case "FAIL: test_using_alias_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_using_alias_xemu.c" "build/test/test_using_alias_stack_xemu.prg" "-fno-zpcall" -- "test_using_alias_stack" "build/test/test_using_alias_stack_xemu.prg" "C0C0" 12 "01 02 03 04 05 06 07 08 09 0A 0B AA"

echo "Testing test_tag_types_xemu.c (a struct, union or enum tag as a type name, #807)..."
xemu_case "FAIL: test_tag_types_xemu.c (compilation/linking failed)" "src/test-resources/test_tag_types_xemu.c" "build/test/test_tag_types_xemu.prg" -- "test_tag_types" "build/test/test_tag_types_xemu.prg" "C0C0" 11 "01 02 03 04 05 06 07 08 09 0A AA"
xemu_case "FAIL: test_tag_types_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_tag_types_xemu.c" "build/test/test_tag_types_stack_xemu.prg" "-fno-zpcall" -- "test_tag_types_stack" "build/test/test_tag_types_stack_xemu.prg" "C0C0" 11 "01 02 03 04 05 06 07 08 09 0A AA"

echo "Testing test_member_defaults_xemu.c (default member initializers, #810)..."
xemu_case "FAIL: test_member_defaults_xemu.c (compilation/linking failed)" "src/test-resources/test_member_defaults_xemu.c" "build/test/test_member_defaults_xemu.prg" -- "test_member_defaults" "build/test/test_member_defaults_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_member_defaults_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_member_defaults_xemu.c" "build/test/test_member_defaults_stack_xemu.prg" "-fno-zpcall" -- "test_member_defaults_stack" "build/test/test_member_defaults_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
echo "Testing test_default_args_xemu.c (default function arguments, #808)..."
xemu_case "FAIL: test_default_args_xemu.c (compilation/linking failed)" "src/test-resources/test_default_args_xemu.c" "build/test/test_default_args_xemu.prg" -- "test_default_args" "build/test/test_default_args_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_default_args_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_default_args_xemu.c" "build/test/test_default_args_stack_xemu.prg" "-fno-zpcall" -- "test_default_args_stack" "build/test/test_default_args_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
echo "Testing test_enum_class_xemu.c (enum class and an enum's underlying type, #812)..."
xemu_case "FAIL: test_enum_class_xemu.c (compilation/linking failed)" "src/test-resources/test_enum_class_xemu.c" "build/test/test_enum_class_xemu.prg" -- "test_enum_class" "build/test/test_enum_class_xemu.prg" "C0C0" 12 "01 02 03 04 05 06 07 08 09 0A 0B AA"
xemu_case "FAIL: test_enum_class_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_enum_class_xemu.c" "build/test/test_enum_class_stack_xemu.prg" "-fno-zpcall" -- "test_enum_class_stack" "build/test/test_enum_class_stack_xemu.prg" "C0C0" 12 "01 02 03 04 05 06 07 08 09 0A 0B AA"
echo "Testing test_auto_xemu.c (auto type deduction, #811)..."
xemu_case "FAIL: test_auto_xemu.c (compilation/linking failed)" "src/test-resources/test_auto_xemu.c" "build/test/test_auto_xemu.prg" -- "test_auto" "build/test/test_auto_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
xemu_case "FAIL: test_auto_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_auto_xemu.c" "build/test/test_auto_stack_xemu.prg" "-fno-zpcall" -- "test_auto_stack" "build/test/test_auto_stack_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"

echo "Testing test_if_init_xemu.c (if and switch with an initializer; #805)..."
xemu_case "FAIL: test_if_init_xemu.c (compilation/linking failed)" "src/test-resources/test_if_init_xemu.c" "build/test/test_if_init_xemu.prg" -- "test_if_init" "build/test/test_if_init_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_if_init_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_if_init_xemu.c" "build/test/test_if_init_stack_xemu.prg" "-fno-zpcall" -- "test_if_init_stack" "build/test/test_if_init_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"

echo "Testing test_signed_compound_xemu.c (>>=, /=, %=, *= on signed variables in memory; #837)..."
xemu_case "FAIL: test_signed_compound_xemu.c (compilation/linking failed)" "src/test-resources/test_signed_compound_xemu.c" "build/test/test_signed_compound_xemu.prg" -- "test_signed_compound" "build/test/test_signed_compound_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_signed_compound_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_signed_compound_xemu.c" "build/test/test_signed_compound_stack_xemu.prg" "-fno-zpcall" -- "test_signed_compound_stack" "build/test/test_signed_compound_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"

echo "Testing test_flag_reload_xemu.c (count-down loops without the N/Z reload; #821)..."
xemu_case "FAIL: test_flag_reload_xemu.c (compilation/linking failed)" "src/test-resources/test_flag_reload_xemu.c" "build/test/test_flag_reload_xemu.prg" -- "test_flag_reload" "build/test/test_flag_reload_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_flag_reload_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_flag_reload_xemu.c" "build/test/test_flag_reload_stack_xemu.prg" "-fno-zpcall" -- "test_flag_reload_stack" "build/test/test_flag_reload_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_extern_def_xemu.c (a function defined with extern is a definition; #832)..."
xemu_case "FAIL: test_extern_def_xemu.c (compilation/linking failed)" "src/test-resources/test_extern_def_xemu.c" "build/test/test_extern_def_xemu.prg" -- "test_extern_def" "build/test/test_extern_def_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
xemu_case "FAIL: test_extern_def_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_extern_def_xemu.c" "build/test/test_extern_def_stack_xemu.prg" "-fno-zpcall" -- "test_extern_def_stack" "build/test/test_extern_def_stack_xemu.prg" "C0C0" 7 "01 02 03 04 05 06 AA"
echo "Testing test_compound_once_xemu.c (a compound assignment's target evaluated once; #526)..."
xemu_case "FAIL: test_compound_once_xemu.c (compilation/linking failed)" "src/test-resources/test_compound_once_xemu.c" "build/test/test_compound_once_xemu.prg" -- "test_compound_once" "build/test/test_compound_once_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_compound_once_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_compound_once_xemu.c" "build/test/test_compound_once_stack_xemu.prg" "-fno-zpcall" -- "test_compound_once_stack" "build/test/test_compound_once_stack_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
xemu_case "FAIL: test_compound_once_xemu.c -O0 (compilation/linking failed)" "src/test-resources/test_compound_once_xemu.c" "build/test/test_compound_once_O0_xemu.prg" "-O0" -- "test_compound_once_O0" "build/test/test_compound_once_O0_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
echo "Testing test_f32scale_xemu.c (a float times / divided by a power of two: __f32scale; #1011)..."
xemu_case "FAIL: test_f32scale_xemu.c (compilation/linking failed)" "src/test-resources/test_f32scale_xemu.c" "build/test/test_f32scale_xemu.prg" -- "test_f32scale" "build/test/test_f32scale_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
xemu_case "FAIL: test_f32scale_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_f32scale_xemu.c" "build/test/test_f32scale_stack_xemu.prg" "-fno-zpcall" -- "test_f32scale_stack" "build/test/test_f32scale_stack_xemu.prg" "C0C0" 10 "01 02 03 04 05 06 07 08 09 AA"
echo "Testing test_float_fold_xemu.c (float constant expressions folded; #1002)..."
xemu_case "FAIL: test_float_fold_xemu.c (compilation/linking failed)" "src/test-resources/test_float_fold_xemu.c" "build/test/test_float_fold_xemu.prg" -- "test_float_fold" "build/test/test_float_fold_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
xemu_case "FAIL: test_float_fold_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_float_fold_xemu.c" "build/test/test_float_fold_stack_xemu.prg" "-fno-zpcall" -- "test_float_fold_stack" "build/test/test_float_fold_stack_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
echo "Testing test_float_copy_xemu.c (float copies left out, __f32cpy; #485)..."
xemu_case "FAIL: test_float_copy_xemu.c (compilation/linking failed)" "src/test-resources/test_float_copy_xemu.c" "build/test/test_float_copy_xemu.prg" -- "test_float_copy" "build/test/test_float_copy_xemu.prg" "C0C0" 25 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA"
xemu_case "FAIL: test_float_copy_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_float_copy_xemu.c" "build/test/test_float_copy_stack_xemu.prg" "-fno-zpcall" -- "test_float_copy_stack" "build/test/test_float_copy_stack_xemu.prg" "C0C0" 25 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA"
xemu_case "FAIL: test_float_copy_xemu.c -fno-float-copy-call (compilation/linking failed)" "src/test-resources/test_float_copy_xemu.c" "build/test/test_float_copy_loop_xemu.prg" "-fno-float-copy-call" -- "test_float_copy_loop" "build/test/test_float_copy_loop_xemu.prg" "C0C0" 25 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA"
echo "Testing test_f32cpz_xemu.c (float copies with a base-page side as calls, __f32ldaz ...; #1003)..."
xemu_case "FAIL: test_f32cpz_xemu.c (compilation/linking failed)" "src/test-resources/test_f32cpz_xemu.c" "build/test/test_f32cpz_xemu.prg" -- "test_f32cpz" "build/test/test_f32cpz_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
xemu_case "FAIL: test_f32cpz_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_f32cpz_xemu.c" "build/test/test_f32cpz_stack_xemu.prg" "-fno-zpcall" -- "test_f32cpz_stack" "build/test/test_f32cpz_stack_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
xemu_case "FAIL: test_f32cpz_xemu.c -fno-float-copy-call (compilation/linking failed)" "src/test-resources/test_f32cpz_xemu.c" "build/test/test_f32cpz_loop_xemu.prg" "-fno-float-copy-call" -- "test_f32cpz_loop" "build/test/test_f32cpz_loop_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
xemu_case "FAIL: test_f32cpz_xemu.c -ffloat-copy-call=always (compilation/linking failed)" "src/test-resources/test_f32cpz_xemu.c" "build/test/test_f32cpz_always_xemu.prg" "-ffloat-copy-call=always" -- "test_f32cpz_always" "build/test/test_f32cpz_always_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
xemu_case "FAIL: test_float_copy_xemu.c -ffloat-copy-call=always (compilation/linking failed)" "src/test-resources/test_float_copy_xemu.c" "build/test/test_float_copy_always_xemu.prg" "-ffloat-copy-call=always" -- "test_float_copy_always" "build/test/test_float_copy_always_xemu.prg" "C0C0" 25 "01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA"
echo "Testing test_float_func_xemu.c (float functions)..."
xemu_case "FAIL: test_float_func_xemu.c (compilation/linking failed)" "src/test-resources/test_float_func_xemu.c" "build/test/test_float_func_xemu.prg" -- "test_float_func" "build/test/test_float_func_xemu.prg" "C0C0" 16 "0F 01 01 01 06 07 04 00 0A 1B 03 20 3A 0F F9 AA"
xemu_case "FAIL: test_float_func_xemu.c -ffast-float (compilation/linking failed)" "src/test-resources/test_float_func_xemu.c" "build/test/test_float_func_fastf_xemu.prg" "-ffast-float" -- "test_float_func_fastf" "build/test/test_float_func_fastf_xemu.prg" "C0C0" 16 "0F 01 01 01 06 07 04 00 0A 1B 03 20 3A 0F F9 AA"

# Test: 16-bit CPU stack (default) and the 8-bit page-1 stack (-fno-stack16),
# stack and ZP conventions: deep recursion with IRQs, alloca, setjmp, ROM calls
for s16mode in "stack|-fno-zpcall|CF 00" "zp||CF 00" "stack8|-fno-zpcall -fno-stack16 -DDEPTH=4 -DVA_N=50|01 20" "zp8|-fno-stack16 -DDEPTH=4 -DVA_N=50|01 20"; do
    IFS='|' read -r s16name s16flags s16sp <<< "$s16mode"
    echo "Testing test_stack16_xemu.c ($s16name)..."
    xemu_case "FAIL: test_stack16_xemu.c $s16name (compilation/linking failed)" "src/test-resources/test_stack16_xemu.c" "build/test/test_stack16_${s16name}_xemu.prg" "$s16flags" -- "test_stack16_$s16name" "build/test/test_stack16_${s16name}_xemu.prg" "C0C0" 9 "$s16sp 01 01 01 01 01 01 AA"
done

# Test: globals initialized with addresses (&var, arrays, functions) and
# pointer compares against relocated addresses, stack and ZP conventions
for gaimode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r gainame gaiflags <<< "$gaimode"
    echo "Testing test_global_addr_init_xemu.c ($gainame)..."
    xemu_case "FAIL: test_global_addr_init_xemu.c $gainame (compilation/linking failed)" "src/test-resources/test_global_addr_init_xemu.c" "build/test/test_global_addr_init_${gainame}_xemu.prg" "$gaiflags" -- "test_global_addr_init_$gainame" "build/test/test_global_addr_init_${gainame}_xemu.prg" "C0C0" 7 "05 03 07 07 01 01 AA"
done

# Test: constant-parameter specialization only for functions every caller of
# which is in the file (two modules), stack and ZP conventions
for cpmode in "stack|-fno-zpcall|$STDLIB_STACK" "zp||$STDLIB"; do
    IFS='|' read -r cpname cpflags cplib <<< "$cpmode"
    echo "Testing test_constparam_xemu.c ($cpname)..."
    if $CC -c $cpflags src/test-resources/test_constparam_xemu.c -o build/test/test_constparam_${cpname}.o45 >/dev/null 2>&1 &&
       $CC -c $cpflags src/test-resources/test_constparam_lib_xemu.c -o build/test/test_constparam_lib_${cpname}.o45 >/dev/null 2>&1 &&
       $LD -basic -o build/test/test_constparam_${cpname}_xemu.prg $CRT0 build/test/test_constparam_${cpname}.o45 \
           build/test/test_constparam_lib_${cpname}.o45 $cplib >/dev/null 2>&1; then
        run_xemu_test "test_constparam_$cpname" "build/test/test_constparam_${cpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_constparam_xemu.c $cpname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: __zp globals in the program's base page (two modules): initial
# values, arrays, pointers, addresses, statics, stack and ZP conventions
for zgmode in "stack|-fno-zpcall|$STDLIB_STACK" "zp||$STDLIB"; do
    IFS='|' read -r zgname zgflags zglib <<< "$zgmode"
    echo "Testing test_zp_globals_xemu.c ($zgname)..."
    if $CC -c $zgflags src/test-resources/test_zp_globals_xemu.c -o build/test/test_zp_globals_${zgname}.o45 >/dev/null 2>&1 &&
       $CC -c $zgflags src/test-resources/test_zp_globals_b_xemu.c -o build/test/test_zp_globals_b_${zgname}.o45 >/dev/null 2>&1 &&
       $LD -basic -o build/test/test_zp_globals_${zgname}_xemu.prg $CRT0 build/test/test_zp_globals_${zgname}.o45 \
           build/test/test_zp_globals_b_${zgname}.o45 $zglib >/dev/null 2>&1; then
        run_xemu_test "test_zp_globals_$zgname" "build/test/test_zp_globals_${zgname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_zp_globals_xemu.c $zgname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: programs that return 0 when they pass (exit status at $FD/$FE; a
# failed assert() gives $FFFE), or the value given after the ":" (lo hi),
# both conventions: compiler tests, src/test-resources/stdlib/
RET0_TESTS="test_anon_struct test_arrays test_bool test_break_continue:2C_00 test_case_range
 test_cc_long_return test_cc_stack_to_zp test_cc_struct_return test_char test_char_local
 test_complex_math test_compound test_compound_types test_constant_folding:E8_01 test_dead_store
 test_enum test_for_decl test_func_args test_func_identifier test_generic test_global_res
 test_global_struct test_global_vars test_goto_sizeof test_i8_arith test_large_struct
 test_literal_promotion test_many_params_locals test_memcpy test_mixed_types test_modulo
 test_multi_call test_naked test_nested_struct test_operator_precedence test_ops
 test_optimizations test_opt_load_store test_packed_struct test_ptr_arith test_ptr_precedence
 test_ptr_ptr:64_00 test_recursion:78_00 test_register test_regparm test_repeat test_shift_edge
 test_short_circuit test_signed_cc test_strchr test_strcmp test_strcpy test_strength_reduction:8E_00
 test_string_literal test_strlen test_struct:96_00 test_sub test_switch test_switch_continue
 test_ternary test_typedef test_type_promotion test_union test_variadic test_variadic_long
 test_volatile test_volatile_dse test_zp_clobber test_cpu_intrinsics_xemu
 test_exit_status:2B_01 test_exit_ptr:2A_00 test_exit_ptr_data:33_01 test_exit_ptr_fastcall:44_01"
for r0 in $RET0_TESTS $(cd src/test-resources && ls stdlib/*.c | sed 's/\.c$//'); do
    r0name="${r0%%:*}"; r0exp="00 00"
    [ "$r0name" != "$r0" ] && r0exp="${r0#*:}" && r0exp="${r0exp/_/ }"
    r0base=$(echo "$r0name" | tr / _)
    for r0mode in "stack|-fno-zpcall" "zp|"; do
        IFS='|' read -r r0m r0flags <<< "$r0mode"
        xemu_case "FAIL: $r0name.c $r0m (compilation/linking failed)" "src/test-resources/$r0name.c" "build/test/${r0base}_${r0m}_ret.prg" "$r0flags" -- "${r0base}_$r0m" "build/test/${r0base}_${r0m}_ret.prg" "00FD" 2 "$r0exp"
    done
done

# exit() takes its status from $10/$11, not from A/X: with no atexit handler
# the linker dropped the handlers' call and the status's load with it (#1329).
# ZP convention only: a stack-convention caller's jsr _exit goes through
# ln45's stack-to-ZP thunk, which wants the argument pushed
xemu_case "FAIL: test_exit_asm.c zp (compilation/linking failed)" "src/test-resources/test_exit_asm.c" "build/test/test_exit_asm_zp_ret.prg" "" -- "test_exit_asm_zp" "build/test/test_exit_asm_zp_ret.prg" "00FD" 2 "2C 01"

# Test: every <cbm.h> wrapper compiles and links (not run: they would wait
# for keys and a disk), both conventions
for cbmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r cbm cbflags <<< "$cbmode"
    if compile_link_test src/test-resources/test_cbm_h.c "build/test/test_cbm_h_$cbm.prg" "$cbflags"; then
        echo "SUCCESS: test_cbm_h $cbm (compiled and linked)"
        passed=$((passed + 1))
    else
        echo "FAIL: test_cbm_h $cbm (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: programs of several objects (src/test-resources/integration/), results at $4000
for igt in "test1_globals||2A 05 AA" "test2_multi_obj_a|test2_multi_obj_b|1E 07 AA" "test3_struct_a|test3_struct_b|1E AA" \
           "test4_cbm_getin||01 AA" "test5_long_globals||E0 01 AA" "test6_bss_init||00 00 2A AA"; do
    IFS='|' read -r igmain igother igexp <<< "$igt"
    igextra=""; [ -n "$igother" ] && igextra="src/test-resources/integration/$igother.c"
    for igmode in "stack|-fno-zpcall" "zp|"; do
        IFS='|' read -r igm igflags <<< "$igmode"
        xemu_case "FAIL: integration/$igmain.c $igm (compilation/linking failed)" "src/test-resources/integration/$igmain.c" "build/test/ig_${igmain}_$igm.prg" "$igflags" "$igextra" -- "ig_${igmain}_$igm" "build/test/ig_${igmain}_$igm.prg" "4000" $(echo $igexp | wc -w) "$igexp"
    done
done

# Test: mega65.h register overlays (addresses of SID, CIA, FDC, SD, Ethernet,
# hypervisor members; constants), the VIC-IV overlay written and read back,
# char and wide bitfields, ZP-convention calls (with variadic callees,
# nesting, recursion, long returns), both conventions
for c2t in "test_mega65_regs_xemu|C0C0|01 01 01 01 AA" \
           "test_vic4_xemu|4000|AA BB CC DD 0F 11 22 E1 FF E3 C1 99 C3 00 06 0F 10 40 04 80 10 40 60 AA" \
           "test_bitfield_wide_xemu|4000|01 05 0C 06 F4 1E" \
           "test_zpcall_mixed_xemu|4000|3C 00 48 00 96 00 63 50 AA" \
           "test_zpcall_regression_xemu|4000|70 00 07 4D 00 37 00 E0 93 04 00 78 00 01 00 64 3C AA"; do
    IFS='|' read -r c2name c2addr c2exp <<< "$c2t"
    for c2mode in "stack|-fno-zpcall" "zp|"; do
        IFS='|' read -r c2m c2flags <<< "$c2mode"
        xemu_case "FAIL: $c2name.c $c2m (compilation/linking failed)" "src/test-resources/$c2name.c" "build/test/${c2name}_$c2m.prg" "$c2flags" -- "${c2name}_$c2m" "build/test/${c2name}_$c2m.prg" "$c2addr" $(echo $c2exp | wc -w) "$c2exp"
    done
done

# Test: inline asm naming parameters and locals (@_p_x ZP slots, a SAC
# parameter's static copy, @_l_i register locals): the ZP convention's names
xemu_case "FAIL: test_asm_names_xemu.c (compilation/linking failed)" "src/test-resources/test_asm_names_xemu.c" "build/test/test_asm_names_xemu.prg" -- "test_asm_names" "build/test/test_asm_names_xemu.prg" "C0C0" 5 "01 01 01 01 AA"

# Test: hand-written asm run from BASIC (a wrapper moves the base page and
# keeps BASIC's stack): 16-bit stack (TYS/TSY), 32-bit Q operations,
# chknonzero/chkzero/select, opcode execution, ZP-convention calls
for ast in "test_16bit_stack|DD CC BB AA 40 FF" \
           "test_32bit_ops|E0 93 04 00 A0 86 01 00 E0 8F 03 00 60 79 FE FF FF FF FF FF" \
           "test_chknonzero|01 00 01 00 01 01 00 01 00 00 BB CC AA" \
           "test_opcode_execution|42 7F 33 00 AB CD 30 15 0F F3 55 80 20 02 C0 06 09 10 1F 99 77 01 01 01 01 01 01 EE 5A BB 01 BB AA" \
           "test_zpcall_asm|0F 30 75 E0 93 04 00 AA"; do
    IFS='|' read -r asname asexp <<< "$ast"
    echo "Testing ${asname}_xemu.s45..."
    if $AS "src/test-resources/${asname}_xemu.s45" -o "build/test/${asname}_xemu.prg" >/dev/null 2>&1; then
        run_xemu_test "$asname" "build/test/${asname}_xemu.prg" "4000" $(echo $asexp | wc -w) "$asexp"
    else
        echo "FAIL: ${asname}_xemu.s45 (assembly failed)"
        failed=$((failed + 1))
    fi
done
# the ZP-convention attributes ca45 records for test_zpcall_asm's functions
if $AS -c src/test-resources/test_zpcall_asm_xemu.s45 -o build/test/test_zpcall_asm.o45 >/dev/null 2>&1 &&
   ./bin/nm45 -f build/test/test_zpcall_asm.o45 > build/test/test_zpcall_asm.nm 2>&1 &&
   grep -q "add_chars.*uses:03-04" build/test/test_zpcall_asm.nm &&
   grep -q "add_long_fn.*releases:07-0A" build/test/test_zpcall_asm.nm; then
    echo "SUCCESS: test_zpcall_asm function attributes (.zp_uses, .zp_release)"
    passed=$((passed + 1))
else
    echo "FAIL: test_zpcall_asm function attributes (nm45 -f: add_chars uses:03-04, add_long_fn releases:07-0A)"
    failed=$((failed + 1))
fi

# Test: a parameter or local named as an earlier global array is indexed
# with its own type (#992)
for shmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r shname shflags <<< "$shmode"
    xemu_case "FAIL: test_shadow_array_xemu.c $shname (compilation/linking failed)" "src/test-resources/test_shadow_array_xemu.c" "build/test/test_shadow_array_${shname}_xemu.prg" "$shflags" -- "test_shadow_array_$shname" "build/test/test_shadow_array_${shname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: 1-byte structs and unions moved as one byte (#991)
for s1mode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r s1name s1flags <<< "$s1mode"
    xemu_case "FAIL: test_struct1_xemu.c $s1name (compilation/linking failed)" "src/test-resources/test_struct1_xemu.c" "build/test/test_struct1_${s1name}_xemu.prg" "$s1flags" -- "test_struct1_$s1name" "build/test/test_struct1_${s1name}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: far pointers (#68): T __far *p reads and writes bank 4 and bank 0
# through 32-bit indirect addressing; members, arithmetic, initializers,
# parameters and returns, both conventions
for fpmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r fpname fpflags <<< "$fpmode"
    xemu_case "FAIL: test_far_ptr_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_ptr_xemu.c" "build/test/test_far_ptr_${fpname}_xemu.prg" "$fpflags" -- "test_far_ptr_$fpname" "build/test/test_far_ptr_${fpname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
    # any type through a far pointer (#988): floats, structs copied in and
    # out (a DMA job above 8 bytes), bit-fields, pointers changed in place
    xemu_case "FAIL: test_far_any_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_any_xemu.c" "build/test/test_far_any_${fpname}_xemu.prg" "$fpflags" -- "test_far_any_$fpname" "build/test/test_far_any_${fpname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
    # floats through far pointers by a loop, straight into __float_a /
    # __float_b when the next float operation reads them (#1010)
    xemu_case "FAIL: test_far_float_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_float_xemu.c" "build/test/test_far_float_${fpname}_xemu.prg" "$fpflags" -- "test_far_float_$fpname" "build/test/test_far_float_${fpname}_xemu.prg" "C0C0" 9 "01 02 03 04 05 06 07 08 AA"
    # functions that call themselves in static allocation: the bytes still
    # needed pushed around each self-call (#1013)
    xemu_case "FAIL: test_selfrec_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_selfrec_xemu.c" "build/test/test_selfrec_${fpname}_xemu.prg" "$fpflags" -- "test_selfrec_$fpname" "build/test/test_selfrec_${fpname}_xemu.prg" "C0C0" 13 "01 02 03 04 05 06 07 08 09 0A 0B 0C AA"
    # far and near pointers to pointers (#990): cp __far *pp, char * __far *q,
    # and cp *x with a typedef'd pointer
    xemu_case "FAIL: test_far_ptrptr_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_ptrptr_xemu.c" "build/test/test_far_ptrptr_${fpname}_xemu.prg" "$fpflags" -- "test_far_ptrptr_$fpname" "build/test/test_far_ptrptr_${fpname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    # far accesses at constant offsets (#348): Z from the offset, p + $xx00
    # shared, x + c stored as added, a game's map accessors in attic RAM
    xemu_case "FAIL: test_far_offsets_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_offsets_xemu.c" "build/test/test_far_offsets_${fpname}_xemu.prg" "$fpflags" -- "test_far_offsets_$fpname" "build/test/test_far_offsets_${fpname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    # loops (#1128): while (n--) tested before its update, a global the loop
    # reads and writes kept in a temp, a base-page long stepped in place,
    # consecutive far stores of one value
    xemu_case "FAIL: test_loop_globals_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_loop_globals_xemu.c" "build/test/test_loop_globals_${fpname}_xemu.prg" "$fpflags" -- "test_loop_globals_$fpname" "build/test/test_loop_globals_${fpname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    # far pointers in their 16 MB segment (#1140): p + n leaves byte 3 alone
    # unless -ffar-span / #pragma cc45 far_span; counted loops (while (n--)
    # with the counter in X or Y, tested on the way in)
    xemu_case "FAIL: test_far_seg_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_far_seg_xemu.c" "build/test/test_far_seg_${fpname}_xemu.prg" "$fpflags" -- "test_far_seg_$fpname" "build/test/test_far_seg_${fpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    xemu_case "FAIL: test_far_seg_xemu.c pragma far_span $fpname (compilation/linking failed)" "src/test-resources/test_far_seg_xemu.c" "build/test/test_far_seg_pragma_${fpname}_xemu.prg" "$fpflags -DSPAN" -- "test_far_seg_pragma_$fpname" "build/test/test_far_seg_pragma_${fpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    xemu_case "FAIL: test_far_seg_xemu.c -ffar-span $fpname (compilation/linking failed)" "src/test-resources/test_far_seg_xemu.c" "build/test/test_far_seg_span_${fpname}_xemu.prg" "$fpflags -ffar-span -DSPAN_FLAG" -- "test_far_seg_span_$fpname" "build/test/test_far_seg_span_${fpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    # loop-invariant bytes, counters in X / Y / Z, inc / dec pairs (#1140)
    xemu_case "FAIL: test_loop_inv_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_loop_inv_xemu.c" "build/test/test_loop_inv_${fpname}_xemu.prg" "$fpflags" -- "test_loop_inv_$fpname" "build/test/test_loop_inv_${fpname}_xemu.prg" "C0C0" 3 "01 01 AA"
    xemu_case "FAIL: test_loop_inv_xemu.c -Os $fpname (compilation/linking failed)" "src/test-resources/test_loop_inv_xemu.c" "build/test/test_loop_inv_os_${fpname}_xemu.prg" "$fpflags -Os" -- "test_loop_inv_os_$fpname" "build/test/test_loop_inv_os_${fpname}_xemu.prg" "C0C0" 3 "01 01 AA"
    # constants stored from a register (#1130)
    xemu_case "FAIL: test_const_store_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_const_store_xemu.c" "build/test/test_const_store_${fpname}_xemu.prg" "$fpflags" -- "test_const_store_$fpname" "build/test/test_const_store_${fpname}_xemu.prg" "C0C0" 3 "01 01 AA"
    # ld<r> #k with another register holding k: its stores from that one (#1138)
    xemu_case "FAIL: test_const_store2_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_const_store2_xemu.c" "build/test/test_const_store2_${fpname}_xemu.prg" "$fpflags" -- "test_const_store2_$fpname" "build/test/test_const_store2_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    # stores through a constant address plus an offset: absolute (#1164)
    for osopt in "|" "_os|-Os" "_o0|-O0"; do
        IFS='|' read -r osn osf <<< "$osopt"
        xemu_case "FAIL: test_overlay_store_xemu.c $osf $fpname (compilation/linking failed)" "src/test-resources/test_overlay_store_xemu.c" "build/test/test_overlay_store${osn}_${fpname}_xemu.prg" "$fpflags $osf" -- "test_overlay_store${osn}_$fpname" "build/test/test_overlay_store${osn}_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    done
    # an 8-bit x > / <= a constant as >= / < the next one, edge values (#1168)
    xemu_case "FAIL: test_gt_const_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_gt_const_xemu.c" "build/test/test_gt_const_${fpname}_xemu.prg" "$fpflags" -- "test_gt_const_$fpname" "build/test/test_gt_const_${fpname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
    xemu_case "FAIL: test_gt_const_xemu.c -O0 $fpname (compilation/linking failed)" "src/test-resources/test_gt_const_xemu.c" "build/test/test_gt_const_o0_${fpname}_xemu.prg" "$fpflags -O0" -- "test_gt_const_o0_$fpname" "build/test/test_gt_const_o0_${fpname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
    # 16-bit compares by subtraction, word constants stored from a register,
    # a regparm char in A, string addresses pushed by phw (size follow-ups)
    xemu_case "FAIL: test_cmp_sub_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_cmp_sub_xemu.c" "build/test/test_cmp_sub_${fpname}_xemu.prg" "$fpflags" -- "test_cmp_sub_$fpname" "build/test/test_cmp_sub_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    xemu_case "FAIL: test_cmp_sub_xemu.c -Os $fpname (compilation/linking failed)" "src/test-resources/test_cmp_sub_xemu.c" "build/test/test_cmp_sub_os_${fpname}_xemu.prg" "$fpflags -Os" -- "test_cmp_sub_os_$fpname" "build/test/test_cmp_sub_os_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    # 16-bit x += y with globals: read and stored where they are
    xemu_case "FAIL: test_global_addsub_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_global_addsub_xemu.c" "build/test/test_global_addsub_${fpname}_xemu.prg" "$fpflags" -- "test_global_addsub_$fpname" "build/test/test_global_addsub_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    xemu_case "FAIL: test_global_addsub_xemu.c -Os $fpname (compilation/linking failed)" "src/test-resources/test_global_addsub_xemu.c" "build/test/test_global_addsub_os_${fpname}_xemu.prg" "$fpflags -Os" -- "test_global_addsub_os_$fpname" "build/test/test_global_addsub_os_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    # address arithmetic (#1132): a symbol's address bytes as #<sym / #>sym,
    # p[k + i] as element i of p + k (i + k past 255)
    xemu_case "FAIL: test_addr_fold_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_addr_fold_xemu.c" "build/test/test_addr_fold_${fpname}_xemu.prg" "$fpflags" -- "test_addr_fold_$fpname" "build/test/test_addr_fold_${fpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    # loop conditions with && / || branched on directly (#1131): for and
    # do-while, the right-hand side run only when the left does not decide
    xemu_case "FAIL: test_cond_branch_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_cond_branch_xemu.c" "build/test/test_cond_branch_${fpname}_xemu.prg" "$fpflags" -- "test_cond_branch_$fpname" "build/test/test_cond_branch_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    # code from the bits known to be 0 (#350): byte-wise or/and/xor, adds
    # without impossible carries, far stores of x + c
    xemu_case "FAIL: test_known_bits_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_known_bits_xemu.c" "build/test/test_known_bits_${fpname}_xemu.prg" "$fpflags" -- "test_known_bits_$fpname" "build/test/test_known_bits_${fpname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    # byte division (#352): the 8-bit routine, / and % sharing one divide
    xemu_case "FAIL: test_divmod8_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_divmod8_xemu.c" "build/test/test_divmod8_${fpname}_xemu.prg" "$fpflags" -- "test_divmod8_$fpname" "build/test/test_divmod8_${fpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    # constant add / subtract chains folded (#351, #353); return information
    xemu_case "FAIL: test_const_chain_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_const_chain_xemu.c" "build/test/test_const_chain_${fpname}_xemu.prg" "$fpflags" -- "test_const_chain_$fpname" "build/test/test_const_chain_${fpname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    # near pointers: base-page offsets to __zp variables
    xemu_case "FAIL: test_near_ptr_xemu.c $fpname (compilation/linking failed)" "src/test-resources/test_near_ptr_xemu.c" "build/test/test_near_ptr_${fpname}_xemu.prg" "$fpflags" -- "test_near_ptr_$fpname" "build/test/test_near_ptr_${fpname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: virtual dispatch (every __vt set: locals, globals, statics, arrays,
# nested members), stack and ZP conventions
for vtmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r vtname vtflags <<< "$vtmode"
    echo "Testing test_virtual_xemu.c ($vtname)..."
    xemu_case "FAIL: test_virtual_xemu.c $vtname (compilation/linking failed)" "src/test-resources/test_virtual_xemu.c" "build/test/test_virtual_${vtname}_xemu.prg" "$vtflags" -- "test_virtual_$vtname" "build/test/test_virtual_${vtname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: R_HIGH relocations of "symbol + n" keep the low byte for the carry
echo "Testing test_reloc_carry_xemu.c (high-byte relocation carry)..."
if $CC -c src/test-resources/test_reloc_carry_xemu.c -o build/test/test_reloc_carry.o45 >/dev/null 2>&1 &&
   $AS -c src/test-resources/test_reloc_carry_asm_xemu.s45 -o build/test/test_reloc_carry_asm.o45 >/dev/null 2>&1 &&
   $LD -basic -o build/test/test_reloc_carry_xemu.prg $CRT0 build/test/test_reloc_carry.o45 \
       build/test/test_reloc_carry_asm.o45 $STDLIB >/dev/null 2>&1; then
    run_xemu_test "test_reloc_carry" "build/test/test_reloc_carry_xemu.prg" "C0C0" 4 "01 01 01 AA"
else
    echo "FAIL: test_reloc_carry_xemu.c (build failed)"
    failed=$((failed + 1))
fi

# Test: ca45 simulated instructions and ldq/stq/adcq on relocatable addresses
echo "Testing test_reloc_simops_xemu.c (relocatable operands of simulated/Q instructions)..."
if $CC -c src/test-resources/test_reloc_simops_xemu.c -o build/test/test_reloc_simops.o45 >/dev/null 2>&1 &&
   $AS -c src/test-resources/test_reloc_simops_asm_xemu.s45 -o build/test/test_reloc_simops_asm.o45 >/dev/null 2>&1 &&
   $LD -basic -o build/test/test_reloc_simops_xemu.prg $CRT0 build/test/test_reloc_simops.o45 \
       build/test/test_reloc_simops_asm.o45 $STDLIB >/dev/null 2>&1; then
    run_xemu_test "test_reloc_simops" "build/test/test_reloc_simops_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_reloc_simops_xemu.c (build failed)"
    failed=$((failed + 1))
fi

# Test: ln45 drops library members nothing live references (a weak printf
# that lost to the float one, sprintf pulled only by it); --no-gc keeps them
echo "Testing ln45 dropping unreferenced library members..."
if $CC -c src/test-resources/test_printf_float_xemu.c -o build/test/test_gc_objects.o45 >/dev/null 2>&1 &&
   $LD -basic --print-gc -o build/test/test_gc_objects_xemu.prg $CRT0 build/test/test_gc_objects.o45 $STDLIB \
       > build/test/test_gc_objects.log 2>&1 &&
   $LD -basic --no-gc -o build/test/test_gc_objects_nogc.prg $CRT0 build/test/test_gc_objects.o45 $STDLIB >/dev/null 2>&1 &&
   grep -q "dropped .*(zp_sprintf.o45)" build/test/test_gc_objects.log &&
   [ "$(stat -c %s build/test/test_gc_objects_xemu.prg)" -lt "$(stat -c %s build/test/test_gc_objects_nogc.prg)" ]; then
    run_xemu_test "test_gc_objects" "build/test/test_gc_objects_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: ln45 dropping unreferenced members ($(cat build/test/test_gc_objects.log 2>/dev/null | head -3))"
    failed=$((failed + 1))
fi

# Test: ln45 drops unreachable sections of a sectioned library member
# (a copy of the C conio compiled with -ffunction-sections into a library of
# its own)
echo "Testing test_gc_sections_xemu.c (dropping unused functions)..."
rm -f build/test/test_gc_conio.lib
if $CC -fzpcall -fimplicit-function-declaration -fsigned-default -funsigned-char -ffunction-sections -Ilib/include \
       -c src/test-resources/gc_sample_conio.c -o build/test/test_gc_conio.o45 >/dev/null 2>&1 &&
   ./bin/ar45 c build/test/test_gc_conio.lib build/test/test_gc_conio.o45 >/dev/null 2>&1 &&
   $CC -c src/test-resources/test_gc_sections_xemu.c -o build/test/test_gc_sections.o45 >/dev/null 2>&1 &&
   $LD -basic --print-gc -o build/test/test_gc_sections_xemu.prg lib/build/crt0_zp.o45 build/test/test_gc_sections.o45 \
       build/test/test_gc_conio.lib $STDLIB > build/test/test_gc_sections.log 2>&1 &&
   grep -q "dropped section .*_cprintf " build/test/test_gc_sections.log &&
   grep -q "dropped section .*_clrscr__ar " build/test/test_gc_sections.log &&
   ! grep -q "dropped section .*_gotoxy " build/test/test_gc_sections.log &&
   [ "$(stat -c %s build/test/test_gc_sections_xemu.prg)" -lt 3000 ]; then
    run_xemu_test "test_gc_sections" "build/test/test_gc_sections_xemu.prg" "C0C0" 3 "01 01 AA"
else
    echo "FAIL: test_gc_sections (build, or what was dropped: $(head -3 build/test/test_gc_sections.log 2>/dev/null))"
    failed=$((failed + 1))
fi

# Test: ln45 -d above and below the text; data overlapping the text or the
# BASIC stub is an error
if $CC -c src/test-resources/test_ln45_layout_xemu.c -o build/test/test_ln45_layout.o45 >/dev/null 2>&1; then
    for lymode in "above|-d 8000" "below|-t 3000 -d 2100"; do
        IFS='|' read -r lyname lyflags <<< "$lymode"
        echo "Testing test_ln45_layout_xemu.c (data $lyname the text)..."
        if $LD -basic $lyflags -o "build/test/test_ln45_layout_${lyname}_xemu.prg" $CRT0 \
               build/test/test_ln45_layout.o45 $STDLIB >/dev/null 2>&1; then
            run_xemu_test "test_ln45_layout_$lyname" "build/test/test_ln45_layout_${lyname}_xemu.prg" "C0C0" 3 "01 01 AA"
        else
            echo "FAIL: test_ln45_layout_xemu.c $lyname (link failed)"
            failed=$((failed + 1))
        fi
    done
    for lymode in "overlaps the text segment|-d 2100" "overlaps the BASIC stub|-d 1000"; do
        IFS='|' read -r lymsg lyflags <<< "$lymode"
        if $LD -basic $lyflags -o build/test/test_ln45_layout_err.prg $CRT0 \
               build/test/test_ln45_layout.o45 $STDLIB 2>&1 | grep -q "$lymsg"; then
            echo "PASS: ln45 -basic $lyflags: $lymsg"
            passed=$((passed + 1))
        else
            echo "FAIL: ln45 -basic $lyflags should fail with '$lymsg'"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_ln45_layout_xemu.c (compile failed)"
    failed=$((failed + 1))
fi

# Test: basic45 -- a BASIC 65 program (operators, labels, ON GOTO, DATA,
# escapes) built as is and with --minify, run by BASIC on xemu; and the
# validator's undefined-label error
for bsmode in "plain|" "minify|--minify" "spaces|--preserve-spaces"; do
    IFS='|' read -r bsname bsflags <<< "$bsmode"
    echo "Testing test_basic45_xemu.bas ($bsname)..."
    if ./bin/basic45 --strict $bsflags src/test-resources/test_basic45_xemu.bas \
           -o "build/test/test_basic45_${bsname}_xemu.prg" >/dev/null 2>&1; then
        run_xemu_test "test_basic45_$bsname" "build/test/test_basic45_${bsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_basic45_xemu.bas $bsname (basic45 failed)"
        failed=$((failed + 1))
    fi
done
# basic45: block IF, select, procs with local labels and ' comments, as is and
# with --minify (#598: the generated jumps lost their blank, comment text
# was joined into the code; #603: a hex constant after a keyword; #605: a
# case's statements on its test's line, procs with no GOTO around them)
for bmmode in "plain|" "minify|--minify" "compile|--compile"; do
    IFS='|' read -r bmname bmflags <<< "$bmmode"
    echo "Testing test_basic45_struct_xemu.bas ($bmname)..."
    if ./bin/basic45 --strict $bmflags src/test-resources/test_basic45_struct_xemu.bas \
           -o "build/test/test_basic45_struct_${bmname}_xemu.prg" >/dev/null 2>&1; then
        run_xemu_test "test_basic45_struct_$bmname" "build/test/test_basic45_struct_${bmname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_basic45_struct_xemu.bas $bmname (basic45 failed)"
        failed=$((failed + 1))
    fi
done
# basic45 --convert=basic7 (#368): a BASIC 7.0 listing converted, built and
# run by BASIC 65: PLAY's voices and waits timed in frames; variables, TI, the graphics
# statements, sprite and colour numbers, 40 columns, MOVSPR by distance;angle, RWINDOW(0/1)
echo "Testing test_convert7_xemu.txt (basic45 --convert=basic7)..."
if ./bin/basic45 --convert=basic7 src/test-resources/test_convert7_xemu.txt -o build/test/test_convert7_xemu.bas >/dev/null 2>&1 &&
   ./bin/basic45 build/test/test_convert7_xemu.bas -o build/test/test_convert7_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_convert7" "build/test/test_convert7_xemu.prg" "C0C0" 18 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_convert7_xemu.txt (basic45 --convert or the build failed)"
    failed=$((failed + 1))
fi
# basic45 --convert=basic35: a BASIC 3.5 (Plus/4) listing converted and run by
# BASIC 65: SOUND waiting for its voice and its frequency, TED colours, TI, graphics
echo "Testing test_convert35_xemu.txt (basic45 --convert=basic35)..."
if ./bin/basic45 --convert=basic35 src/test-resources/test_convert35_xemu.txt -o build/test/test_convert35_xemu.bas >/dev/null 2>&1 &&
   ./bin/basic45 build/test/test_convert35_xemu.bas -o build/test/test_convert35_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_convert35" "build/test/test_convert35_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_convert35_xemu.txt (basic45 --convert or the build failed)"
    failed=$((failed + 1))
fi
# basic45 --convert=basic8: a BASIC 8 (C128) listing converted and run by BASIC 65 on a
# 640 x 200 screen: each command's pixels read back by @PIXEL, the window, THEN : (a command
# kept in a REM)
echo "Testing test_convert8_xemu.txt (basic45 --convert=basic8)..."
if ./bin/basic45 --convert=basic8 src/test-resources/test_convert8_xemu.txt -o build/test/test_convert8_xemu.bas >/dev/null 2>&1 &&
   ./bin/basic45 build/test/test_convert8_xemu.bas -o build/test/test_convert8_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_convert8" "build/test/test_convert8_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_convert8_xemu.txt (basic45 --convert or the build failed)"
    failed=$((failed + 1))
fi
# basic45 --convert=simons: a Simons' BASIC (C64) listing converted and run by
# BASIC 65: procedures, loops, functions, ELSE/RCOMP, ON ERROR, CGOTO, PRINT AT,
# the graphics (pixels tested), PAUSE, COLOUR, a sprite moved, the text-screen
# rectangles and scrolls, DESIGN (a character by CHAR DEF, a sprite for MOB SET),
# the SID registers, FLASH by the blink attribute; DUP, LOCAL/GLOBAL, DETECT/CHECK,
# ROT/DRAW, CHAR, BCKGNDS, MUSIC and PLAY
echo "Testing test_simons_xemu.txt (basic45 --convert=simons)..."
if ./bin/basic45 --convert=simons src/test-resources/test_simons_xemu.txt -o build/test/test_simons_xemu.bas >/dev/null 2>&1 &&
   ./bin/basic45 build/test/test_simons_xemu.bas -o build/test/test_simons_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_simons" "build/test/test_simons_xemu.prg" "C0C0" 28 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_simons_xemu.txt (basic45 --convert or the build failed)"
    failed=$((failed + 1))
fi
# basic45 --compile --checks (#369): the program interpreted by BASIC 65 and compiled
# (-O2, -O0, --speed: the RAM float routines) gives the same results:: arithmetic, % variables, functions,
# strings, FOR / NEXT (out of a loop, RETURN in one), ON, IF / ELSE / BEGIN,
# GOSUB, PRINT's layout on the screen, STR$ of numbers
echo "Testing test_basic_compile_xemu.bas (basic45 --compile)..."
BC_EXP="01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile_xemu.bas -o build/test/test_basic_compile_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_xemu.bas -o build/test/test_basic_compile.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile_xemu.bas -o build/test/test_basic_compile_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile_xemu.bas -o build/test/test_basic_compile_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_interpreted" "build/test/test_basic_compile_i.prg" "C0C0" 15 "$BC_EXP"
    run_xemu_test "test_basic_compile" "build/test/test_basic_compile.prg" "C0C0" 15 "$BC_EXP"
    run_xemu_test "test_basic_compile_O0" "build/test/test_basic_compile_O0.prg" "C0C0" 15 "$BC_EXP"
    run_xemu_test "test_basic_compile_speed" "build/test/test_basic_compile_speed.prg" "C0C0" 15 "$BC_EXP"
else
    echo "FAIL: test_basic_compile_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# without --checks a value out of range is not checked: the program goes on
# (CHR$(300) is ?ILLEGAL QUANTITY with --checks, #489)
printf '10 x=300:a$=chr$(x):poke 49344,1\n' > build/test/test_basic_compile_nochk.bas
if ./bin/basic45 --compile build/test/test_basic_compile_nochk.bas -o build/test/test_basic_compile_nochk.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks build/test/test_basic_compile_nochk.bas -o build/test/test_basic_compile_chk.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_nochk" "build/test/test_basic_compile_nochk.prg" "C0C0" 1 "01"
    run_xemu_test "test_basic_compile_chk" "build/test/test_basic_compile_chk.prg" "FD" 2 "0E 00"
else
    echo "FAIL: test_basic_compile_nochk (basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_unchk_xemu.bas: the run time's conversions without their
# range checks (compiled without --checks, #489) give the interpreter's values
BCU_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile_unchk_xemu.bas -o build/test/test_basic_compile_unchk_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_basic_compile_unchk_xemu.bas -o build/test/test_basic_compile_unchk.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_unchk_interpreted" "build/test/test_basic_compile_unchk_i.prg" "C0C0" 8 "$BCU_EXP"
    run_xemu_test "test_basic_compile_unchk" "build/test/test_basic_compile_unchk.prg" "C0C0" 8 "$BCU_EXP"
else
    echo "FAIL: test_basic_compile_unchk_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_dt_xemu.bas: DT$, the date (#636), interpreted and compiled
BCD_EXP="01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile_dt_xemu.bas -o build/test/test_basic_compile_dt_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_basic_compile_dt_xemu.bas -o build/test/test_basic_compile_dt.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_dt_interpreted" "build/test/test_basic_compile_dt_i.prg" "C0C0" 5 "$BCD_EXP"
    run_xemu_test "test_basic_compile_dt" "build/test/test_basic_compile_dt.prg" "C0C0" 5 "$BCD_EXP"
else
    echo "FAIL: test_basic_compile_dt_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_sad_xemu.bas: coordinates (getsad) of constants computed
# when compiled, of integers as they are, of floats at run time (#369)
BCS_EXP="70 01 FF 00 FF 01 2C 00 FD 01 F1 00 01 01 F0 00 0B 01 DC 00 AA"
if ./bin/basic45 src/test-resources/test_basic_compile_sad_xemu.bas -o build/test/test_basic_compile_sad_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_sad_xemu.bas -o build/test/test_basic_compile_sad.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_sad_interpreted" "build/test/test_basic_compile_sad_i.prg" "C0C0" 21 "$BCS_EXP"
    run_xemu_test "test_basic_compile_sad" "build/test/test_basic_compile_sad.prg" "C0C0" 21 "$BCS_EXP"
else
    echo "FAIL: test_basic_compile_sad_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_import_xemu.bas: IMPORT in a program is ?DIRECT MODE ONLY
# (34) when it runs; FREEZER compiles (#369)
if ./bin/basic45 src/test-resources/test_basic_compile_import_xemu.bas -o build/test/test_basic_compile_import_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_import_xemu.bas -o build/test/test_basic_compile_import.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_import_interpreted" "build/test/test_basic_compile_import_i.prg" "C0C0" 3 "01 22 AA"
    run_xemu_test "test_basic_compile_import" "build/test/test_basic_compile_import.prg" "C0C0" 3 "01 22 AA"
else
    echo "FAIL: test_basic_compile_import_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_str_xemu.bas: the string and stack run time's edges
# (basic_str.s45): a string assigned to itself, a concatenation into either
# operand's buffer, LEFT$ / RIGHT$ / MID$ out of range, comparisons of
# prefixes, 255 characters and ?STRING TOO LONG, FOR of a variable already
# looping, DO / EXIT, CLR of string arrays, RETURN out of a FOR loop;
# interpreted, compiled with --checks (-O2, -O0) and without
BCSTR_EXP="01 01 01 01 01 01 01 01 01 01 01 AA"
echo "Testing test_basic_compile_str_xemu.bas (basic45 --compile)..."
if ./bin/basic45 src/test-resources/test_basic_compile_str_xemu.bas -o build/test/test_basic_compile_str_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_str_xemu.bas -o build/test/test_basic_compile_str.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile_str_xemu.bas -o build/test/test_basic_compile_str_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_basic_compile_str_xemu.bas -o build/test/test_basic_compile_str_nochk.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_str_interpreted" "build/test/test_basic_compile_str_i.prg" "C0C0" 12 "$BCSTR_EXP"
    run_xemu_test "test_basic_compile_str" "build/test/test_basic_compile_str.prg" "C0C0" 12 "$BCSTR_EXP"
    run_xemu_test "test_basic_compile_str_O0" "build/test/test_basic_compile_str_O0.prg" "C0C0" 12 "$BCSTR_EXP"
    run_xemu_test "test_basic_compile_str_nochk" "build/test/test_basic_compile_str_nochk.prg" "C0C0" 12 "$BCSTR_EXP"
else
    echo "FAIL: test_basic_compile_str_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_tron_xemu.bas: TRON / TROFF's "[line]" before each
# statement (and the one after THEN / ELSE), MEM (#369): the screen's bytes
BCT_EXP="1B 32 30 1D 1B 32 30 1D 1B 32 30 1D 1B 33 30 1D 1B 33 30 1D 1B 33 30 1D 1B 33 30 1D 1B 34 30 1D 1B 31 30 30 35 1D 1B 31 30 30 35 1D 1B 34 30 1D 20 20 20 20 20 20 20 20 20 20 20 20 AA"
if ./bin/basic45 src/test-resources/test_basic_compile_tron_xemu.bas -o build/test/test_basic_compile_tron_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_tron_xemu.bas -o build/test/test_basic_compile_tron.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_tron_interpreted" "build/test/test_basic_compile_tron_i.prg" "C0C0" 61 "$BCT_EXP"
    run_xemu_test "test_basic_compile_tron" "build/test/test_basic_compile_tron.prg" "C0C0" 61 "$BCT_EXP"
else
    echo "FAIL: test_basic_compile_tron_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# a run-time error ends the compiled program: the exit status is its number (20)
printf '10 x=0:print 1/x:poke 49344,1\n' > build/test/test_basic_compile_err.bas
if ./bin/basic45 --compile --checks build/test/test_basic_compile_err.bas -o build/test/test_basic_compile_err.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_err" "build/test/test_basic_compile_err.prg" "FD" 2 "14 00"
else
    echo "FAIL: test_basic_compile_err (basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile2_xemu.bas: INPUT / GET (keys put in the keyboard buffer),
# DO / LOOP / EXIT, RND / TI / TI$, READ / DATA / RESTORE, counted FOR loops, AND / OR / XOR / shifts / MOD,
# HEX$ / DEC / STRBIN$ / VAL / INSTR, DEF FN, WPOKE / WPEEK / WAIT / POS / SLEEP, POKE lists, far PEEK / POKE,
# BANK; the same four ways
BC2_EXP="01 01 01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile2_xemu.bas -o build/test/test_basic_compile2_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile2_xemu.bas -o build/test/test_basic_compile2.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile2_xemu.bas -o build/test/test_basic_compile2_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile2_xemu.bas -o build/test/test_basic_compile2_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile2_interpreted" "build/test/test_basic_compile2_i.prg" "C0C0" 10 "$BC2_EXP"
    run_xemu_test "test_basic_compile2" "build/test/test_basic_compile2.prg" "C0C0" 10 "$BC2_EXP"
    run_xemu_test "test_basic_compile2_O0" "build/test/test_basic_compile2_O0.prg" "C0C0" 10 "$BC2_EXP"
    run_xemu_test "test_basic_compile2_speed" "build/test/test_basic_compile2_speed.prg" "C0C0" 10 "$BC2_EXP"
else
    echo "FAIL: test_basic_compile2_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# an error after NEXT went back into a line, or after RETURN came back into
# one, names that line ("?DIVISION BY ZERO ERROR IN 10": its "10" on the
# screen at $086B, the message on row 1 after the screen is cleared; built
# with --line-numbers, #483)
printf '10 print chr$(147);:for i=0 to 3:x=1/(i-2)\n20 next\n' > build/test/test_basic_compile_ln1.bas
printf '10 print chr$(147);:gosub 100:x=1/0\n20 end\n100 return\n' > build/test/test_basic_compile_ln2.bas
for ln in ln1 ln2; do
    if ./bin/basic45 --compile --checks --line-numbers build/test/test_basic_compile_$ln.bas -o build/test/test_basic_compile_$ln.prg >/dev/null 2>&1; then
        run_xemu_test "test_basic_compile_$ln" "build/test/test_basic_compile_$ln.prg" "086B" 2 "31 30"
    else
        echo "FAIL: test_basic_compile_$ln (basic45 --compile --checks failed)"
        failed=$((failed + 1))
    fi
done
# test_basic_compile3_xemu.bas: TRAP / RESUME (NEXT, a line, the statement
# again), ER / EL / ERR$; the same four ways
# (EL: built --line-numbers, #483)
BC3_EXP="01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile3_xemu.bas -o build/test/test_basic_compile3_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers src/test-resources/test_basic_compile3_xemu.bas -o build/test/test_basic_compile3.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers -O0 src/test-resources/test_basic_compile3_xemu.bas -o build/test/test_basic_compile3_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers --speed src/test-resources/test_basic_compile3_xemu.bas -o build/test/test_basic_compile3_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile3_interpreted" "build/test/test_basic_compile3_i.prg" "C0C0" 6 "$BC3_EXP"
    run_xemu_test "test_basic_compile3" "build/test/test_basic_compile3.prg" "C0C0" 6 "$BC3_EXP"
    run_xemu_test "test_basic_compile3_O0" "build/test/test_basic_compile3_O0.prg" "C0C0" 6 "$BC3_EXP"
    run_xemu_test "test_basic_compile3_speed" "build/test/test_basic_compile3_speed.prg" "C0C0" 6 "$BC3_EXP"
else
    echo "FAIL: test_basic_compile3_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile4_xemu.bas: OPEN / CLOSE, PRINT#, INPUT#, GET#, CMD, ST
# on a disk (an empty D81 as drive 8, one per run); the same four ways
BC4_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile4_xemu.bas -o build/test/test_basic_compile4_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile4_xemu.bas -o build/test/test_basic_compile4.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile4_xemu.bas -o build/test/test_basic_compile4_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile4_xemu.bas -o build/test/test_basic_compile4_speed.prg >/dev/null 2>&1; then
    for bc4 in i "" O0 speed; do
        bc4n="test_basic_compile4${bc4:+_$bc4}"
        rm -f "build/test/$bc4n.d81"
        if ./bin/disk45 create "build/test/$bc4n.d81" -n "BC4" >/dev/null 2>&1; then
            run_xemu_test "$bc4n" "build/test/$bc4n.prg" "C0C0" 8 "$BC4_EXP" -8 "$PWD/build/test/$bc4n.d81"
        else
            echo "FAIL: $bc4n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile4_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile5_xemu.bas: DOPEN / APPEND / DCLOSE, DS / DS$, their
# errors, on a disk (an empty D81 per run); the same four ways
BC5_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile5_xemu.bas -o build/test/test_basic_compile5_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile5_xemu.bas -o build/test/test_basic_compile5.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile5_xemu.bas -o build/test/test_basic_compile5_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile5_xemu.bas -o build/test/test_basic_compile5_speed.prg >/dev/null 2>&1; then
    for bc5 in i "" O0 speed; do
        bc5n="test_basic_compile5${bc5:+_$bc5}"
        rm -f "build/test/$bc5n.d81"
        if ./bin/disk45 create "build/test/$bc5n.d81" -n "BC5" >/dev/null 2>&1; then
            run_xemu_test "$bc5n" "build/test/$bc5n.prg" "C0C0" 8 "$BC5_EXP" -8 "$PWD/build/test/$bc5n.d81"
        else
            echo "FAIL: $bc5n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile5_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile7_xemu.bas: RENAME, COPY, CONCAT, SCRATCH / ERASE /
# DELETE, COLLECT, DCLEAR, RECORD#, HEADER, BACKUP on a disk (an empty D81
# per run); the same four ways
BC7_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile7_xemu.bas -o build/test/test_basic_compile7_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile7_xemu.bas -o build/test/test_basic_compile7.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile7_xemu.bas -o build/test/test_basic_compile7_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile7_xemu.bas -o build/test/test_basic_compile7_speed.prg >/dev/null 2>&1; then
    for bc7 in i "" O0 speed; do
        bc7n="test_basic_compile7${bc7:+_$bc7}"
        rm -f "build/test/$bc7n.d81"
        if ./bin/disk45 create "build/test/$bc7n.d81" -n "BC7" >/dev/null 2>&1; then
            run_xemu_test "$bc7n" "build/test/$bc7n.prg" "C0C0" 8 "$BC7_EXP" -8 "$PWD/build/test/$bc7n.d81"
        else
            echo "FAIL: $bc7n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile7_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile8_xemu.bas: LINE INPUT# / LINE INPUT, FREAD# / FWRITE#,
# BSAVE / BLOAD / BVERIFY, DIR / CATALOG (W) on a disk (an empty D81 per
# run); the same four ways
BC8_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile8_xemu.bas -o build/test/test_basic_compile8_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile8_xemu.bas -o build/test/test_basic_compile8.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile8_xemu.bas -o build/test/test_basic_compile8_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile8_xemu.bas -o build/test/test_basic_compile8_speed.prg >/dev/null 2>&1; then
    for bc8 in i "" O0 speed; do
        bc8n="test_basic_compile8${bc8:+_$bc8}"
        rm -f "build/test/$bc8n.d81"
        if ./bin/disk45 create "build/test/$bc8n.d81" -n "BC8" >/dev/null 2>&1; then
            run_xemu_test "$bc8n" "build/test/$bc8n.prg" "C0C0" 8 "$BC8_EXP" -8 "$PWD/build/test/$bc8n.d81"
        else
            echo "FAIL: $bc8n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile8_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile_fns_xemu.bas (#693): LOG10, LOG2, HASBIT, RDISK, RSPRSYS on a
# disk (an empty D81 per run); compiled only (xemu's ROM, V920413, lacks all but LOG10)
BCF_EXP="01 01 01 01 01 01 AA"
if ./bin/basic45 --compile --checks src/test-resources/test_basic_compile_fns_xemu.bas -o build/test/test_basic_compile_fns.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile_fns_xemu.bas -o build/test/test_basic_compile_fns_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile_fns_xemu.bas -o build/test/test_basic_compile_fns_speed.prg >/dev/null 2>&1; then
    for bcf in "" O0 speed; do
        bcfn="test_basic_compile_fns${bcf:+_$bcf}"
        rm -f "build/test/$bcfn.d81"
        if ./bin/disk45 create "build/test/$bcfn.d81" -n "BCF" >/dev/null 2>&1; then
            run_xemu_test "$bcfn" "build/test/$bcfn.prg" "C0C0" 7 "$BCF_EXP" -8 "$PWD/build/test/$bcfn.d81"
        else
            echo "FAIL: $bcfn (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile_fns_xemu.bas (basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile9_xemu.bas: SPRITE, SPRCOLOR, MOVSPR (positions, TO,
# angle # speed: moved by the interrupt hook), RSPRITE, RSPCOLOR, RSPPOS,
# SPRSAV, COLLISION, BUMP; the same four ways
BC9_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile9_xemu.bas -o build/test/test_basic_compile9_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile9_xemu.bas -o build/test/test_basic_compile9.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile9_xemu.bas -o build/test/test_basic_compile9_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile9_xemu.bas -o build/test/test_basic_compile9_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile9_interpreted" "build/test/test_basic_compile9_i.prg" "C0C0" 8 "$BC9_EXP"
    run_xemu_test "test_basic_compile9" "build/test/test_basic_compile9.prg" "C0C0" 8 "$BC9_EXP"
    run_xemu_test "test_basic_compile9_O0" "build/test/test_basic_compile9_O0.prg" "C0C0" 8 "$BC9_EXP"
    run_xemu_test "test_basic_compile9_speed" "build/test/test_basic_compile9_speed.prg" "C0C0" 8 "$BC9_EXP"
else
    echo "FAIL: test_basic_compile9_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile10_xemu.bas: FOREGROUND / COLOR, BACKGROUND, BORDER,
# HIGHLIGHT, RCOLOR, CURSOR, RCURSOR, WINDOW, RWINDOW, SPEED / FAST, RSPEED,
# PALETTE COLOR / RESTORE, VSYNC; the same four ways
BC10_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile10_xemu.bas -o build/test/test_basic_compile10_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile10_xemu.bas -o build/test/test_basic_compile10.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile10_xemu.bas -o build/test/test_basic_compile10_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile10_xemu.bas -o build/test/test_basic_compile10_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile10_interpreted" "build/test/test_basic_compile10_i.prg" "C0C0" 8 "$BC10_EXP"
    run_xemu_test "test_basic_compile10" "build/test/test_basic_compile10.prg" "C0C0" 8 "$BC10_EXP"
    run_xemu_test "test_basic_compile10_O0" "build/test/test_basic_compile10_O0.prg" "C0C0" 8 "$BC10_EXP"
    run_xemu_test "test_basic_compile10_speed" "build/test/test_basic_compile10_speed.prg" "C0C0" 8 "$BC10_EXP"
else
    echo "FAIL: test_basic_compile10_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile11_xemu.bas: graphics (SCREEN, PEN, LINE, DOT, BOX,
# DMODE, DPAT, clipping, 640x400, RGRAPHIC, RPEN, RPALETTE, PIXEL); the same
# four ways
BC11_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile11_xemu.bas -o build/test/test_basic_compile11_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile11_xemu.bas -o build/test/test_basic_compile11.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile11_xemu.bas -o build/test/test_basic_compile11_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile11_xemu.bas -o build/test/test_basic_compile11_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile11_interpreted" "build/test/test_basic_compile11_i.prg" "C0C0" 8 "$BC11_EXP"
    run_xemu_test "test_basic_compile11" "build/test/test_basic_compile11.prg" "C0C0" 8 "$BC11_EXP"
    run_xemu_test "test_basic_compile11_O0" "build/test/test_basic_compile11_O0.prg" "C0C0" 8 "$BC11_EXP"
    run_xemu_test "test_basic_compile11_speed" "build/test/test_basic_compile11_speed.prg" "C0C0" 8 "$BC11_EXP"
else
    echo "FAIL: test_basic_compile11_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile12_xemu.bas: CIRCLE, ELLIPSE (sectors, solid), POLYGON
# (solid), PALETTE of a screen; interpreted and -O2 (the graphics run time's
# size leaves -O0 and --speed above $C000 for now)
BC12_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile12_xemu.bas -o build/test/test_basic_compile12_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile12_xemu.bas -o build/test/test_basic_compile12.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile12_interpreted" "build/test/test_basic_compile12_i.prg" "C0C0" 8 "$BC12_EXP"
    run_xemu_test "test_basic_compile12" "build/test/test_basic_compile12.prg" "C0C0" 8 "$BC12_EXP"
else
    echo "FAIL: test_basic_compile12_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile13_xemu.bas: PAINT (modes 0-2), VIEWPORT CLR, GCOPY / CUT /
# PASTE, CHAR (reversed, scaled); interpreted and -O2 (as test 12)
BC13_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile13_xemu.bas -o build/test/test_basic_compile13_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile13_xemu.bas -o build/test/test_basic_compile13.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile13_interpreted" "build/test/test_basic_compile13_i.prg" "C0C0" 8 "$BC13_EXP"
    run_xemu_test "test_basic_compile13" "build/test/test_basic_compile13.prg" "C0C0" 8 "$BC13_EXP"
else
    echo "FAIL: test_basic_compile13_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile14_xemu.bas: SAVEIFF / LOADIFF (320x200x2, 640x400x4, the
# file's bytes, the errors) on an empty D81 as drive 8; interpreted and -O2
BC14_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile14_xemu.bas -o build/test/test_basic_compile14_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile14_xemu.bas -o build/test/test_basic_compile14.prg >/dev/null 2>&1; then
    for bc14 in i ""; do
        bc14n="test_basic_compile14${bc14:+_$bc14}"
        rm -f "build/test/$bc14n.d81"
        if ./bin/disk45 create "build/test/$bc14n.d81" -n "BC14" >/dev/null 2>&1; then
            run_xemu_test "$bc14n" "build/test/$bc14n.prg" "C0C0" 8 "$BC14_EXP" -8 "$PWD/build/test/$bc14n.d81"
        else
            echo "FAIL: $bc14n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile14_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile15_xemu.bas: SYS, RREG, USR, FRE, DMA, EDMA, CLR (all of it, a
# variable, ERR$, TI, ST; in a FOR loop), DEF FN defined again; four ways
BC15_EXP="01 01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile15_xemu.bas -o build/test/test_basic_compile15_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile15_xemu.bas -o build/test/test_basic_compile15.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile15_xemu.bas -o build/test/test_basic_compile15_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile15_xemu.bas -o build/test/test_basic_compile15_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile15_interpreted" "build/test/test_basic_compile15_i.prg" "C0C0" 9 "$BC15_EXP"
    run_xemu_test "test_basic_compile15" "build/test/test_basic_compile15.prg" "C0C0" 9 "$BC15_EXP"
    run_xemu_test "test_basic_compile15_O0" "build/test/test_basic_compile15_O0.prg" "C0C0" 9 "$BC15_EXP"
    run_xemu_test "test_basic_compile15_speed" "build/test/test_basic_compile15_speed.prg" "C0C0" 9 "$BC15_EXP"
else
    echo "FAIL: test_basic_compile15_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile16_xemu.bas: JOY, POT, LPEN (idle: headless xemu has no
# stick, paddle or pen), their ranges, MOUSE ON / OFF, RMOUSE; four ways
BC16_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile16_xemu.bas -o build/test/test_basic_compile16_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile16_xemu.bas -o build/test/test_basic_compile16.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile16_xemu.bas -o build/test/test_basic_compile16_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile16_xemu.bas -o build/test/test_basic_compile16_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile16_interpreted" "build/test/test_basic_compile16_i.prg" "C0C0" 8 "$BC16_EXP"
    run_xemu_test "test_basic_compile16" "build/test/test_basic_compile16.prg" "C0C0" 8 "$BC16_EXP"
    run_xemu_test "test_basic_compile16_O0" "build/test/test_basic_compile16_O0.prg" "C0C0" 8 "$BC16_EXP"
    run_xemu_test "test_basic_compile16_speed" "build/test/test_basic_compile16_speed.prg" "C0C0" 8 "$BC16_EXP"
else
    echo "FAIL: test_basic_compile16_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile17_xemu.bas: PLAY (through the tune player: lengths, voices,
# dots, sharps, L), RPLAY, TEMPO, ENVELOPE, VOL, FILTER, PLAY alone; four ways
BC17_EXP="01 01 01 01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile17_xemu.bas -o build/test/test_basic_compile17_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile17_xemu.bas -o build/test/test_basic_compile17.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile17_xemu.bas -o build/test/test_basic_compile17_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile17_xemu.bas -o build/test/test_basic_compile17_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile17_interpreted" "build/test/test_basic_compile17_i.prg" "C0C0" 11 "$BC17_EXP"
    run_xemu_test "test_basic_compile17" "build/test/test_basic_compile17.prg" "C0C0" 11 "$BC17_EXP"
    run_xemu_test "test_basic_compile17_O0" "build/test/test_basic_compile17_O0.prg" "C0C0" 11 "$BC17_EXP"
    run_xemu_test "test_basic_compile17_speed" "build/test/test_basic_compile17_speed.prg" "C0C0" 11 "$BC17_EXP"
else
    echo "FAIL: test_basic_compile17_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile18_xemu.bas: PRINT USING, FGOTO / FGOSUB, RUN, KEY, DECBIN,
# CHAR DEF, FONT; four ways
BC18_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile18_xemu.bas -o build/test/test_basic_compile18_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile18_xemu.bas -o build/test/test_basic_compile18.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile18_xemu.bas -o build/test/test_basic_compile18_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile18_xemu.bas -o build/test/test_basic_compile18_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile18_interpreted" "build/test/test_basic_compile18_i.prg" "C0C0" 8 "$BC18_EXP"
    run_xemu_test "test_basic_compile18" "build/test/test_basic_compile18.prg" "C0C0" 8 "$BC18_EXP"
    run_xemu_test "test_basic_compile18_O0" "build/test/test_basic_compile18_O0.prg" "C0C0" 8 "$BC18_EXP"
    run_xemu_test "test_basic_compile18_speed" "build/test/test_basic_compile18_speed.prg" "C0C0" 8 "$BC18_EXP"
else
    echo "FAIL: test_basic_compile18_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile19_xemu.bas: TYPE, DISK, LOCK, UNLOCK, MKDIR, SET BIT / CLR BIT,
# SET DEF / VERIFY / DISK, BOOT; an empty D81 as drive 8; four ways
BC19_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile19_xemu.bas -o build/test/test_basic_compile19_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile19_xemu.bas -o build/test/test_basic_compile19.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile19_xemu.bas -o build/test/test_basic_compile19_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile19_xemu.bas -o build/test/test_basic_compile19_speed.prg >/dev/null 2>&1; then
    for bc19 in i "" O0 speed; do
        bc19n="test_basic_compile19${bc19:+_$bc19}"
        rm -f "build/test/$bc19n.d81"
        if ./bin/disk45 create "build/test/$bc19n.d81" -n "BC19" >/dev/null 2>&1; then
            run_xemu_test "$bc19n" "build/test/$bc19n.prg" "C0C0" 8 "$BC19_EXP" -8 "$PWD/build/test/$bc19n.d81"
        else
            echo "FAIL: $bc19n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile19_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile20_xemu.bas: SOUND (durations, sweeps up, down, oscillating;
# the ranges; SOUND CLR; with PLAY); four ways
BC20_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile20_xemu.bas -o build/test/test_basic_compile20_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile20_xemu.bas -o build/test/test_basic_compile20.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile20_xemu.bas -o build/test/test_basic_compile20_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile20_xemu.bas -o build/test/test_basic_compile20_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile20_interpreted" "build/test/test_basic_compile20_i.prg" "C0C0" 8 "$BC20_EXP"
    run_xemu_test "test_basic_compile20" "build/test/test_basic_compile20.prg" "C0C0" 8 "$BC20_EXP"
    run_xemu_test "test_basic_compile20_O0" "build/test/test_basic_compile20_O0.prg" "C0C0" 8 "$BC20_EXP"
    run_xemu_test "test_basic_compile20_speed" "build/test/test_basic_compile20_speed.prg" "C0C0" 8 "$BC20_EXP"
else
    echo "FAIL: test_basic_compile20_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile21_xemu.bas: SPRITE SAVE / LOAD, KEY SAVE / LOAD, MOUNT, CHDIR
# on the SD card, POINTER; an empty D81 as drive 8; four ways
BC21_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile21_xemu.bas -o build/test/test_basic_compile21_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile21_xemu.bas -o build/test/test_basic_compile21.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile21_xemu.bas -o build/test/test_basic_compile21_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile21_xemu.bas -o build/test/test_basic_compile21_speed.prg >/dev/null 2>&1; then
    for bc21 in i "" O0 speed; do
        bc21n="test_basic_compile21${bc21:+_$bc21}"
        rm -f "build/test/$bc21n.d81"
        if ./bin/disk45 create "build/test/$bc21n.d81" -n "BC21" >/dev/null 2>&1; then
            run_xemu_test "$bc21n" "build/test/$bc21n.prg" "C0C0" 8 "$BC21_EXP" -8 "$PWD/build/test/$bc21n.d81"
        else
            echo "FAIL: $bc21n (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_basic_compile21_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile23_xemu.bas: BOOT SYS (drive 8's home sector run: a D81 with
# the sector's code at its start; an empty one: ?BAD DISK); four ways, each disk
if ./bin/basic45 src/test-resources/test_basic_compile23_xemu.bas -o build/test/test_basic_compile23_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile23_xemu.bas -o build/test/test_basic_compile23.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile23_xemu.bas -o build/test/test_basic_compile23_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_basic_compile23_xemu.bas -o build/test/test_basic_compile23_nochk.prg >/dev/null 2>&1; then
    for bc23 in i "" O0 nochk; do
        for bc23d in boot empty; do
            bc23n="test_basic_compile23${bc23:+_$bc23}_$bc23d"
            rm -f "build/test/$bc23n.d81"
            if ./bin/disk45 create "build/test/$bc23n.d81" -n "BC23" >/dev/null 2>&1; then
                bc23x="00 24 01 AA"
                if [ $bc23d = boot ]; then
                    printf '\x4c\x03\x04\xa9\x2a\x8d\x00\x06\x60' |
                        dd of="build/test/$bc23n.d81" bs=1 conv=notrunc 2>/dev/null
                    bc23x="2A 00 01 AA"
                fi
                run_xemu_test "$bc23n" "build/test/test_basic_compile23${bc23:+_$bc23}.prg" "C0C0" 4 "$bc23x" -8 "$PWD/build/test/$bc23n.d81"
            else
                echo "FAIL: $bc23n (disk45 create failed)"
                failed=$((failed + 1))
            fi
        done
    done
else
    echo "FAIL: test_basic_compile23_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile24_xemu.bas: FOR with an integer variable, DEF FN's
# ?TYPE MISMATCH forms, DIM of a scalar, INPUT #1 (a space), TRAP and
# COLLISION with a computed line (#369); the same four ways
BC24_EXP="01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile24_xemu.bas -o build/test/test_basic_compile24_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile24_xemu.bas -o build/test/test_basic_compile24.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile24_xemu.bas -o build/test/test_basic_compile24_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --speed src/test-resources/test_basic_compile24_xemu.bas -o build/test/test_basic_compile24_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile24_interpreted" "build/test/test_basic_compile24_i.prg" "C0C0" 8 "$BC24_EXP"
    run_xemu_test "test_basic_compile24" "build/test/test_basic_compile24.prg" "C0C0" 8 "$BC24_EXP"
    run_xemu_test "test_basic_compile24_O0" "build/test/test_basic_compile24_O0.prg" "C0C0" 8 "$BC24_EXP"
    run_xemu_test "test_basic_compile24_speed" "build/test/test_basic_compile24_speed.prg" "C0C0" 8 "$BC24_EXP"
else
    echo "FAIL: test_basic_compile24_xemu.bas (basic45 or basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile25_xemu.bas: a FOR whose variable has a loop on BASIC's
# stack drops it and the entries above, a counted loop too (#369); EL checked
BC25_EXP="01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile25_xemu.bas -o build/test/test_basic_compile25_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --line-numbers src/test-resources/test_basic_compile25_xemu.bas -o build/test/test_basic_compile25.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --line-numbers -O0 src/test-resources/test_basic_compile25_xemu.bas -o build/test/test_basic_compile25_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --line-numbers --speed src/test-resources/test_basic_compile25_xemu.bas -o build/test/test_basic_compile25_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile25_interpreted" "build/test/test_basic_compile25_i.prg" "C0C0" 5 "$BC25_EXP"
    run_xemu_test "test_basic_compile25" "build/test/test_basic_compile25.prg" "C0C0" 5 "$BC25_EXP"
    run_xemu_test "test_basic_compile25_O0" "build/test/test_basic_compile25_O0.prg" "C0C0" 5 "$BC25_EXP"
    run_xemu_test "test_basic_compile25_speed" "build/test/test_basic_compile25_speed.prg" "C0C0" 5 "$BC25_EXP"
else
    echo "FAIL: test_basic_compile25_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile26_xemu.bas: GOSUB / RETURN through the run time, the string
# functions' and PEEK's arguments and results in registers (#580)
BC26_EXP="01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile26_xemu.bas -o build/test/test_basic_compile26_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_basic_compile26_xemu.bas -o build/test/test_basic_compile26.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_basic_compile26_xemu.bas -o build/test/test_basic_compile26_chk.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_basic_compile26_xemu.bas -o build/test/test_basic_compile26_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --speed src/test-resources/test_basic_compile26_xemu.bas -o build/test/test_basic_compile26_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile26_interpreted" "build/test/test_basic_compile26_i.prg" "C0C0" 7 "$BC26_EXP"
    run_xemu_test "test_basic_compile26" "build/test/test_basic_compile26.prg" "C0C0" 7 "$BC26_EXP"
    run_xemu_test "test_basic_compile26_chk" "build/test/test_basic_compile26_chk.prg" "C0C0" 7 "$BC26_EXP"
    run_xemu_test "test_basic_compile26_O0" "build/test/test_basic_compile26_O0.prg" "C0C0" 7 "$BC26_EXP"
    run_xemu_test "test_basic_compile26_speed" "build/test/test_basic_compile26_speed.prg" "C0C0" 7 "$BC26_EXP"
else
    echo "FAIL: test_basic_compile26_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile27_xemu.bas: the run time's GOSUB and RETURN raise BASIC's
# errors with --checks (#580): ?RETURN WITHOUT GOSUB, a full stack
BC27_EXP="01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile27_xemu.bas -o build/test/test_basic_compile27_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers src/test-resources/test_basic_compile27_xemu.bas -o build/test/test_basic_compile27.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers -O0 src/test-resources/test_basic_compile27_xemu.bas -o build/test/test_basic_compile27_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --line-numbers --speed src/test-resources/test_basic_compile27_xemu.bas -o build/test/test_basic_compile27_speed.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile27_interpreted" "build/test/test_basic_compile27_i.prg" "C0C0" 3 "$BC27_EXP"
    run_xemu_test "test_basic_compile27" "build/test/test_basic_compile27.prg" "C0C0" 3 "$BC27_EXP"
    run_xemu_test "test_basic_compile27_O0" "build/test/test_basic_compile27_O0.prg" "C0C0" 3 "$BC27_EXP"
    run_xemu_test "test_basic_compile27_speed" "build/test/test_basic_compile27_speed.prg" "C0C0" 3 "$BC27_EXP"
else
    echo "FAIL: test_basic_compile27_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile28_xemu.bas: --bank=N, the arrays and the string variables
# in bank 1, 4 or 5 (#580): more than the heap in bank 0 holds, strings freed
BC28_EXP="01 01 01 01 01 01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile28_xemu.bas -o build/test/test_basic_compile28_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=1 src/test-resources/test_basic_compile28_xemu.bas -o build/test/test_basic_compile28_b1.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=4 src/test-resources/test_basic_compile28_xemu.bas -o build/test/test_basic_compile28_b4.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=5 -O0 src/test-resources/test_basic_compile28_xemu.bas -o build/test/test_basic_compile28_b5.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=1 --speed src/test-resources/test_basic_compile28_xemu.bas -o build/test/test_basic_compile28_speed.prg >/dev/null 2>&1; then
    for bc28 in i b1 b4 b5 speed; do
        run_xemu_test "test_basic_compile28_$bc28" "build/test/test_basic_compile28_$bc28.prg" "C0C0" 11 "$BC28_EXP"
    done
else
    echo "FAIL: test_basic_compile28_xemu.bas (basic45 or basic45 --compile --bank failed)"
    failed=$((failed + 1))
fi
# test_basic_compile29_xemu.bas: --bank=N, the heap in the bank (basic_bank.s45):
# strings of every length, blocks freed, split and merged, out of memory
BC29_EXP="01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_basic_compile29_xemu.bas -o build/test/test_basic_compile29_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=1 src/test-resources/test_basic_compile29_xemu.bas -o build/test/test_basic_compile29_b1.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=4 -O0 src/test-resources/test_basic_compile29_xemu.bas -o build/test/test_basic_compile29_b4.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks --bank=5 --speed src/test-resources/test_basic_compile29_xemu.bas -o build/test/test_basic_compile29_b5.prg >/dev/null 2>&1; then
    for bc29 in i b1 b4 b5; do
        run_xemu_test "test_basic_compile29_$bc29" "build/test/test_basic_compile29_$bc29.prg" "C0C0" 6 "$BC29_EXP"
    done
else
    echo "FAIL: test_basic_compile29_xemu.bas (basic45 or basic45 --compile --bank failed)"
    failed=$((failed + 1))
fi
# test_header_id_xemu.bas: HEADER's disk ID with letters and reserved names
# (IAB, I5X, IST, ITI), read back from the directory; interpreted and compiled,
# each on a disk of its own
HID_EXP="01 01 01 01 01 AA"
if ./bin/basic45 src/test-resources/test_header_id_xemu.bas -o build/test/test_header_id_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks src/test-resources/test_header_id_xemu.bas -o build/test/test_header_id.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile --checks -O0 src/test-resources/test_header_id_xemu.bas -o build/test/test_header_id_O0.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_header_id_xemu.bas -o build/test/test_header_id_nochk.prg >/dev/null 2>&1; then
    for hid in i "" O0 nochk; do
        hidn="test_header_id${hid:+_$hid}"
        rm -f "build/test/$hidn.d81"
        if ./bin/disk45 create "build/test/$hidn.d81" -n "HID" >/dev/null 2>&1; then
            run_xemu_test "$hidn" "build/test/$hidn.prg" "C0C0" 6 "$HID_EXP" -8 "$PWD/build/test/$hidn.d81"
        else
            echo "FAIL: $hidn (disk45 create failed)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_header_id_xemu.bas (basic45 or basic45 --compile failed)"
    failed=$((failed + 1))
fi
# test_basic_compile22_xemu.bas: without --line-numbers (the default, #483) EL
# stays 65535 after an error, ER and the trap as with them; compiled only
BC22_EXP="01 01 01 AA"
if ./bin/basic45 --compile --checks src/test-resources/test_basic_compile22_xemu.bas -o build/test/test_basic_compile22.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile22" "build/test/test_basic_compile22.prg" "C0C0" 4 "$BC22_EXP"
else
    echo "FAIL: test_basic_compile22_xemu.bas (basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# test_basic_compile6_xemu.bas: chaining. It (REM PRAGMA EXPORT) DLOADs
# test_basic_compile6b_xemu.bas ("BC6B" on its D81; REM PRAGMA IMPORT, the
# map from --import-map), which checks the variables; LOAD of a missing file
# trapped. Interpreted (the interpreter keeps the variables) and compiled
# -O2, -O0, --speed
BC6_EXP="01 01 01 01 01 AA"
for bc6 in "i|" "|--compile --checks" "O0|--compile --checks -O0" "speed|--compile --checks --speed"; do
    IFS='|' read -r bc6s bc6f <<< "$bc6"
    bc6n="test_basic_compile6${bc6s:+_$bc6s}"
    rm -f "build/test/$bc6n.d81" "build/test/$bc6n.map"
    # shellcheck disable=SC2086
    if ./bin/basic45 $bc6f src/test-resources/test_basic_compile6_xemu.bas -o "build/test/$bc6n.prg" >/dev/null 2>&1 &&
       ./bin/basic45 $bc6f ${bc6f:+--import-map build/test/$bc6n.map} src/test-resources/test_basic_compile6b_xemu.bas \
           -o "build/test/${bc6n}b.prg" >/dev/null 2>&1 &&
       ./bin/disk45 create "build/test/$bc6n.d81" -n "BC6" >/dev/null 2>&1 &&
       ./bin/disk45 add "build/test/$bc6n.d81" "build/test/${bc6n}b.prg" bc6b >/dev/null 2>&1; then
        run_xemu_test "$bc6n" "build/test/$bc6n.prg" "C0C0" 6 "$BC6_EXP" -8 "$PWD/build/test/$bc6n.d81"
    else
        echo "FAIL: $bc6n (basic45, basic45 --compile --checks or disk45 failed)"
        failed=$((failed + 1))
    fi
done
# an array subscript past its DIM: ?BAD SUBSCRIPT (18)
printf '10 dim a(5):a(5)=1:print a(6):poke 49344,1\n' > build/test/test_basic_compile_bs.bas
if ./bin/basic45 --compile --checks build/test/test_basic_compile_bs.bas -o build/test/test_basic_compile_bs.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic_compile_bs" "build/test/test_basic_compile_bs.prg" "FD" 2 "12 00"
else
    echo "FAIL: test_basic_compile_bs (basic45 --compile --checks failed)"
    failed=$((failed + 1))
fi
# basic45 --convert=tsbneo: TSBneo's own forms (IF ... THEN DO / ELSE / DONE, D!PEEK / D!POKE, CLS,
# MEM CLR, INSERT's box, MOB OFF, COLOUR's forms, AT(row, column) before CENTRE / USE, NRM(, $$n, a PROC
# named with a keyword called by its name)
echo "Testing test_tsbneo_xemu.txt (basic45 --convert=tsbneo)..."
if ./bin/basic45 --convert=tsbneo src/test-resources/test_tsbneo_xemu.txt -o build/test/test_tsbneo_xemu.bas >/dev/null 2>&1 &&
   ./bin/basic45 build/test/test_tsbneo_xemu.bas -o build/test/test_tsbneo_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_tsbneo" "build/test/test_tsbneo_xemu.prg" "C0C0" 16 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_tsbneo_xemu.txt (basic45 --convert or the build failed)"
    failed=$((failed + 1))
fi
# basic45 --data-loader (#370): machine code POKEd from DATA lines and SYSed,
# as decimal with a checksum per line and as hex; a mistyped DATA value
# stops the loader before the SYS (the results stay 0)
echo "Testing basic45 --data-loader..."
L=build/test/basic45_loader
mkdir -p "$L"
if ./bin/ca45 -c src/test-resources/basic45_loader/code.s45 -o "$L/code.o45" >/dev/null 2>&1 &&
   ./bin/ln45 -prg -t 7000 -o "$L/code.prg" "$L/code.o45" >/dev/null 2>&1 &&
   ./bin/basic45 --strict --data-loader --checksum "$L/code.prg" -o "$L/dec.prg" >/dev/null 2>&1 &&
   ./bin/basic45 --strict --data-loader --hex "$L/code.prg" -o "$L/hex.prg" >/dev/null 2>&1 &&
   ./bin/basic45 --data-loader --checksum "$L/code.prg" -o "$L/typo.bas" >/dev/null 2>&1 &&
   sed -i 's/^80 data 141,194/80 data 141,195/' "$L/typo.bas" &&
   ./bin/basic45 --strict "$L/typo.bas" -o "$L/typo.prg" >/dev/null 2>&1; then
    run_xemu_test "basic45_loader_dec" "$L/dec.prg" "C0C0" 4 "01 01 01 AA"
    run_xemu_test "basic45_loader_hex" "$L/hex.prg" "C0C0" 4 "01 01 01 AA"
    run_xemu_test "basic45_loader_typo" "$L/typo.prg" "C0C0" 4 "00 00 00 00"
else
    echo "FAIL: basic45 --data-loader (building the loaders failed)"
fi

# basic45: a numbered program; BASIC 65's $CE functions and $FE tokens
# (MOD, LOG10, WPEEK, POINTER, WPOKE, << >>) as the ROM's tables have them
echo "Testing test_basic45_numbered_xemu.bas..."
if ./bin/basic45 --strict src/test-resources/test_basic45_numbered_xemu.bas \
       -o build/test/test_basic45_numbered_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic45_numbered" "build/test/test_basic45_numbered_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
else
    echo "FAIL: test_basic45_numbered_xemu.bas (basic45 failed)"
fi

# basic45 extensions: long names, block if, proc/call, FN (run by BASIC);
# the same program decompiled and rebuilt; --list, --source-map, --disk
echo "Testing test_basic45_features_xemu.bas..."
if ./bin/basic45 --strict src/test-resources/test_basic45_features_xemu.bas \
       -o build/test/test_basic45_features_xemu.prg --source-map build/test/basic45_features.map \
       --disk build/test/basic45_features.d81 --disk-name features --list > build/test/basic45_features.lst 2>&1; then
    run_xemu_test "test_basic45_features" "build/test/test_basic45_features_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
    if ./bin/basic45 --decompile build/test/test_basic45_features_xemu.prg -o build/test/basic45_features_rt.bas &&
       ./bin/basic45 --strict build/test/basic45_features_rt.bas -o build/test/basic45_features_rt.prg &&
       cmp -s build/test/test_basic45_features_xemu.prg build/test/basic45_features_rt.prg; then
        echo "PASS: basic45 --decompile round trip gives the same program"
        passed=$((passed + 1))
    else
        echo "FAIL: basic45 --decompile round trip"
        failed=$((failed + 1))
    fi
    if grep -q "test_basic45_features_xemu.bas:[0-9]* *start: score = 10" build/test/basic45_features.lst &&
       grep -q '"FEATURES"' <(./bin/disk45 list build/test/basic45_features.d81 2>&1) &&
       grep -q "test_basic45_features_xemu.bas" build/test/basic45_features.map; then
        echo "PASS: basic45 --list, --source-map and --disk"
        passed=$((passed + 1))
    else
        echo "FAIL: basic45 --list, --source-map or --disk"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: test_basic45_features_xemu.bas (basic45 failed)"
    failed=$((failed + 1))
fi
rm -f build/test/basic45_features.d81

# basic45 --preserve-spaces: the source's blanks between tokens
printf 'top: print  a ;  "x" : goto   top\n' > build/test/basic45_spaces.bas
if ./bin/basic45 --preserve-spaces build/test/basic45_spaces.bas -o build/test/basic45_spaces.prg 2>/dev/null &&
   xxd -p build/test/basic45_spaces.prg | tr -d '\n' | grep -q "99202041203b2020225822203a208920202031" &&
   ./bin/basic45 build/test/basic45_spaces.bas -o build/test/basic45_spaces.prg 2>/dev/null &&
   xxd -p build/test/basic45_spaces.prg | tr -d '\n' | grep -q "9920413b2258223a892031"; then
    echo "PASS: basic45 --preserve-spaces"
    passed=$((passed + 1))
else
    echo "FAIL: basic45 --preserve-spaces"
    failed=$((failed + 1))
fi

# basic45 string escapes, MEGA65 control codes and ESC sequences included
# (the values as the ROM's screen editor has them: control_vectors, funtab)
printf 'print "{flash}{esc-x}{clear-eos}{$c1}{down}{esc}{lower}{orange}{f9}{f14}{help}{default}{shift-f7}{off}{under-off}{back}"\n' > build/test/basic45_escapes.bas
if ./bin/basic45 --strict build/test/basic45_escapes.bas -o build/test/basic45_escapes.prg 2>/dev/null &&
   xxd -p build/test/basic45_escapes.prg | tr -d '\n' | grep -q "220f1b581b40c1111b0e81101a84068c92821422"; then
    echo "PASS: basic45 string escapes"
    passed=$((passed + 1))
else
    echo "FAIL: basic45 string escapes"
    failed=$((failed + 1))
fi

# basic45 --link: BASIC calling C functions (SYS {name}, a, x, y; RREG)
echo "Testing test_basic45_link_xemu.bas..."
if ./bin/basic45 --strict --link src/test-resources/test_basic45_link_xemu.c \
       src/test-resources/test_basic45_link_xemu.bas -o build/test/test_basic45_link_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic45_link" "build/test/test_basic45_link_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_basic45_link_xemu.bas (basic45 --link failed)"
    failed=$((failed + 1))
fi
# basic45 --link with the C code's data at $C000-$CFFF (#1090): the ROM there
# mapped out on each SYS and in again on each return (BASIC's DOPEN between)
echo "Testing test_basic45_link_c000_xemu.bas..."
rm -f build/test/test_basic45_link_c000.d81
if ./bin/basic45 --strict --link src/test-resources/test_basic45_link_c000_xemu.c \
       src/test-resources/test_basic45_link_c000_xemu.bas -o build/test/test_basic45_link_c000_xemu.prg >/dev/null 2>&1 &&
   ./bin/disk45 create build/test/test_basic45_link_c000.d81 -n "LINKC000" >/dev/null 2>&1; then
    run_xemu_test "test_basic45_link_c000" "build/test/test_basic45_link_c000_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/build/test/test_basic45_link_c000.d81"
else
    echo "FAIL: test_basic45_link_c000_xemu.bas (basic45 --link or disk45 failed)"
    failed=$((failed + 1))
fi
# #656: one bitplane screen drawn by BASIC 65 (LINE, BOX, DOT) and by C's
# <tgi.h> bitplane driver (basic45 --link): the same plane bytes, each side
# reading the other's pixels
echo "Testing test_tgi_bp_basic_xemu.bas (BASIC and C on one bitplane screen)..."
if ./bin/basic45 --strict --link src/test-resources/test_tgi_bp_basic_xemu.c \
       src/test-resources/test_tgi_bp_basic_xemu.bas -o build/test/test_tgi_bp_basic_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_tgi_bp_basic" "build/test/test_tgi_bp_basic_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
else
    echo "FAIL: test_tgi_bp_basic_xemu.bas (basic45 --link failed)"
    failed=$((failed + 1))
fi
# --link-align=1: the code right after the program, not at a page boundary
echo "Testing test_basic45_link_xemu.bas --link-align=1..."
if ./bin/basic45 --strict --link-align=1 --link src/test-resources/test_basic45_link_xemu.c \
       src/test-resources/test_basic45_link_xemu.bas -o build/test/test_basic45_link_a1_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_basic45_link_a1" "build/test/test_basic45_link_a1_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
else
    echo "FAIL: test_basic45_link_xemu.bas --link-align=1 (basic45 --link failed)"
    failed=$((failed + 1))
fi
# #577: compiled procs in an interpreted program (proc ... compiled, call ...
# to v, return <expr>), as is (--minify too) and the whole program --compile'd:
# the same results (--checks: the compiled code's ?ILLEGAL QUANTITY)
for mxmode in "|" "m|--minify" "c|--compile"; do
    IFS='|' read -r mxname mxflags <<< "$mxmode"
    echo "Testing test_basic45_mixed_xemu.bas $mxflags..."
    if ./bin/basic45 --strict --checks $mxflags src/test-resources/test_basic45_mixed_xemu.bas \
           -o build/test/test_basic45_mixed$mxname.prg >/dev/null 2>&1; then
        run_xemu_test "test_basic45_mixed$mxname" "build/test/test_basic45_mixed$mxname.prg" "C0C0" 15 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_basic45_mixed_xemu.bas $mxflags (basic45 failed)"
        failed=$((failed + 1))
    fi
done
# #683: array parameters of compiled procs, read and written in place
for maflags in "" "--minify"; do
    maname=${maflags:+m}
    echo "Testing test_basic45_mixarr_xemu.bas $maflags..."
    if ./bin/basic45 --strict --checks $maflags src/test-resources/test_basic45_mixarr_xemu.bas \
           -o build/test/test_basic45_mixarr$maname.prg >/dev/null 2>&1; then
        run_xemu_test "test_basic45_mixarr$maname" "build/test/test_basic45_mixarr$maname.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_basic45_mixarr_xemu.bas $maflags (basic45 failed)"
        failed=$((failed + 1))
    fi
done
# #685: code overlays in a basic45 --link program (and --compile'd): kept in
# bank 4, run in the program's own area (--overlay-region at a symbol), the
# file put on the disk by basic45; loaded again after the program reuses
# the area. A region too small for the largest overlay: a link error
# (#689: --overlay-no-load, the program BLOADs the file itself, no loader;
# with --overlay-depth=2, the return stack two levels deep)
for bomode in "||ovl" "c|--compile|ovl" "nl|--overlay-no-load --overlay-depth=2|ovlnl" \
              "nlc|--compile --overlay-no-load --overlay-depth=2|ovlnl"; do
    IFS='|' read -r boname boflags bosrc <<< "$bomode"
    bod=build/test/basic45_ovl$boname
    rm -rf $bod; mkdir -p $bod
    echo "Testing test_basic45_${bosrc}_xemu.bas $boflags..."
    if ./bin/basic45 --strict $boflags --link src/test-resources/basic45_ovl/main.c --link src/test-resources/basic45_ovl/cold.c \
           --overlay-store=0x40000-0x4FFFF --overlay-region=_mod_area+512 --disk $bod/bovl.d81 \
           src/test-resources/test_basic45_${bosrc}_xemu.bas -o $bod/bovl.prg >/dev/null 2>&1 && [ -f $bod/bovl.ov1 ]; then
        run_xemu_test "test_basic45_ovl$boname" "$bod/bovl.prg" "C0C0" 7 "01 01 01 01 01 01 AA" -8 "$PWD/$bod/bovl.d81"
    else
        echo "FAIL: test_basic45_${bosrc}_xemu.bas $boflags (basic45 --link with overlays failed)"
        failed=$((failed + 1))
    fi
done
# #689: calls through overlays nested deeper than --overlay-depth=8 (the
# overlay test's 20-level recursion, [3]): the program ends, exit status
# $FFFE (crt0's __abort), after the checks before it passed
echo "Testing code overlays --overlay-depth=8 overflow..."
odd=build/test/overlay_depth
rm -rf $odd; mkdir -p $odd
if $CC -c src/test-resources/overlay/main.c -o $odd/main.o45 >/dev/null 2>&1 &&
   $CC -c src/test-resources/overlay/ovl_a.c -o $odd/ovl_a.o45 >/dev/null 2>&1 &&
   $CC -c src/test-resources/overlay/ovl_b.c -o $odd/ovl_b.o45 >/dev/null 2>&1 &&
   $LD -basic --overlay-depth=8 -o $odd/ovltest.prg $odd/main.o45 $odd/ovl_a.o45 $odd/ovl_b.o45 $STDLIB >/dev/null 2>&1 &&
   ./bin/disk45 create $odd/ovl.d81 -n OVLTEST >/dev/null 2>&1 &&
   ./bin/disk45 add $odd/ovl.d81 $odd/ovltest.ov1 OVLTEST.OV1 >/dev/null 2>&1; then
    run_xemu_test "test_overlay_depth_overflow" "$odd/ovltest.prg" "C0C0" 4 "01 01 01 00" -8 "$PWD/$odd/ovl.d81"
    run_xemu_test "test_overlay_depth_overflow_status" "$odd/ovltest.prg" "00FD" 2 "FE FF" -8 "$PWD/$odd/ovl.d81"
else
    echo "FAIL: code overlays --overlay-depth=8 (build or link failed)"
    failed=$((failed + 1))
fi
# #689: --overlay-no-load with packed files or attic RAM, a depth out of range: errors
for oerr in "--overlay-no-load --pack-overlays|--pack-overlays" "--overlay-no-load --overlay-store=0x8000000|attic RAM" \
            "--overlay-depth=0|--overlay-depth" "--overlay-depth=256|--overlay-depth"; do
    IFS='|' read -r oeflags oemsg <<< "$oerr"
    echo "Testing ln45 $oeflags (an error)..."
    if [ -f $odd/main.o45 ] && ! out=$($LD -basic $oeflags -o $odd/err.prg $odd/main.o45 $odd/ovl_a.o45 $odd/ovl_b.o45 $STDLIB 2>&1) &&
       echo "$out" | grep -q -- "$oemsg"; then
        passed=$((passed + 1))
    else
        echo "FAIL: ln45 $oeflags (not the error: $out)"
        failed=$((failed + 1))
    fi
done
echo "Testing basic45 --overlay-region too small..."
if out=$(./bin/basic45 --link src/test-resources/basic45_ovl/main.c --link src/test-resources/basic45_ovl/cold.c \
             --overlay-region=_mod_area+16 src/test-resources/test_basic45_ovl_xemu.bas -o build/test/basic45_ovl/small.prg 2>&1); then
    echo "FAIL: basic45 --overlay-region too small (linked)"
    failed=$((failed + 1))
elif echo "$out" | grep -q "does not fit in the region"; then
    passed=$((passed + 1))
else
    echo "FAIL: basic45 --overlay-region too small (wrong error: $out)"
    failed=$((failed + 1))
fi
# --compile --link (#369): the same program compiled, its C functions called
# directly, {name} the symbols' addresses, the asm block and incbin linked in
for blmode in "|" "_checks|--checks"; do
    IFS='|' read -r blname blflags <<< "$blmode"
    echo "Testing test_basic45_link_xemu.bas compiled$blname..."
    if ./bin/basic45 --strict --compile $blflags --link src/test-resources/test_basic45_link_xemu.c \
           src/test-resources/test_basic45_link_xemu.bas -o build/test/test_basic45_linkc$blname.prg >/dev/null 2>&1; then
        run_xemu_test "test_basic45_linkc$blname" "build/test/test_basic45_linkc$blname.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_basic45_link_xemu.bas compiled$blname (basic45 --compile --link failed)"
        failed=$((failed + 1))
    fi
done
# basic45 warnings: a variable read but never assigned (a typo), assigned but
# never read, a line that can never run, a proc never called; a hex number's
# letters ($2F8) are not a variable
printf 'top: score = 1 : print scroe : unused = 5 : poke $2f8, 1\n  goto top\n  print "never"\nproc lonely\nendproc\n' \
    > build/test/basic45_warn.bas
./bin/basic45 build/test/basic45_warn.bas -o build/test/basic45_warn.prg > build/test/basic45_warn.log 2>&1
if grep -q "variable SCROE is read but never assigned" build/test/basic45_warn.log &&
   grep -q "variable UNUSED is assigned but never read" build/test/basic45_warn.log &&
   grep -q "basic45_warn.bas:3:1: warning: line 30 can never run" build/test/basic45_warn.log &&
   grep -q "proc lonely is never called" build/test/basic45_warn.log &&
   ! grep -q "variable F8" build/test/basic45_warn.log &&
   ! ./bin/basic45 --strict build/test/basic45_warn.bas -o build/test/basic45_warn.prg >/dev/null 2>&1; then
    echo "PASS: basic45 warnings"
    passed=$((passed + 1))
else
    echo "FAIL: basic45 warnings"
    failed=$((failed + 1))
fi

# basic45 --format: the same program, and formatting again changes nothing;
# --report; --send-cmd
./bin/basic45 --format src/test-resources/test_basic45_features_xemu.bas -o build/test/basic45_fmt.bas
./bin/basic45 --format build/test/basic45_fmt.bas -o build/test/basic45_fmt2.bas
if ./bin/basic45 build/test/basic45_fmt.bas -o build/test/basic45_fmt.prg >/dev/null 2>&1 &&
   cmp -s build/test/basic45_fmt.prg build/test/test_basic45_features_xemu.prg &&
   cmp -s build/test/basic45_fmt.bas build/test/basic45_fmt2.bas &&
   ./bin/basic45 --report src/test-resources/test_basic45_features_xemu.bas -o build/test/basic45_rep.prg |
       grep -q "^Variables .* scalar (of 256" &&
   ./bin/basic45 src/test-resources/test_basic45_features_xemu.bas -o build/test/basic45_rep.prg \
       --send-cmd "cp {prg} build/test/basic45_sent.prg" >/dev/null &&
   cmp -s build/test/basic45_rep.prg build/test/basic45_sent.prg; then
    echo "PASS: basic45 --format, --report, --send-cmd"
    passed=$((passed + 1))
else
    echo "FAIL: basic45 --format, --report or --send-cmd"
    failed=$((failed + 1))
fi

printf 'top: print\n  goto nowhere\n' > build/test/basic45_undef.bas
if ./bin/basic45 build/test/basic45_undef.bas -o build/test/basic45_undef.prg 2>&1 | \
       grep -q "basic45_undef.bas:2:1: error: Undefined label: NOWHERE"; then
    echo "PASS: basic45 reports an undefined label at its line"
    passed=$((passed + 1))
else
    echo "FAIL: basic45 should report 'Undefined label: NOWHERE' at line 2"
    failed=$((failed + 1))
fi

# Test: continue <value> / continue default in a switch, stack and ZP conventions
for scmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r scname scflags <<< "$scmode"
    echo "Testing test_switch_continue_xemu.c ($scname)..."
    xemu_case "FAIL: test_switch_continue_xemu.c $scname (compilation/linking failed)" "src/test-resources/test_switch_continue_xemu.c" "build/test/test_switch_continue_${scname}_xemu.prg" "$scflags" -- "test_switch_continue_$scname" "build/test/test_switch_continue_${scname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: file-scope asm("...") (data, a function, an equate), both conventions
for famode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r faname faflags <<< "$famode"
    echo "Testing test_file_asm_xemu.c ($faname)..."
    xemu_case "FAIL: test_file_asm_xemu.c $faname (compilation/linking failed)" "src/test-resources/test_file_asm_xemu.c" "build/test/test_file_asm_${faname}_xemu.prg" "$faflags" -- "test_file_asm_$faname" "build/test/test_file_asm_${faname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: ln45's SAC overlay (functions never active together share storage), both conventions
for somode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r soname soflags <<< "$somode"
    echo "Testing test_sac_overlay_xemu.c ($soname)..."
    xemu_case "FAIL: test_sac_overlay_xemu.c $soname (compilation/linking failed)" "src/test-resources/test_sac_overlay_xemu.c" "build/test/test_sac_overlay_${soname}_xemu.prg" "$soflags" -- "test_sac_overlay_$soname" "build/test/test_sac_overlay_${soname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: __regparm (first argument in A / A:X), two modules, both conventions
# with and without static allocation
for rpmode in "stack|-fno-zpcall|$STDLIB_STACK" "stack_nosac|-fno-zpcall -fno-staticalloc|$STDLIB_STACK" \
              "zp||$STDLIB" "zp_nosac|-fno-staticalloc|$STDLIB"; do
    IFS='|' read -r rpname rpflags rplib <<< "$rpmode"
    echo "Testing test_regparm_xemu.c ($rpname)..."
    if $CC -c $rpflags src/test-resources/test_regparm_xemu.c -o build/test/test_regparm_${rpname}.o45 >/dev/null 2>&1 &&
       $CC -c $rpflags src/test-resources/test_regparm_lib_xemu.c -o build/test/test_regparm_lib_${rpname}.o45 >/dev/null 2>&1 &&
       $LD -basic -o build/test/test_regparm_${rpname}_xemu.prg $CRT0 build/test/test_regparm_${rpname}.o45 \
           build/test/test_regparm_lib_${rpname}.o45 $rplib >/dev/null 2>&1; then
        run_xemu_test "test_regparm_$rpname" "build/test/test_regparm_${rpname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_regparm_xemu.c $rpname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: file I/O on a disk (an empty D81 as drive 8): fopen w/r/a/wb/rb,
# replace, missing file, EOF, two open files; both conventions
for fimode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r finame fiflags <<< "$fimode"
    echo "Testing test_fileio_xemu.c ($finame)..."
    compile_link_test "src/test-resources/test_fileio_xemu.c" "build/test/test_fileio_${finame}_xemu.prg" "$fiflags"
    if [ $? -eq 0 ] && rm -f "build/test/test_fileio_${finame}.d81" &&
       ./bin/disk45 create "build/test/test_fileio_${finame}.d81" -n "FILEIO" >/dev/null 2>&1; then
        run_xemu_test "test_fileio_$finame" "build/test/test_fileio_${finame}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_fileio_${finame}.d81"
    else
        echo "FAIL: test_fileio_xemu.c $finame (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: disk45 create --dir-sectors (#1082): a file whose chain runs from
# the last free sectors of the disk onto the directory track, and one only
# there, read by the DOS (fopen "r"); both conventions
dsd=build/test/dir_sectors; mkdir -p $dsd
python3 -c "import sys; sys.stdout.buffer.write(bytes((i * 7 + 3) & 255 for i in range(3000)))" > $dsd/dirtrk.seq
printf 'HELLO' > $dsd/small.seq
dsok=1; rm -f $dsd/d.d81
./bin/disk45 create $dsd/d.d81 -n DIRSEC --dir-sectors 4 >/dev/null 2>&1 || dsok=0
head -c $(( (3160 - 5) * 254 )) /dev/zero > $dsd/junk.prg
./bin/disk45 add $dsd/d.d81 $dsd/junk.prg JUNK >/dev/null 2>&1 || dsok=0
./bin/disk45 add $dsd/d.d81 $dsd/dirtrk.seq DIRTRK >/dev/null 2>&1 || dsok=0
./bin/disk45 add $dsd/d.d81 $dsd/small.seq SMALL >/dev/null 2>&1 || dsok=0
dschain=$(./bin/disk45 chain $dsd/d.d81 DIRTRK 2>/dev/null | grep -o '[0-9]*/[0-9]*' | cut -d/ -f1 | sort -n | uniq -c | tr -s ' ' | tr '\n' ';')
# (5 sectors on the last track with room, 7 on track 40)
[[ ";$dschain" =~ \;\ 7\ 40\; ]] && [[ ";$dschain" =~ \;\ 5\ [0-9]+\; ]] || dsok=0
./bin/disk45 chain $dsd/d.d81 SMALL 2>/dev/null | grep -q ' 40/' || dsok=0
for dsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dsname dsflags <<< "$dsmode"
    echo "Testing test_dir_sectors_xemu.c ($dsname)..."
    if [ $dsok = 1 ] && compile_link_test "src/test-resources/test_dir_sectors_xemu.c" "build/test/test_dir_sectors_${dsname}_xemu.prg" "$dsflags"; then
        run_xemu_test "test_dir_sectors_$dsname" "build/test/test_dir_sectors_${dsname}_xemu.prg" "C0C0" 4 "01 01 01 AA" \
            -8 "$PWD/$dsd/d.d81"
    else
        echo "FAIL: test_dir_sectors_xemu.c $dsname (the disk (chain: $dschain) or the build)"
        failed=$((failed + 1))
    fi
done

# Test: fopen("$", "rb") reads the directory as LOAD"$" gives it, "$:a*" only the
# names that match; a write or append mode fails (EINVAL) (#1092); both conventions
for fdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fdname fdflags <<< "$fdmode"
    echo "Testing test_fopen_dir_xemu.c ($fdname)..."
    rm -f "build/test/test_fopen_dir_${fdname}.d81"
    if ./bin/disk45 create "build/test/test_fopen_dir_${fdname}.d81" -n "DIRTEST" >/dev/null 2>&1 &&
       ./bin/disk45 add "build/test/test_fopen_dir_${fdname}.d81" src/test-resources/test_mainargs_nop.s45 ALPHA >/dev/null 2>&1 &&
       ./bin/disk45 add "build/test/test_fopen_dir_${fdname}.d81" src/test-resources/test_mainargs_nop.s45 BETA >/dev/null 2>&1; then
        xemu_case "FAIL: test_fopen_dir_xemu.c $fdname (compilation/linking failed)" "src/test-resources/test_fopen_dir_xemu.c" "build/test/test_fopen_dir_${fdname}_xemu.prg" "$fdflags" -- "test_fopen_dir_$fdname" "build/test/test_fopen_dir_${fdname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA" -8 "$PWD/build/test/test_fopen_dir_${fdname}.d81"
    else
        echo "FAIL: test_fopen_dir_xemu.c $fdname (its disk: disk45 failed)"
        failed=$((failed + 1))
    fi
done

# Test: $C000-$CFFF as every program's RAM (#1020, #1090): a section's data, a function
# and the stack at $C000-$CFFF, a file written from there and read back
# (the KERNAL's disk code in the ROM mapped out); both conventions, the
# 8-bit stack
for rcmode in "zp|" "stack|-fno-zpcall" "stack8|-DSTACK8"; do
    IFS='|' read -r rcname rcflags <<< "$rcmode"
    echo "Testing test_ram_c000_xemu.c ($rcname)..."
    rm -f "build/test/test_ram_c000_${rcname}.d81"
    if ./bin/disk45 create "build/test/test_ram_c000_${rcname}.d81" -n "RAMC000" >/dev/null 2>&1; then
        xemu_case "FAIL: test_ram_c000_xemu.c $rcname (compilation/linking failed)" "src/test-resources/test_ram_c000_xemu.c" "build/test/test_ram_c000_${rcname}_xemu.prg" "$rcflags" -- "test_ram_c000_$rcname" "build/test/test_ram_c000_${rcname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/build/test/test_ram_c000_${rcname}.d81"
    else
        echo "FAIL: test_ram_c000_xemu.c $rcname (its disk: disk45 failed)"
        failed=$((failed + 1))
    fi
done

# Test: a switch's last case running off its end inside a loop (the branch to
# the switch's end was dropped once branch folding removed its block)
for swmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r swname swflags <<< "$swmode"
    echo "Testing test_switch_fallout_xemu.c ($swname)..."
    xemu_case "FAIL: test_switch_fallout_xemu.c $swname (compilation/linking failed)" "src/test-resources/test_switch_fallout_xemu.c" "build/test/test_switch_fallout_${swname}_xemu.prg" "$swflags" -- "test_switch_fallout_$swname" "build/test/test_switch_fallout_${swname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a[i + c] / a[i - c] folded into a shifted base address (int and
# char elements, a char index, an index changed before the access)
for eomode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r eoname eoflags <<< "$eomode"
    echo "Testing test_elem_offset_xemu.c ($eoname)..."
    xemu_case "FAIL: test_elem_offset_xemu.c $eoname (compilation/linking failed)" "src/test-resources/test_elem_offset_xemu.c" "build/test/test_elem_offset_${eoname}_xemu.prg" "$eoflags" -- "test_elem_offset_$eoname" "build/test/test_elem_offset_${eoname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: dma_copy_far / dma_fill_far (28-bit addresses: chip RAM above
# 64 KB, colour RAM at $FF80000, across a 64 KB boundary)
for dfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dfname dfflags <<< "$dfmode"
    echo "Testing test_dma_far_xemu.c ($dfname)..."
    xemu_case "FAIL: test_dma_far_xemu.c $dfname (compilation/linking failed)" "src/test-resources/test_dma_far_xemu.c" "build/test/test_dma_far_${dfname}_xemu.prg" "$dfflags" -- "test_dma_far_$dfname" "build/test/test_dma_far_${dfname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: far pointers (far_ptr.h / far_ops.h) and dma_controller.h, all
# through DMA; the comma operator in for clauses and macro arguments that
# contain a parameter's name
for fomode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r foname foflags <<< "$fomode"
    echo "Testing test_far_ops_xemu.c ($foname)..."
    xemu_case "FAIL: test_far_ops_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_far_ops_xemu.c" "build/test/test_far_ops_${foname}_xemu.prg" "$foflags" -- "test_far_ops_$foname" "build/test/test_far_ops_${foname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    echo "Testing test_far_attic_xemu.c ($foname)..."
    xemu_case "FAIL: test_far_attic_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_far_attic_xemu.c" "build/test/test_far_attic_${foname}_xemu.prg" "$foflags" -- "test_far_attic_$foname" "build/test/test_far_attic_${foname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
    echo "Testing test_lib_regress_xemu.c ($foname)..."
    xemu_case "FAIL: test_lib_regress_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_lib_regress_xemu.c" "build/test/test_lib_regress_${foname}_xemu.prg" "$foflags" -- "test_lib_regress_$foname" "build/test/test_lib_regress_${foname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    echo "Testing test_parse_fixes_xemu.c ($foname)..."
    xemu_case "FAIL: test_parse_fixes_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_parse_fixes_xemu.c" "build/test/test_parse_fixes_${foname}_xemu.prg" "$foflags" -- "test_parse_fixes_$foname" "build/test/test_parse_fixes_${foname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    echo "Testing test_methods_nested_xemu.c ($foname)..."
    xemu_case "FAIL: test_methods_nested_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_methods_nested_xemu.c" "build/test/test_methods_nested_${foname}_xemu.prg" "$foflags" -- "test_methods_nested_$foname" "build/test/test_methods_nested_${foname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
    echo "Testing test_mulconst_xemu.c ($foname)..."
    xemu_case "FAIL: test_mulconst_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_mulconst_xemu.c" "build/test/test_mulconst_${foname}_xemu.prg" "$foflags" -- "test_mulconst_$foname" "build/test/test_mulconst_${foname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    echo "Testing test_divpow2_xemu.c ($foname)..."
    xemu_case "FAIL: test_divpow2_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_divpow2_xemu.c" "build/test/test_divpow2_${foname}_xemu.prg" "$foflags" -- "test_divpow2_$foname" "build/test/test_divpow2_${foname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    echo "Testing test_smallarray_xemu.c ($foname)..."
    xemu_case "FAIL: test_smallarray_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_smallarray_xemu.c" "build/test/test_smallarray_${foname}_xemu.prg" "$foflags" -- "test_smallarray_$foname" "build/test/test_smallarray_${foname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    echo "Testing test_cmpvalue_xemu.c ($foname)..."
    xemu_case "FAIL: test_cmpvalue_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_cmpvalue_xemu.c" "build/test/test_cmpvalue_${foname}_xemu.prg" "$foflags" -- "test_cmpvalue_$foname" "build/test/test_cmpvalue_${foname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    echo "Testing test_inplace_xemu.c ($foname)..."
    xemu_case "FAIL: test_inplace_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_inplace_xemu.c" "build/test/test_inplace_${foname}_xemu.prg" "$foflags" -- "test_inplace_$foname" "build/test/test_inplace_${foname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    echo "Testing test_intn_native_xemu.c ($foname)..."
    xemu_case "FAIL: test_intn_native_xemu.c $foname (compilation/linking failed)" "src/test-resources/test_intn_native_xemu.c" "build/test/test_intn_native_${foname}_xemu.prg" "$foflags" -- "test_intn_native_$foname" "build/test/test_intn_native_${foname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the forth example's test script with the stack convention and no
# static allocation: ca45's tail-dedup reused a label name in a later
# optimizer round, so exec()'s epilogue jumped into fail()'s code
# (examples/ is a git submodule, #934: skipped when it is not checked out)
if [ -f examples/c/forth/main.c ]; then
    echo "Testing examples/c/forth (stack, -fno-staticalloc)..."
    xemu_case "FAIL: examples/c/forth stack/no-SAC (compilation/linking failed)" "examples/c/forth/main.c" "build/test/test_forth_stack_nosac_xemu.prg" "-fno-zpcall -fno-staticalloc -DFORTH_TEST" -- "test_forth_stack_nosac" "build/test/test_forth_stack_nosac_xemu.prg" "C0C0" 22 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
else
    echo "SKIP: examples/c/forth (examples/ is empty: git submodule update --init examples)"
fi

# Test: <float.h> constants (exact bytes, epsilon, underflow), complex * and
# / of two complex values, __real__/__imag__, operators on temporaries
for flmode in "stack|-fno-zpcall" "zp|" "fast|-ffast-float"; do
    IFS='|' read -r flname flflags <<< "$flmode"
    echo "Testing test_float_limits_xemu.c ($flname)..."
    xemu_case "FAIL: test_float_limits_xemu.c $flname (compilation/linking failed)" "src/test-resources/test_float_limits_xemu.c" "build/test/test_float_limits_${flname}_xemu.prg" "$flflags" -- "test_float_limits_$flname" "build/test/test_float_limits_${flname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: sscanf, vsnprintf, vfprintf (a file on drive 8), perror (the screen
# row), getchar (the KERNAL keyboard buffer); both conventions
for s2mode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r s2name s2flags <<< "$s2mode"
    echo "Testing test_stdio2_xemu.c ($s2name)..."
    compile_link_test "src/test-resources/test_stdio2_xemu.c" "build/test/test_stdio2_${s2name}_xemu.prg" "$s2flags"
    if [ $? -eq 0 ] && rm -f "build/test/test_stdio2_${s2name}.d81" &&
       ./bin/disk45 create "build/test/test_stdio2_${s2name}.d81" -n "STDIO2" >/dev/null 2>&1; then
        run_xemu_test "test_stdio2_$s2name" "build/test/test_stdio2_${s2name}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_stdio2_${s2name}.d81"
    else
        echo "FAIL: test_stdio2_xemu.c $s2name (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: CBM file I/O (cbm_read/write/seek/tell/eof/status, cbm_drive_status),
# the KERNAL wrappers, the directory, REL error strings; a D81 as drive 8
for cimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ciname ciflags <<< "$cimode"
    echo "Testing test_cbmio_xemu.c ($ciname)..."
    compile_link_test "src/test-resources/test_cbmio_xemu.c" "build/test/test_cbmio_${ciname}_xemu.prg" "$ciflags"
    if [ $? -eq 0 ] && rm -f "build/test/test_cbmio_${ciname}.d81" &&
       ./bin/disk45 create "build/test/test_cbmio_${ciname}.d81" -n "CBMIO" >/dev/null 2>&1; then
        run_xemu_test "test_cbmio_$ciname" "build/test/test_cbmio_${ciname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_cbmio_${ciname}.d81"
    else
        echo "FAIL: test_cbmio_xemu.c $ciname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: fscanf/vfscanf/sscanf %f, setvbuf/setbuf, tmpfile, tmpnam, freopen; a
# D81 as drive 8
for s3mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r s3name s3flags <<< "$s3mode"
    echo "Testing test_stdio3_xemu.c ($s3name)..."
    compile_link_test "src/test-resources/test_stdio3_xemu.c" "build/test/test_stdio3_${s3name}_xemu.prg" "$s3flags"
    if [ $? -eq 0 ] && rm -f "build/test/test_stdio3_${s3name}.d81" &&
       ./bin/disk45 create "build/test/test_stdio3_${s3name}.d81" -n "STDIO3" >/dev/null 2>&1; then
        run_xemu_test "test_stdio3_$s3name" "build/test/test_stdio3_${s3name}_xemu.prg" "C0C0" 3 "01 01 AA" \
            -8 "$PWD/build/test/test_stdio3_${s3name}.d81"
    else
        echo "FAIL: test_stdio3_xemu.c $s3name (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: fopen "r+"/"w+"/"a+" and fseek/ftell/rewind on a disk; both
# conventions
for fsmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r fsname fsflags <<< "$fsmode"
    echo "Testing test_fileseek_xemu.c ($fsname)..."
    compile_link_test "src/test-resources/test_fileseek_xemu.c" "build/test/test_fileseek_${fsname}_xemu.prg" "$fsflags"
    if [ $? -eq 0 ] && rm -f "build/test/test_fileseek_${fsname}.d81" &&
       ./bin/disk45 create "build/test/test_fileseek_${fsname}.d81" -n "FILESEEK" >/dev/null 2>&1; then
        run_xemu_test "test_fileseek_$fsname" "build/test/test_fileseek_${fsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_fileseek_${fsname}.d81"
    else
        echo "FAIL: test_fileseek_xemu.c $fsname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: the '+' modes without fseek (two channels, stdio_file.c) and with it
# (the file's blocks in place, stdio_update.c); both conventions
for upmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r upname upflags <<< "$upmode"
    for ut in "stdio_seq|01 01 01 01 01 01 AA" "stdio_update|01 01 01 01 01 01 AA"; do
        IFS='|' read -r utname utexp <<< "$ut"
        rm -f "build/test/test_${utname}_${upname}.d81"
        ./bin/disk45 create "build/test/test_${utname}_${upname}.d81" -n "STDIO" >/dev/null 2>&1
        xemu_case "test_${utname}_xemu.c $upname (build failed)" \
            "src/test-resources/test_${utname}_xemu.c" "build/test/test_${utname}_${upname}_xemu.prg" "$upflags" -- \
            "test_${utname}_$upname" "build/test/test_${utname}_${upname}_xemu.prg" "C0C0" 7 "$utexp" \
            -8 "$PWD/build/test/test_${utname}_${upname}.d81"
    done
done

# Test: DOS commands on the command channel: cbm_delete / cbm_rename /
# cbm_format (#762), C's remove() / rename() (#763), names starting with
# '_' / '$' / '#' (#785); REL files through the
# drive (#783) and cbm_rel_truncate (#764); each on a scratch D81
for dmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r dname dflags <<< "$dmode"
    for dt in "dosfile|8|01 01 01 01 01 01 01 AA" "relfile|7|01 01 01 01 01 01 AA"; do
        IFS='|' read -r dtn dtc dtx <<< "$dt"
        echo "Testing test_${dtn}_xemu.c ($dname)..."
        compile_link_test "src/test-resources/test_${dtn}_xemu.c" "build/test/test_${dtn}_${dname}_xemu.prg" "$dflags"
        if [ $? -eq 0 ] && rm -f "build/test/test_${dtn}_${dname}.d81" &&
           ./bin/disk45 create "build/test/test_${dtn}_${dname}.d81" -n "DOSTEST" >/dev/null 2>&1; then
            run_xemu_test "test_${dtn}_$dname" "build/test/test_${dtn}_${dname}_xemu.prg" "C0C0" "$dtc" "$dtx" \
                -8 "$PWD/build/test/test_${dtn}_${dname}.d81"
        else
            echo "FAIL: test_${dtn}_xemu.c $dname (build failed)"
            failed=$((failed + 1))
        fi
    done
done

# Test: __builtin_trap() ends the program (#761): nothing after it, no atexit
# handler or user abort(), exit status $FFFE at $FD/$FE
for tmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r tname tflags <<< "$tmode"
    echo "Testing test_builtin_trap_xemu.c ($tname)..."
    if compile_link_test "src/test-resources/test_builtin_trap_xemu.c" "build/test/test_builtin_trap_${tname}_xemu.prg" "$tflags"; then
        run_xemu_test "test_builtin_trap_$tname" "build/test/test_builtin_trap_${tname}_xemu.prg" "C0C0" 5 "01 01 01 AA 00"
        run_xemu_test "test_builtin_trap_${tname}_status" "build/test/test_builtin_trap_${tname}_xemu.prg" "00FD" 2 "FE FF"
    else
        echo "FAIL: test_builtin_trap_xemu.c $tname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: __assume(e) (#768): code compiled with its facts (bytes read for a
# wide variable, Y-indexed elements, shifts / adds / compares in one byte,
# loops counted from a fact in budgets) does what the same code without them
# does over every value the facts allow; -fassume-check: true facts go on, a
# false one traps (exit status $FFFE, nothing after it)
for amode in "zp|" "stack|-fno-zpcall" "o0|-O0" "os|-Os" "nolto|-fno-lto"; do
    IFS='|' read -r aname aflags <<< "$amode"
    echo "Testing test_assume_xemu.c ($aname)..."
    xemu_case "FAIL: test_assume_xemu.c $aname (compilation/linking failed)" "src/test-resources/test_assume_xemu.c" "build/test/test_assume_${aname}_xemu.prg" "$aflags" -- "test_assume_$aname" "build/test/test_assume_${aname}_xemu.prg" "C000" 10 "01 01 01 01 01 01 01 01 01 AA"
done
for amode in "zp|-fassume-check" "stack|-fassume-check -fno-zpcall" "o0|-fassume-check -O0"; do
    IFS='|' read -r aname aflags <<< "$amode"
    echo "Testing test_assume_check_xemu.c ($aname)..."
    if compile_link_test "src/test-resources/test_assume_check_xemu.c" "build/test/test_assume_check_${aname}_xemu.prg" "$aflags"; then
        run_xemu_test "test_assume_check_$aname" "build/test/test_assume_check_${aname}_xemu.prg" "C0C0" 5 "01 01 01 AA 00"
        run_xemu_test "test_assume_check_${aname}_status" "build/test/test_assume_check_${aname}_xemu.prg" "00FD" 2 "FE FF"
    else
        echo "FAIL: test_assume_check_xemu.c $aname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: a REL file made by disk45 on a D81, used by BASIC 65's DOS (and the
# records BASIC wrote read back by disk45)
echo "Testing test_disk45_rel_xemu.bas..."
rm -f build/test/test_disk45_rel.d81
if ./bin/disk45 create build/test/test_disk45_rel.d81 -n RELTEST >/dev/null 2>&1 &&
   ./bin/disk45 rel-create build/test/test_disk45_rel.d81 scores 20 30 >/dev/null 2>&1 &&
   ./bin/disk45 rel-write build/test/test_disk45_rel.d81 scores 5 '"HELLO"' >/dev/null 2>&1 &&
   ./bin/basic45 --strict src/test-resources/test_disk45_rel_xemu.bas -o build/test/test_disk45_rel_xemu.prg >/dev/null 2>&1; then
    XEMU_SYNC=1 run_xemu_test "test_disk45_rel" "build/test/test_disk45_rel_xemu.prg" "C0C0" 4 "01 01 01 AA" \
        -8 "$PWD/build/test/test_disk45_rel.d81"
    if ./bin/disk45 rel-read build/test/test_disk45_rel.d81 scores 7 2>&1 | grep -q 'Text: "BASIC' &&
       ./bin/disk45 rel-read build/test/test_disk45_rel.d81 scores 40 2>&1 | grep -q 'Text: "FAR' &&
       ./bin/disk45 validate build/test/test_disk45_rel.d81 2>&1 | grep -q 'Status: OK'; then
        echo "PASS: disk45 reads the records BASIC wrote"
        passed=$((passed + 1))
    else
        echo "FAIL: disk45 reading the REL records BASIC wrote"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: test_disk45_rel_xemu.bas (build failed)"
    failed=$((failed + 1))
fi

# Test: DIR of the SD card (unit 12) interpreted and compiled (#369): the same
# screen on a card disk45 makes (three files: 300, 20000 and 10 bytes)
echo "Testing test_dirsd_xemu.bas (DIR U12 interpreted and compiled)..."
DSC=build/test/test_dirsd.img
rm -f "$DSC" build/test/test_dirsd_i.txt build/test/test_dirsd_c.txt
head -c 300 /dev/zero > build/test/test_dirsd_x1.bin
head -c 20000 /dev/zero > build/test/test_dirsd_y2.bin
head -c 10 /dev/zero > build/test/test_dirsd_z3.bin
if ./bin/disk45 sd create "$DSC" 64M --onboarded >/dev/null 2>&1 &&
   ./bin/disk45 sd add "$DSC" build/test/test_dirsd_x1.bin X1.PRG >/dev/null 2>&1 &&
   ./bin/disk45 sd add "$DSC" build/test/test_dirsd_y2.bin Y2.SEQ >/dev/null 2>&1 &&
   ./bin/disk45 sd add "$DSC" build/test/test_dirsd_z3.bin Z3.PRG >/dev/null 2>&1 &&
   ./bin/basic45 src/test-resources/test_dirsd_xemu.bas -o build/test/test_dirsd_i.prg >/dev/null 2>&1 &&
   ./bin/basic45 --compile src/test-resources/test_dirsd_xemu.bas -o build/test/test_dirsd_c.prg >/dev/null 2>&1; then
    xemu_drain
    for dsv in i c; do
        flock "$XJ_DIR/../xemu_disk.lock" timeout 20 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
            -sdimg "$PWD/$DSC" -dumpscreen "build/test/test_dirsd_$dsv.txt" -prg "build/test/test_dirsd_$dsv.prg" </dev/null >/dev/null 2>&1
    done
    # (the listing between the "--" lines: *.seq is Y2 alone, ?1* X1 alone)
    dsseq=$(sed -n '/^--$/,/^--$/p' build/test/test_dirsd_c.txt)
    # (from RUN on: above it the banner's time and the load's size differ)
    if [ -s build/test/test_dirsd_c.txt ] &&
       [ "$(sed -n '/RUN:/,$p' build/test/test_dirsd_i.txt)" = "$(sed -n '/RUN:/,$p' build/test/test_dirsd_c.txt)" ] &&
       grep -q '^    1 "X1.PRG"$' build/test/test_dirsd_c.txt && grep -q '^   78 "Y2.SEQ"$' build/test/test_dirsd_c.txt &&
       grep -q '^    0 "Z3.PRG"$' build/test/test_dirsd_c.txt && echo "$dsseq" | grep -q 'Y2.SEQ' && ! echo "$dsseq" | grep -q 'X1.PRG' &&
       grep -q '^END$' build/test/test_dirsd_c.txt; then
        echo "SUCCESS: DIR U12: the compiled program's screen is the interpreter's"
        passed=$((passed + 1))
    else
        echo "FAIL: DIR U12: the screens differ or entries are missing"
        diff <(sed -n '/RUN:/,$p' build/test/test_dirsd_i.txt) <(sed -n '/RUN:/,$p' build/test/test_dirsd_c.txt) | head -10
        failed=$((failed + 1))
    fi
else
    echo "FAIL: test_dirsd_xemu.bas (disk45 or basic45 failed)"
    failed=$((failed + 1))
fi

# Test: an SD card image made by disk45: xemu boots from it (the ROM from the
# card), BASIC reads and writes the card's MEGA65.D81; disk45 then finds the
# file BASIC wrote. Needs xemu's MEGA65.ROM
XEMU_ROM="${XEMU_PREF_DIR:-$HOME/.local/share/xemu-lgb/mega65}/MEGA65.ROM"   # (the Docker images: $XEMU_PREF_DIR, #99)
if [ -f "$XEMU_ROM" ]; then
    echo "Testing test_disk45_sd_xemu.bas..."
    SDC=build/test/test_disk45_sd.img
    rm -f "$SDC" build/test/test_disk45_sd.d81 build/test/test_disk45_sd_back.d81
    printf 'SDCARD\r' > build/test/test_disk45_sd.seq
    if ./bin/disk45 sd create "$SDC" 64M --onboarded >/dev/null 2>&1 &&
       ./bin/disk45 sd add "$SDC" "$XEMU_ROM" MEGA65.ROM >/dev/null 2>&1 &&
       ./bin/disk45 create build/test/test_disk45_sd.d81 -n SDTEST >/dev/null 2>&1 &&
       ./bin/disk45 add build/test/test_disk45_sd.d81 build/test/test_disk45_sd.seq HELLO >/dev/null 2>&1 &&
       ./bin/disk45 sd add "$SDC" build/test/test_disk45_sd.d81 MEGA65.D81 >/dev/null 2>&1 &&
       ./bin/basic45 --strict src/test-resources/test_disk45_sd_xemu.bas -o build/test/test_disk45_sd_xemu.prg >/dev/null 2>&1; then
        XEMU_SYNC=1 run_xemu_test "test_disk45_sd" "build/test/test_disk45_sd_xemu.prg" "C0C0" 3 "01 01 AA" \
            -sdimg "$PWD/$SDC" -defd81fromsd -romfromsd
        if ./bin/disk45 sd check "$SDC" 2>&1 | grep -q '^OK' &&
           ./bin/disk45 sd extract "$SDC" MEGA65.D81 build/test/test_disk45_sd_back.d81 >/dev/null 2>&1 &&
           ./bin/disk45 list build/test/test_disk45_sd_back.d81 2>&1 | grep -q '"BACK"'; then
            echo "PASS: disk45 finds the file BASIC wrote on the SD card's D81"
            passed=$((passed + 1))
        else
            echo "FAIL: disk45 reading back the SD card's D81"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: test_disk45_sd_xemu.bas (build failed)"
        failed=$((failed + 1))
    fi
else
    echo "SKIP: test_disk45_sd_xemu.bas (no $XEMU_ROM)"
fi

# Test: the string functions on strings longer than 255 bytes (strlen, puts
# and the rest), strcmp's sign; both conventions
for lsmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r lsname lsflags <<< "$lsmode"
    echo "Testing test_long_strings_xemu.c ($lsname)..."
    xemu_case "FAIL: test_long_strings_xemu.c $lsname (compilation/linking failed)" "src/test-resources/test_long_strings_xemu.c" "build/test/test_long_strings_${lsname}_xemu.prg" "$lsflags" -- "test_long_strings_$lsname" "build/test/test_long_strings_${lsname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: char arguments through "..." are promoted to int, both conventions
for vcmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r vcname vcflags <<< "$vcmode"
    echo "Testing test_varargs_char_xemu.c ($vcname)..."
    xemu_case "FAIL: test_varargs_char_xemu.c $vcname (compilation/linking failed)" "src/test-resources/test_varargs_char_xemu.c" "build/test/test_varargs_char_${vcname}_xemu.prg" "$vcflags" -- "test_varargs_char_$vcname" "build/test/test_varargs_char_${vcname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: crt0 fills BSS: 0 by default, $FF with -fbss-fill=$FF (xemu's RAM is
# zero at boot, so only the $FF build shows the fill runs); both conventions
for bfmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r bfname bfflags <<< "$bfmode"
    echo "Testing test_bss_fill_xemu.c ($bfname)..."
    xemu_case "FAIL: test_bss_fill_xemu.c $bfname (compilation/linking failed)" "src/test-resources/test_bss_fill_xemu.c" "build/test/test_bss_fill_${bfname}_xemu.prg" "$bfflags" -- "test_bss_fill_$bfname" "build/test/test_bss_fill_${bfname}_xemu.prg" "C0C0" 7 "00 00 00 00 01 01 AA"
    xemu_case "FAIL: test_bss_fill_xemu.c -fbss-fill=\$FF $bfname (compilation/linking failed)" "src/test-resources/test_bss_fill_xemu.c" "build/test/test_bss_fill_ff_${bfname}_xemu.prg" "$bfflags -fbss-fill=\$FF" -- "test_bss_fill_ff_$bfname" "build/test/test_bss_fill_ff_${bfname}_xemu.prg" "C0C0" 7 "FF FF FF FF 01 01 AA"
done

# Test: ln45 -basic -t ADDR: the code is linked and stored at ADDR (the PRG is
# padded after the SYS stub); 4- and 5-digit SYS addresses
for btaddr in 3000 2710; do
    echo "Testing ln45 -basic -t $btaddr..."
    if $CC -c src/test-resources/test_virtual_xemu.c -o build/test/test_basic_t.o45 >/dev/null 2>&1 &&
       $LD -basic -t $btaddr -o build/test/test_basic_t_${btaddr}.prg $CRT0 build/test/test_basic_t.o45 $STDLIB >/dev/null 2>&1; then
        run_xemu_test "test_basic_t_$btaddr" "build/test/test_basic_t_${btaddr}.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    else
        echo "FAIL: ln45 -basic -t $btaddr (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: a program's own init_features() (weak in crt0) runs before main
for ifmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r ifname ifflags <<< "$ifmode"
    echo "Testing test_init_features_xemu.c ($ifname)..."
    xemu_case "FAIL: test_init_features_xemu.c $ifname (compilation/linking failed)" "src/test-resources/test_init_features_xemu.c" "build/test/test_init_features_${ifname}_xemu.prg" "$ifflags" -- "test_init_features_$ifname" "build/test/test_init_features_${ifname}_xemu.prg" "C0C0" 2 "01 AA"
done

# Test: main(argc, argv) from the BASIC line (RUN ["NAME"] : [REM] a, b, ...),
# typed by xemu's -prgtest; stack and ZP conventions
for mamode in "stack|-fno-zpcall|$STDLIB_STACK" "zp||$STDLIB"; do
    IFS='|' read -r maname maflags malib <<< "$mamode"
    echo "Testing test_mainargs_xemu.c ($maname)..."
    compile_link_test "src/test-resources/test_mainargs_xemu.c" "build/test/test_mainargs_${maname}_xemu.prg" "$maflags"
    if [ $? -eq 0 ]; then
        # plain RUN: argc 1, argv[0] ""
        run_xemu_test "test_mainargs_run_$maname" "build/test/test_mainargs_${maname}_xemu.prg" "C100" 4 "01 7C 4E 00"
        # :REM keeps keywords as text; quotes group; empty arguments; trimmed
        run_xemu_test "test_mainargs_rem_$maname" "build/test/test_mainargs_${maname}_xemu.prg" "C100" 22 \
            "06 7C 48 45 4C 4C 4F 7C 41 2C 20 42 7C 54 4F 20 37 7C 7C 58 7C 4E" \
            -prgtest 'RUN:REM HELLO, "A, B" ,  TO 7 , , X'
        # RUN "NAME" from a disk: argv[0] is the name
        rm -f build/test/test_mainargs.d81
        if ./bin/disk45 create build/test/test_mainargs.d81 -n "ARGS" >/dev/null 2>&1 &&
           ./bin/disk45 write build/test/test_mainargs.d81 "build/test/test_mainargs_${maname}_xemu.prg" ARGS >/dev/null 2>&1 &&
           $AS src/test-resources/test_mainargs_nop.s45 -o build/test/test_mainargs_nop.prg >/dev/null 2>&1; then
            run_xemu_test "test_mainargs_disk_$maname" "build/test/test_mainargs_nop.prg" "C100" 10 \
                "02 41 52 47 53 7C 58 59 7C 4E" \
                -8 "$PWD/build/test/test_mainargs.d81" -prgtest 'RUN "ARGS" : XY'
        else
            echo "FAIL: test_mainargs disk image ($maname)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: test_mainargs_xemu.c $maname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: pointer differences (element counts, signed), stack and ZP conventions
for pdmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r pdname pdflags <<< "$pdmode"
    echo "Testing test_ptrdiff_xemu.c ($pdname)..."
    xemu_case "FAIL: test_ptrdiff_xemu.c $pdname (compilation/linking failed)" "src/test-resources/test_ptrdiff_xemu.c" "build/test/test_ptrdiff_${pdname}_xemu.prg" "$pdflags" -- "test_ptrdiff_$pdname" "build/test/test_ptrdiff_${pdname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: pointer differences with the addresses 32768 bytes or more apart
# (#1238): ints, longs, structs, 2-D rows, near and used; -O2 and -O0
for pfmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0" "stack_O0|-fno-zpcall|-O0"; do
    IFS='|' read -r pfname pfconv pfopt <<< "$pfmode"
    echo "Testing test_ptrdiff_far_xemu.c ($pfname; #1238)..."
    xemu_case "FAIL: test_ptrdiff_far_xemu.c $pfname (compilation/linking failed)" "src/test-resources/test_ptrdiff_far_xemu.c" "build/test/test_ptrdiff_far_${pfname}_xemu.prg" "$pfconv $pfopt" -- "test_ptrdiff_far_$pfname" "build/test/test_ptrdiff_far_${pfname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a volatile read made for its effect alone is made (#1230): CIA 1's
# $DC0D cleared by REG(x);, (void)REG(x);, *p, p[0], a local and a
# parameter pointer, a comma, a member; -O2 and -O0
for vsmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0" "stack_O0|-fno-zpcall|-O0"; do
    IFS='|' read -r vsname vsconv vsopt <<< "$vsmode"
    echo "Testing test_volatile_stmt_xemu.c ($vsname; #1230)..."
    xemu_case "FAIL: test_volatile_stmt_xemu.c $vsname (compilation/linking failed)" "src/test-resources/test_volatile_stmt_xemu.c" "build/test/test_volatile_stmt_${vsname}_xemu.prg" "$vsconv $vsopt" -- "test_volatile_stmt_$vsname" "build/test/test_volatile_stmt_${vsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: <hyppo.h>'s hypervisor calls, and a trap in hand-written assembly
# whose argument load ca45 keeps (#1245)
for hymode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0"; do
    IFS='|' read -r hyname hyconv hyopt <<< "$hymode"
    echo "Testing test_hyppo_xemu.c ($hyname; #1245)..."
    xemu_case "FAIL: test_hyppo_xemu.c $hyname (compilation/linking failed)" "src/test-resources/test_hyppo_xemu.c" "build/test/test_hyppo_${hyname}_xemu.prg" "$hyconv $hyopt" -- "test_hyppo_$hyname" "build/test/test_hyppo_${hyname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: long locals in the base page (#1242): crc32, x op= y, a value from
# both arms of ?:, the long read before its store, as the right operand, in a
# function that makes calls; -O2 and -O0
for llmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0" "stack_O0|-fno-zpcall|-O0"; do
    IFS='|' read -r llname llconv llopt <<< "$llmode"
    echo "Testing test_long_locals_xemu.c ($llname; #1242)..."
    xemu_case "FAIL: test_long_locals_xemu.c $llname (compilation/linking failed)" "src/test-resources/test_long_locals_xemu.c" "build/test/test_long_locals_${llname}_xemu.prg" "$llconv $llopt" -- "test_long_locals_$llname" "build/test/test_long_locals_${llname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: 32-bit conditionals and in-place long operations (#1243): byte-mask
# tests of a long, x op= byte / constant on the long's bytes, a shift then a
# xor in both arms of ?:; -O2 and -O0
for c32mode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0" "stack_O0|-fno-zpcall|-O0"; do
    IFS='|' read -r c32name c32conv c32opt <<< "$c32mode"
    echo "Testing test_cond32_xemu.c ($c32name; #1243)..."
    xemu_case "FAIL: test_cond32_xemu.c $c32name (compilation/linking failed)" "src/test-resources/test_cond32_xemu.c" "build/test/test_cond32_${c32name}_xemu.prg" "$c32conv $c32opt" -- "test_cond32_$c32name" "build/test/test_cond32_${c32name}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a loop filling a byte array with a constant is one memset (#1244)
for lfmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0"; do
    IFS='|' read -r lfname lfconv lfopt <<< "$lfmode"
    echo "Testing test_loop_fill_xemu.c ($lfname; #1244)..."
    xemu_case "FAIL: test_loop_fill_xemu.c $lfname (compilation/linking failed)" "src/test-resources/test_loop_fill_xemu.c" "build/test/test_loop_fill_${lfname}_xemu.prg" "$lfconv $lfopt" -- "test_loop_fill_$lfname" "build/test/test_loop_fill_${lfname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a function in static allocation calling itself: the argument copied
# into its slots, the call past the thunk, only live values saved; a loop's
# invariant scratch store moved out (#1256)
for scmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r scname scconv scopt <<< "$scmode"
    echo "Testing test_self_call_xemu.c ($scname; #1256)..."
    xemu_case "FAIL: test_self_call_xemu.c $scname (compilation/linking failed)" "src/test-resources/test_self_call_xemu.c" "build/test/test_self_call_${scname}_xemu.prg" "$scconv $scopt" -- "test_self_call_$scname" "build/test/test_self_call_${scname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a byte array's index stepped by an invariant and tested against a
# constant: a pointer stepped and tested against &a[K]; the loop as written
# for a step carrying past $FFFF; the index read after the loop (#1244)
for pbmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r pbname pbconv pbopt <<< "$pbmode"
    echo "Testing test_loop_ptr_bound_xemu.c ($pbname; #1244)..."
    xemu_case "FAIL: test_loop_ptr_bound_xemu.c $pbname (compilation/linking failed)" "src/test-resources/test_loop_ptr_bound_xemu.c" "build/test/test_loop_ptr_bound_${pbname}_xemu.prg" "$pbconv $pbopt" -- "test_loop_ptr_bound_$pbname" "build/test/test_loop_ptr_bound_${pbname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a pointer a loop steps, read only as p[j] with j invariant: j's
# offset added to p before the loop; a byte's doubling below 128; j past a
# byte, changed in the loop, stepped before it; p read after it (#1272)
for ifmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_nolto||-O2 -fno-lto"; do
    IFS='|' read -r ifname ifconv ifopt <<< "$ifmode"
    echo "Testing test_loop_index_fold_xemu.c ($ifname; #1272)..."
    xemu_case "FAIL: test_loop_index_fold_xemu.c $ifname (compilation/linking failed)" "src/test-resources/test_loop_index_fold_xemu.c" "build/test/test_loop_index_fold_${ifname}_xemu.prg" "$ifconv $ifopt" -- "test_loop_index_fold_$ifname" "build/test/test_loop_index_fold_${ifname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: 16-bit (and wider) elements through a stepped pointer: a counted
# loop's pointer tested != its end, the loop not kept; one whose start is
# unknown kept for a wrap; a[i]'s address stepped by 2 beside i; a[j - 1]
# beside a[j]; the index's doubling as tay / tya (#1272)
for pwmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_nolto||-O2 -fno-lto" "zp_O0||-O0"; do
    IFS='|' read -r pwname pwconv pwopt <<< "$pwmode"
    echo "Testing test_loop_ptr_wide_xemu.c ($pwname; #1272)..."
    xemu_case "FAIL: test_loop_ptr_wide_xemu.c $pwname (compilation/linking failed)" "src/test-resources/test_loop_ptr_wide_xemu.c" "build/test/test_loop_ptr_wide_${pwname}_xemu.prg" "$pwconv $pwopt" -- "test_loop_ptr_wide_$pwname" "build/test/test_loop_ptr_wide_${pwname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: matmul's size: an element of a row through a pointer by a for-loop
# counter as Y = k * size / lda (p),y; a preheader's counter just set to a
# constant; a long built from bytes read back byte by byte; a byte value
# computed at its store
for mmmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r mmname mmconv mmopt <<< "$mmmode"
    echo "Testing test_matmul_size_xemu.c ($mmname)..."
    xemu_case "FAIL: test_matmul_size_xemu.c $mmname (compilation/linking failed)" "src/test-resources/test_matmul_size_xemu.c" "build/test/test_matmul_size_${mmname}_xemu.prg" "$mmconv $mmopt" -- "test_matmul_size_$mmname" "build/test/test_matmul_size_${mmname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: (*p)[j][i] by two byte for-loop counters as Y = j * row + i * size /
# lda (p),y; a row address hoisted before the inner loop as (p),y's base (#1338)
for ymode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r yname yconv yopt <<< "$ymode"
    echo "Testing test_yindex_2d_xemu.c ($yname; #1338)..."
    xemu_case "FAIL: test_yindex_2d_xemu.c $yname (compilation/linking failed)" "src/test-resources/test_yindex_2d_xemu.c" "build/test/test_yindex_2d_${yname}_xemu.prg" "$yconv $yopt" -- "test_yindex_2d_$yname" "build/test/test_yindex_2d_${yname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a byte's top bit times a constant (AES's xtime) as its sign mask
# and the constant; a signed byte >> 7 without shifts (#1338)
for xmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r xname xconv xopt <<< "$xmode"
    echo "Testing test_xtime_xemu.c ($xname; #1338)..."
    xemu_case "FAIL: test_xtime_xemu.c $xname (compilation/linking failed)" "src/test-resources/test_xtime_xemu.c" "build/test/test_xtime_${xname}_xemu.prg" "$xconv $xopt" -- "test_xtime_$xname" "build/test/test_xtime_${xname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: b[x + j] in a loop, b and x invariant: (b + x)[j] with b + x before
# the loop (#1338: AES's AddRoundKey)
for asmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r asname asconv asopt <<< "$asmode"
    echo "Testing test_addr_split_xemu.c ($asname; #1338)..."
    xemu_case "FAIL: test_addr_split_xemu.c $asname (compilation/linking failed)" "src/test-resources/test_addr_split_xemu.c" "build/test/test_addr_split_${asname}_xemu.prg" "$asconv $asopt" -- "test_addr_split_$asname" "build/test/test_addr_split_${asname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: puff2's bits(): long members through a pointer at offsets up to 252
# (ldz #k / ldq (p),z), an if emptied by inlining (#1345)
for ccmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r ccname ccconv ccopt <<< "$ccmode"
    echo "Testing test_long_member_xemu.c ($ccname; #1345)..."
    xemu_case "FAIL: test_long_member_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_long_member_xemu.c" "build/test/test_long_member_${ccname}_xemu.prg" "$ccconv $ccopt" -- "test_long_member_$ccname" "build/test/test_long_member_${ccname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: a field read and written in a loop kept in a temp for it, stored back
# where the loop may read it through another pointer, loaded again where it
# may write it, stored on every way out (#1351)
for ccmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0" "zp_nsa||-O2 -fno-strict-aliasing"; do
    IFS='|' read -r ccname ccconv ccopt <<< "$ccmode"
    echo "Testing test_scalar_promo_xemu.c ($ccname; #1351)..."
    xemu_case "FAIL: test_scalar_promo_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_scalar_promo_xemu.c" "build/test/test_scalar_promo_${ccname}_xemu.prg" "$ccconv $ccopt" -- "test_scalar_promo_$ccname" "build/test/test_scalar_promo_${ccname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: a byte load read in the xor / and / or / add after it, eor (p),y;
# a constant address still an absolute load (#1345)
for ccmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r ccname ccconv ccopt <<< "$ccmode"
    echo "Testing test_load_op_xemu.c ($ccname; #1345)..."
    xemu_case "FAIL: test_load_op_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_load_op_xemu.c" "build/test/test_load_op_${ccname}_xemu.prg" "$ccconv $ccopt" -- "test_load_op_$ccname" "build/test/test_load_op_${ccname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a byte for-loop counter times a power of two kept a byte where its
# test allows, 16 bits where not (#1345)
for ccmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r ccname ccconv ccopt <<< "$ccmode"
    echo "Testing test_counter_scale_xemu.c ($ccname; #1345)..."
    xemu_case "FAIL: test_counter_scale_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_counter_scale_xemu.c" "build/test/test_counter_scale_${ccname}_xemu.prg" "$ccconv $ccopt" -- "test_counter_scale_$ccname" "build/test/test_counter_scale_${ccname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a constant argument's static copy, a while loop's stepped pointer
# against a constant, loops of at most 4 passes unrolled (#1345)
for ccmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r ccname ccconv ccopt <<< "$ccmode"
    echo "Testing test_const_clone_xemu.c ($ccname; #1345)..."
    xemu_case "FAIL: test_const_clone_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_const_clone_xemu.c" "build/test/test_const_clone_${ccname}_xemu.prg" "$ccconv $ccopt" -- "test_const_clone_$ccname" "build/test/test_const_clone_${ccname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: dispatch's size: sei / cli asm leaves parameters in the parameter
# block; a long's bytes read where it is kept; a pointer call's jsr set
# before its arguments; a long set to a constant byte by byte
for dsmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r dsname dsconv dsopt <<< "$dsmode"
    echo "Testing test_dispatch_size_xemu.c ($dsname)..."
    xemu_case "FAIL: test_dispatch_size_xemu.c $dsname (compilation/linking failed)" "src/test-resources/test_dispatch_size_xemu.c" "build/test/test_dispatch_size_${dsname}_xemu.prg" "$dsconv $dsopt" -- "test_dispatch_size_$dsname" "build/test/test_dispatch_size_${dsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a counted loop's counter alone counted down to 0 at the bottom; a
# bit test then the same shift as the shift's carry; dead stores before a
# 16-bit compare (#1251)
for cdmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_Os||-Os" "zp_O0||-O0"; do
    IFS='|' read -r cdname cdconv cdopt <<< "$cdmode"
    echo "Testing test_loop_count_down_xemu.c ($cdname; #1251)..."
    xemu_case "FAIL: test_loop_count_down_xemu.c $cdname (compilation/linking failed)" "src/test-resources/test_loop_count_down_xemu.c" "build/test/test_loop_count_down_${cdname}_xemu.prg" "$cdconv $cdopt" -- "test_loop_count_down_$cdname" "build/test/test_loop_count_down_${cdname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: __interrupt handlers run on their own base page (__zp_page_isr),
# including after ROM calls, in both calling conventions
for isrmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r isrname isrflags <<< "$isrmode"
    echo "Testing test_isr_page_xemu.c ($isrname)..."
    xemu_case "FAIL: test_isr_page_xemu.c $isrname (compilation/linking failed)" "src/test-resources/test_isr_page_xemu.c" "build/test/test_isr_page_${isrname}_xemu.prg" "$isrflags" -- "test_isr_page_$isrname" "build/test/test_isr_page_${isrname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: an __interrupt handler that multiplies and divides leaves the math
# unit's inputs as the interrupted code had them (#1108), both conventions
for imathmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r imname imflags <<< "$imathmode"
    echo "Testing test_isr_math_xemu.c ($imname)..."
    xemu_case "FAIL: test_isr_math_xemu.c $imname (compilation/linking failed)" "src/test-resources/test_isr_math_xemu.c" "build/test/test_isr_math_${imname}_xemu.prg" "$imflags" -- "test_isr_math_$imname" "build/test/test_isr_math_${imname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: __budget(..., exact) (#773): the code padded so every path takes the
# same time still does the same on every path (NOPs, a branch turned round,
# filler after a return), each convention and with -O0 / -Os
for bxmode in "zp|" "stack|-fno-zpcall" "o0|-O0" "os|-Os"; do
    IFS='|' read -r bxname bxflags <<< "$bxmode"
    echo "Testing test_budget_exact_xemu.c ($bxname)..."
    xemu_case "FAIL: test_budget_exact_xemu.c $bxname (compilation/linking failed)" "src/test-resources/test_budget_exact_xemu.c" "build/test/test_budget_exact_${bxname}_xemu.prg" "$bxflags" -- "test_budget_exact_$bxname" "build/test/test_budget_exact_${bxname}_xemu.prg" "C000" 24 "01 02 03 04 05 06 07 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA"
    xemu_case "FAIL: test_budget_uloop_xemu.c $bxname (compilation/linking failed)" "src/test-resources/test_budget_uloop_xemu.c" "build/test/test_budget_uloop_${bxname}_xemu.prg" "$bxflags" -- "test_budget_uloop_$bxname" "build/test/test_budget_uloop_${bxname}_xemu.prg" "C000" 8 "01 01 01 01 01 01 01 AA"
    xemu_case "FAIL: test_budget_pref_xemu.c $bxname (compilation/linking failed)" "src/test-resources/test_budget_pref_xemu.c" "build/test/test_budget_pref_${bxname}_xemu.prg" "$bxflags" -- "test_budget_pref_$bxname" "build/test/test_budget_pref_${bxname}_xemu.prg" "C000" 7 "01 01 01 01 01 01 AA"
    xemu_case "FAIL: test_budget_steps_xemu.c $bxname (compilation/linking failed)" "src/test-resources/test_budget_steps_xemu.c" "build/test/test_budget_steps_${bxname}_xemu.prg" "$bxflags" -- "test_budget_steps_$bxname" "build/test/test_budget_steps_${bxname}_xemu.prg" "C000" 7 "01 01 01 01 01 01 AA"
done

# Test: __carry (#770): a bool function whose result is the carry flag; its
# returns (constants, compares, another __carry call, a stack frame's
# epilogue) and its callers (a branch, !f(), &&, the value stored), each
# convention, -O0 and -Os
for cymode in "zp|" "stack|-fno-zpcall" "o0|-O0" "os|-Os" "frame|-fno-staticalloc"; do
    IFS='|' read -r cyname cyflags <<< "$cymode"
    echo "Testing test_carry_xemu.c ($cyname)..."
    xemu_case "FAIL: test_carry_xemu.c $cyname (compilation/linking failed)" "src/test-resources/test_carry_xemu.c" "build/test/test_carry_${cyname}_xemu.prg" "$cyflags" -- "test_carry_$cyname" "build/test/test_carry_${cyname}_xemu.prg" "C0C0" 24 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: __regs (#770): a small struct result in A, X, Y, Z; both conventions,
# -O0, -Os and stack frames
for rgmode in "zp|" "stack|-fno-zpcall" "o0|-O0" "os|-Os" "frame|-fno-staticalloc"; do
    IFS='|' read -r rgname rgflags <<< "$rgmode"
    echo "Testing test_regs_xemu.c ($rgname)..."
    xemu_case "FAIL: test_regs_xemu.c $rgname (compilation/linking failed)" "src/test-resources/test_regs_xemu.c" "build/test/test_regs_${rgname}_xemu.prg" "$rgflags" -- "test_regs_$rgname" "build/test/test_regs_${rgname}_xemu.prg" "C0C0" 16 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: variables in instruction operands (#776): pointers a loop indexes
# kept in the accesses' addresses; both conventions, -O0, -Os, -O3, stack
# frames
for ivmode in "zp|" "stack|-fno-zpcall" "o0|-O0" "os|-Os" "o3|-O3" "frame|-fno-staticalloc"; do
    IFS='|' read -r ivname ivflags <<< "$ivmode"
    echo "Testing test_inline_vars_xemu.c ($ivname)..."
    xemu_case "FAIL: test_inline_vars_xemu.c $ivname (compilation/linking failed)" "src/test-resources/test_inline_vars_xemu.c" "build/test/test_inline_vars_${ivname}_xemu.prg" "$ivflags" -- "test_inline_vars_$ivname" "build/test/test_inline_vars_${ivname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: bytes in immediates (#776, step 2): a byte a loop only reads in the
# immediates of its reads, stored there where the loop is entered
for iimode in "zp|" "stack|-fno-zpcall" "os|-Os" "o3|-O3" "nolto|-fno-lto"; do
    IFS='|' read -r iiname iiflags <<< "$iimode"
    echo "Testing test_inline_imm_xemu.c ($iiname)..."
    xemu_case "FAIL: test_inline_imm_xemu.c $iiname (compilation/linking failed)" "src/test-resources/test_inline_imm_xemu.c" "build/test/test_inline_imm_${iiname}_xemu.prg" "$iiflags" -- "test_inline_imm_$iiname" "build/test/test_inline_imm_${iiname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: __inline_var (#776, step 3): a byte or pointer the source asks to be
# kept in instruction operands, honoured at -Os and -O1 too; where it cannot
# be, the code as without it
for ivamode in "zp|" "stack|-fno-zpcall" "o0|-O0" "o1|-O1" "os|-Os" "osstack|-Os -fno-zpcall" "nolto|-fno-lto" "stacknolto|-fno-zpcall -fno-lto"; do
    IFS='|' read -r ivaname ivaflags <<< "$ivamode"
    echo "Testing test_inline_var_xemu.c ($ivaname)..."
    xemu_case "FAIL: test_inline_var_xemu.c $ivaname (compilation/linking failed)" "src/test-resources/test_inline_var_xemu.c" "build/test/test_inline_var_${ivaname}_xemu.prg" "$ivaflags" -- "test_inline_var_$ivaname" "build/test/test_inline_var_${ivaname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: txa / cmp #n -> cpx #n (#776) where A is not read after it, and not
# where it is (the counter returned, used in the body, stored after the loop)
for cfmode in "o2|" "os|-Os" "stack|-fno-zpcall" "o3|-O3" "nolto|-Os -fno-lto"; do
    IFS='|' read -r cfname cfflags <<< "$cfmode"
    echo "Testing test_cpx_fold_xemu.c ($cfname)..."
    xemu_case "FAIL: test_cpx_fold_xemu.c $cfname (compilation/linking failed)" "src/test-resources/test_cpx_fold_xemu.c" "build/test/test_cpx_fold_${cfname}_xemu.prg" "$cfflags" -- "test_cpx_fold_$cfname" "build/test/test_cpx_fold_${cfname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a C global named fp doesn't clash with the frame-pointer variable
for fpgmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fpgname fpgflags <<< "$fpgmode"
    echo "Testing test_fp_global_xemu.c ($fpgname)..."
    xemu_case "FAIL: test_fp_global_xemu.c $fpgname (compilation/linking failed)" "src/test-resources/test_fp_global_xemu.c" "build/test/test_fp_global_${fpgname}_xemu.prg" "$fpgflags" -- "test_fp_global_$fpgname" "build/test/test_fp_global_${fpgname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: a file's bytes in an initializer: #include binary (char / word /
# long) and C23 #embed (limit, cc45::offset, prefix, suffix, if_empty,
# __has_embed); the files in src/test-resources/embed/
for emmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r emname emflags <<< "$emmode"
    echo "Testing test_embed_xemu.c ($emname)..."
    xemu_case "FAIL: test_embed_xemu.c $emname (compilation/linking failed)" "src/test-resources/test_embed_xemu.c" "build/test/test_embed_${emname}_xemu.prg" "$emflags" -- "test_embed_$emname" "build/test/test_embed_${emname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: __bit(v, n) / __bits(v, lo, hi) (#204): reads and writes of char,
# int and long operands, compound assignment, ++/--, an operand evaluated
# once, a volatile byte, conditions
for btmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r btname btflags <<< "$btmode"
    echo "Testing test_bits_xemu.c ($btname)..."
    xemu_case "FAIL: test_bits_xemu.c $btname (compilation/linking failed)" "src/test-resources/test_bits_xemu.c" "build/test/test_bits_${btname}_xemu.prg" "$btflags" -- "test_bits_$btname" "build/test/test_bits_${btname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: __jsr / __jsr_raw / __jmp: KERNAL PLOT and CHROUT (through
# __rom_calli) checked in screen RAM, the program's routines with 8-, 16-
# and 32-bit registers and flags, __jmp; and the <cbm.h> wrappers (__jsr
# calls) at run time
for jtest in test_jsr test_cbm; do
    for jmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r jname jflags <<< "$jmode"
        echo "Testing ${jtest}_xemu.c ($jname)..."
        compile_link_test "src/test-resources/${jtest}_xemu.c" "build/test/${jtest}_${jname}_xemu.prg" "$jflags"
        if [ $? -eq 0 ]; then
            if [ $jtest = test_jsr ]; then
                run_xemu_test "${jtest}_$jname" "build/test/${jtest}_${jname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
            else
                run_xemu_test "${jtest}_$jname" "build/test/${jtest}_${jname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
            fi
        else
            echo "FAIL: ${jtest}_xemu.c $jname (compilation/linking failed)"
            failed=$((failed + 1))
        fi
    done
done

# Test: crt0_mega65(_zp).o45 named with the program sets 40 MHz (FAST and
# VFAST), keeping the registers' other bits (#741: a library member never
# replaces crt0's weak _init_features, so the object is linked by name)
for imode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r iname iflags <<< "$imode"
    isrc=lib/crt0_mega65_zp.s45; [ $iname = stack ] && isrc=lib/crt0_mega65.s45
    echo "Testing test_mega65_init_xemu.c ($iname)..."
    if compile_link_test src/test-resources/test_mega65_init_xemu.c "build/test/test_mega65_init_${iname}_xemu.prg" "$iflags" "$isrc"; then
        # the call crt0 makes resolves to the object's _init_features, not
        # crt0's weak rts (the machine is at 40 MHz before crt0 runs, so the
        # run alone cannot tell)
        ilib=lib/build/c45.lib; [ $iname = stack ] && ilib=lib/build/c45_stack.lib
        ./bin/ln45 -basic -M "build/test/test_mega65_init_${iname}.map" -o "build/test/test_mega65_init_${iname}_map.prg" \
            "build/test/test_mega65_init_${iname}_xemu.o45" "build/test/test_mega65_init_${iname}_xemu_$(basename $isrc .s45).o45" $ilib >/dev/null 2>&1
        if grep -E '^  \$[0-9A-F]+  _init_features ' "build/test/test_mega65_init_${iname}.map" | grep -q 'crt0_mega65' &&
           ! grep -E '^  \$[0-9A-F]+  _init_features ' "build/test/test_mega65_init_${iname}.map" | grep -q 'weak'; then
            echo "SUCCESS: test_mega65_init $iname: crt0's _init_features is the named object's"
            passed=$((passed + 1))
        else
            echo "FAIL: test_mega65_init $iname: _init_features is not the named object's"
            failed=$((failed + 1))
        fi
        run_xemu_test "test_mega65_init_$iname" "build/test/test_mega65_init_${iname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_mega65_init_xemu.c $iname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: conversions to _Bool (0 or 1 from int, long, pointer, float, a
# cast, an argument, a return value) and 1-byte stores
for blmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r blname blflags <<< "$blmode"
    echo "Testing test_bool_xemu.c ($blname)..."
    xemu_case "FAIL: test_bool_xemu.c $blname (compilation/linking failed)" "src/test-resources/test_bool_xemu.c" "build/test/test_bool_${blname}_xemu.prg" "$blflags" -- "test_bool_$blname" "build/test/test_bool_${blname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 01"
done
for blmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r blname blflags <<< "$blmode"
    echo "Testing test_bool_ops_xemu.c ($blname)..."
    xemu_case "FAIL: test_bool_ops_xemu.c $blname (compilation/linking failed)" "src/test-resources/test_bool_ops_xemu.c" "build/test/test_bool_ops_${blname}_xemu.prg" "$blflags" -- "test_bool_ops_$blname" "build/test/test_bool_ops_${blname}_xemu.prg" "C0C0" 36 "$(printf '01 %.0s' $(seq 36) | sed 's/ $//')"
done

# Test: the __bit type (#73): file-scope booleans packed 8 to a byte (__zp
# ones in the base page), conversions, struct members (1-bit fields),
# locals and parameters (_Bool)
for btmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r btname btflags <<< "$btmode"
    echo "Testing test_bit_type_xemu.c ($btname)..."
    xemu_case "FAIL: test_bit_type_xemu.c $btname (compilation/linking failed)" "src/test-resources/test_bit_type_xemu.c" "build/test/test_bit_type_${btname}_xemu.prg" "$btflags" -- "test_bit_type_$btname" "build/test/test_bit_type_${btname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: string functions on literals (#78): folded strlen / strcmp /
# strncmp, inline equality compares, strcpy as memcpy; the library's results
for slmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r slname slflags <<< "$slmode"
    echo "Testing test_strlit_xemu.c ($slname)..."
    xemu_case "FAIL: test_strlit_xemu.c $slname (compilation/linking failed)" "src/test-resources/test_strlit_xemu.c" "build/test/test_strlit_${slname}_xemu.prg" "$slflags" -- "test_strlit_$slname" "build/test/test_strlit_${slname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: stridx (#79): the table and __stridx_table (-O2), a small trie
# inline (-O3), the variadic library (candidates in variables), in both
# conventions
for sxmode in "zp|" "stack|-fno-zpcall" "zp_O3|-O3" "stack_O3|-fno-zpcall -O3"; do
    IFS='|' read -r sxname sxflags <<< "$sxmode"
    echo "Testing test_stridx_xemu.c ($sxname)..."
    xemu_case "FAIL: test_stridx_xemu.c $sxname (compilation/linking failed)" "src/test-resources/test_stridx_xemu.c" "build/test/test_stridx_${sxname}_xemu.prg" "$sxflags" -- "test_stridx_$sxname" "build/test/test_stridx_${sxname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: sections (#70): __section variables at the address of their
# #pragma section (screen RAM), initial values copied at startup, statics,
# GCC's section attribute, functions running in a section, in both
# conventions
for scmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r scname scflags <<< "$scmode"
    echo "Testing test_section_xemu.c ($scname)..."
    xemu_case "FAIL: test_section_xemu.c $scname (compilation/linking failed)" "src/test-resources/test_section_xemu.c" "build/test/test_section_${scname}_xemu.prg" "$scflags" -- "test_section_$scname" "build/test/test_section_${scname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: restrict pointer parameters (#77): loads reused (CSE) and hoisted
# out of loops (LICM) only where restrict allows; the same results at -O0
for rsmode in "zp|" "stack|-fno-zpcall" "zp_O0|-O0"; do
    IFS='|' read -r rsname rsflags <<< "$rsmode"
    echo "Testing test_restrict_xemu.c ($rsname)..."
    xemu_case "FAIL: test_restrict_xemu.c $rsname (compilation/linking failed)" "src/test-resources/test_restrict_xemu.c" "build/test/test_restrict_${rsname}_xemu.prg" "$rsflags" -- "test_restrict_$rsname" "build/test/test_restrict_${rsname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: *(T **)e loads a pointer; pointers to structs never defined
for cpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cpname cpflags <<< "$cpmode"
    echo "Testing test_cast_ptrptr_xemu.c ($cpname)..."
    xemu_case "FAIL: test_cast_ptrptr_xemu.c $cpname (compilation/linking failed)" "src/test-resources/test_cast_ptrptr_xemu.c" "build/test/test_cast_ptrptr_${cpname}_xemu.prg" "$cpflags" -- "test_cast_ptrptr_$cpname" "build/test/test_cast_ptrptr_${cpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: CSE keeps variables across stores through pointers and calls only
# when their address is never taken (address taken, kept in a global,
# nested functions, arrays, structs: reloaded)
for csmode in "zp|" "stack|-fno-zpcall" "zp_O0|-O0" "zp_nosac|-fno-staticalloc"; do
    IFS='|' read -r csname csflags <<< "$csmode"
    echo "Testing test_cse_slots_xemu.c ($csname)..."
    xemu_case "FAIL: test_cse_slots_xemu.c $csname (compilation/linking failed)" "src/test-resources/test_cse_slots_xemu.c" "build/test/test_cse_slots_${csname}_xemu.prg" "$csflags" -- "test_cse_slots_$csname" "build/test/test_cse_slots_${csname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: -x, ~x, +x of a signed integer are signed (#338): comparisons,
# >>, / and %, widening to long, a Bresenham step; unary + parses
for nsmode in "zp|" "stack|-fno-zpcall" "zp_O0|-O0"; do
    IFS='|' read -r nsname nsflags <<< "$nsmode"
    echo "Testing test_neg_signed_xemu.c ($nsname)..."
    xemu_case "FAIL: test_neg_signed_xemu.c $nsname (compilation/linking failed)" "src/test-resources/test_neg_signed_xemu.c" "build/test/test_neg_signed_${nsname}_xemu.prg" "$nsflags" -- "test_neg_signed_$nsname" "build/test/test_neg_signed_${nsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: long long results and constants: an integer returned from a long
# long function converted, LL constant expressions folded in 64 bits
for llmode in "zp|" "stack|-fno-zpcall" "zp_O0|-O0"; do
    IFS='|' read -r llname llflags <<< "$llmode"
    echo "Testing test_ll_const_xemu.c ($llname)..."
    xemu_case "FAIL: test_ll_const_xemu.c $llname (compilation/linking failed)" "src/test-resources/test_ll_const_xemu.c" "build/test/test_ll_const_${llname}_xemu.prg" "$llflags" -- "test_ll_const_$llname" "build/test/test_ll_const_${llname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: <rom_ram.h> (#339): the C64 ROM space as RAM -- protected at start,
# writable after romram_enable, protected by romram_protect and at exit
for rrmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r rrname rrflags <<< "$rrmode"
    echo "Testing test_romram_xemu.c ($rrname)..."
    xemu_case "FAIL: test_romram_xemu.c $rrname (compilation/linking failed)" "src/test-resources/test_romram_xemu.c" "build/test/test_romram_${rrname}_xemu.prg" "$rrflags" -- "test_romram_$rrname" "build/test/test_romram_${rrname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: an __interrupt handler that uses __jsr leaves the interrupted
# code's __jsr bytes as they were (__jsr_isr_save / restore); static
# initializers with an address as a truth value (&x != 0, _Bool b = &x)
for lemode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lename leflags <<< "$lemode"
    echo "Testing test_isr_jsr_xemu.c ($lename)..."
    xemu_case "FAIL: test_isr_jsr_xemu.c $lename (compilation/linking failed)" "src/test-resources/test_isr_jsr_xemu.c" "build/test/test_isr_jsr_${lename}_xemu.prg" "$leflags" -- "test_isr_jsr_$lename" "build/test/test_isr_jsr_${lename}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    echo "Testing test_addr_const_xemu.c ($lename)..."
    xemu_case "FAIL: test_addr_const_xemu.c $lename (compilation/linking failed)" "src/test-resources/test_addr_const_xemu.c" "build/test/test_addr_const_${lename}_xemu.prg" "$leflags" -- "test_addr_const_$lename" "build/test/test_addr_const_${lename}_xemu.prg" "C0C0" 11 "01 01 00 01 01 01 00 01 05 01 01"
done

# Test: fixed-point types (#72): __fixed8_8 / __fixed16_16 constants,
# arithmetic (16.16 * / on the hardware multiplier and divider),
# conversions, functions, printf through toFloat8_8
for fxmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fxname fxflags <<< "$fxmode"
    echo "Testing test_fixed_xemu.c ($fxname)..."
    xemu_case "FAIL: test_fixed_xemu.c $fxname (compilation/linking failed)" "src/test-resources/test_fixed_xemu.c" "build/test/test_fixed_${fxname}_xemu.prg" "$fxflags" -- "test_fixed_$fxname" "build/test/test_fixed_${fxname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
    # __fixed(I, F) of other splits: 4.28, 8.24, 1.15, 4.12, mixed, fixed * int
    echo "Testing test_fixed_any_xemu.c ($fxname)..."
    xemu_case "FAIL: test_fixed_any_xemu.c $fxname (compilation/linking failed)" "src/test-resources/test_fixed_any_xemu.c" "build/test/test_fixed_any_${fxname}_xemu.prg" "$fxflags" -- "test_fixed_any_$fxname" "build/test/test_fixed_any_${fxname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a typedef with several declarators (typedef struct {...} R, *RP;)
for tdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tdname tdflags <<< "$tdmode"
    echo "Testing test_typedef_multi_xemu.c ($tdname)..."
    xemu_case "FAIL: test_typedef_multi_xemu.c $tdname (compilation/linking failed)" "src/test-resources/test_typedef_multi_xemu.c" "build/test/test_typedef_multi_${tdname}_xemu.prg" "$tdflags" -- "test_typedef_multi_$tdname" "build/test/test_typedef_multi_${tdname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: unnamed parameters of a typedef'd function pointer / function type,
# pointers to such function pointers (#402)
for tfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tfname tfflags <<< "$tfmode"
    echo "Testing test_typedef_fnptr_param_xemu.c ($tfname)..."
    xemu_case "FAIL: test_typedef_fnptr_param_xemu.c $tfname (compilation/linking failed)" "src/test-resources/test_typedef_fnptr_param_xemu.c" "build/test/test_typedef_fnptr_param_${tfname}_xemu.prg" "$tfflags" -- "test_typedef_fnptr_param_$tfname" "build/test/test_typedef_fnptr_param_${tfname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: the containers (#405): <ringbuf.h> (with a raster interrupt as the
# producer) and <pqueue.h>
for ctmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ctname ctflags <<< "$ctmode"
    echo "Testing test_ringbuf_xemu.c / test_pqueue_xemu.c ($ctname)..."
    xemu_case "FAIL: test_ringbuf_xemu.c $ctname (compilation/linking failed)" "src/test-resources/test_ringbuf_xemu.c" "build/test/test_ringbuf_${ctname}_xemu.prg" "$ctflags" -- "test_ringbuf_$ctname" "build/test/test_ringbuf_${ctname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    xemu_case "FAIL: test_pqueue_xemu.c $ctname (compilation/linking failed)" "src/test-resources/test_pqueue_xemu.c" "build/test/test_pqueue_${ctname}_xemu.prg" "$ctflags" -- "test_pqueue_$ctname" "build/test/test_pqueue_${ctname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <vector.h> (#404): the vector against an array model, the views
for vvmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vvname vvflags <<< "$vvmode"
    echo "Testing test_vec_xemu.c ($vvname)..."
    xemu_case "FAIL: test_vec_xemu.c $vvname (compilation/linking failed)" "src/test-resources/test_vec_xemu.c" "build/test/test_vec_${vvname}_xemu.prg" "$vvflags" -- "test_vec_$vvname" "build/test/test_vec_${vvname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: GCC vector operations in stack-frame functions (#1063): vec_bin's operand pointers
for vfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vfname vfflags <<< "$vfmode"
    echo "Testing test_vec_frame_xemu.c ($vfname)..."
    xemu_case "FAIL: test_vec_frame_xemu.c $vfname (compilation/linking failed)" "src/test-resources/test_vec_frame_xemu.c" "build/test/test_vec_frame_${vfname}_xemu.prg" "$vfflags" -- "test_vec_frame_$vfname" "build/test/test_vec_frame_${vfname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: stack frames (-fno-staticalloc) as GTE 20021120-1 and nestfunc-3 use them (#1064):
# a trampoline in a frame, floats past frame offset 255, a loop body folded away
for nfmode in "zp|-fno-staticalloc" "stack|-fno-staticalloc -fno-zpcall"; do
    IFS='|' read -r nfname nfflags <<< "$nfmode"
    echo "Testing test_frame_nofsac_xemu.c ($nfname)..."
    xemu_case "FAIL: test_frame_nofsac_xemu.c $nfname (compilation/linking failed)" "src/test-resources/test_frame_nofsac_xemu.c" "build/test/test_frame_nofsac_${nfname}_xemu.prg" "$nfflags" -- "test_frame_nofsac_$nfname" "build/test/test_frame_nofsac_${nfname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a static-allocation function's base-page block (.zar): its locals never
# live together share bytes (#65)
for zsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zsname zsflags <<< "$zsmode"
    echo "Testing test_zar_share_xemu.c ($zsname)..."
    xemu_case "FAIL: test_zar_share_xemu.c $zsname (compilation/linking failed)" "src/test-resources/test_zar_share_xemu.c" "build/test/test_zar_share_${zsname}_xemu.prg" "$zsflags" -- "test_zar_share_$zsname" "build/test/test_zar_share_${zsname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <bitset.h> (#408) and <list.h> (#406) against models
for bsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bsname bsflags <<< "$bsmode"
    echo "Testing test_bitset_xemu.c / test_list_xemu.c ($bsname)..."
    xemu_case "FAIL: test_bitset_xemu.c $bsname (compilation/linking failed)" "src/test-resources/test_bitset_xemu.c" "build/test/test_bitset_${bsname}_xemu.prg" "$bsflags" -- "test_bitset_$bsname" "build/test/test_bitset_${bsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    xemu_case "FAIL: test_list_xemu.c $bsname (compilation/linking failed)" "src/test-resources/test_list_xemu.c" "build/test/test_list_${bsname}_xemu.prg" "$bsflags" -- "test_list_$bsname" "build/test/test_list_${bsname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: <set.h> (#403), <map.h> and <hashmap.h> (#407) against models, the tree's rules
for stmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r stname stflags <<< "$stmode"
    echo "Testing test_set_xemu.c ($stname)..."
    xemu_case "FAIL: test_set_xemu.c $stname (compilation/linking failed)" "src/test-resources/test_set_xemu.c" "build/test/test_set_${stname}_xemu.prg" "$stflags" -- "test_set_$stname" "build/test/test_set_${stname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    xemu_case "FAIL: test_map_xemu.c $stname (compilation/linking failed)" "src/test-resources/test_map_xemu.c" "build/test/test_map_${stname}_xemu.prg" "$stflags" -- "test_map_$stname" "build/test/test_map_${stname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    xemu_case "FAIL: test_hashmap_xemu.c $stname (compilation/linking failed)" "src/test-resources/test_hashmap_xemu.c" "build/test/test_hashmap_${stname}_xemu.prg" "$stflags" -- "test_hashmap_$stname" "build/test/test_hashmap_${stname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: (*p)[i][j] through a pointer to a 2-D array (each subscript's stride)
for pamode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r paname paflags <<< "$pamode"
    echo "Testing test_ptr_array2d_xemu.c ($paname)..."
    xemu_case "FAIL: test_ptr_array2d_xemu.c $paname (compilation/linking failed)" "src/test-resources/test_ptr_array2d_xemu.c" "build/test/test_ptr_array2d_${paname}_xemu.prg" "$paflags" -- "test_ptr_array2d_$paname" "build/test/test_ptr_array2d_${paname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: Y among a function's clobbers when its constant multiply calls
# __mul16y (a caller's index in Y not kept across the call); at -O0, where
# the callee is not inlined
for mymode in "zp|-O0" "stack|-O0 -fno-zpcall"; do
    IFS='|' read -r myname myflags <<< "$mymode"
    echo "Testing test_mul_clobber_y_xemu.c ($myname)..."
    xemu_case "FAIL: test_mul_clobber_y_xemu.c $myname (compilation/linking failed)" "src/test-resources/test_mul_clobber_y_xemu.c" "build/test/test_mul_clobber_y_${myname}_xemu.prg" "$myflags" -- "test_mul_clobber_y_$myname" "build/test/test_mul_clobber_y_${myname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: __attribute__((aligned(N))) / _Alignas on globals, locals, struct
# members and struct types
for almode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r alname alflags <<< "$almode"
    echo "Testing test_aligned_xemu.c ($alname)..."
    xemu_case "FAIL: test_aligned_xemu.c $alname (compilation/linking failed)" "src/test-resources/test_aligned_xemu.c" "build/test/test_aligned_${alname}_xemu.prg" "$alflags" -- "test_aligned_$alname" "build/test/test_aligned_${alname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: sizeof, array dimensions, storage and member offsets agree on struct
# layouts (__unpacked tail padding, bitfields, nested, flexible members)
for slmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r slname slflags <<< "$slmode"
    echo "Testing test_struct_layout_xemu.c ($slname)..."
    xemu_case "FAIL: test_struct_layout_xemu.c $slname (compilation/linking failed)" "src/test-resources/test_struct_layout_xemu.c" "build/test/test_struct_layout_${slname}_xemu.prg" "$slflags" -- "test_struct_layout_$slname" "build/test/test_struct_layout_${slname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: stdlib/string/ctype functions not covered elsewhere (strtol, strtoul,
# atof, div, srand, utoa/ltoa, strtok, ctype, atexit on return and exit());
# a failed assert / assert_msg ends with exit status $FFFE
for s2mode in "zp|" "stack|-fno-zpcall" "zp_exit|-DVIA_EXIT" "stack_exit|-fno-zpcall -DVIA_EXIT"; do
    IFS='|' read -r s2name s2flags <<< "$s2mode"
    echo "Testing test_stdlib2_xemu.c ($s2name)..."
    xemu_case "FAIL: test_stdlib2_xemu.c $s2name (compilation/linking failed)" "src/test-resources/test_stdlib2_xemu.c" "build/test/test_stdlib2_${s2name}_xemu.prg" "$s2flags" -- "test_stdlib2_$s2name" "build/test/test_stdlib2_${s2name}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done
for s2mode in "assert|-DVIA_ASSERT" "assert_msg|-DVIA_ASSERT_MSG"; do
    IFS='|' read -r s2name s2flags <<< "$s2mode"
    echo "Testing test_stdlib2_xemu.c ($s2name)..."
    xemu_case "FAIL: test_stdlib2_xemu.c $s2name (compilation/linking failed)" "src/test-resources/test_stdlib2_xemu.c" "build/test/test_stdlib2_${s2name}_xemu.prg" "$s2flags" -- "test_stdlib2_$s2name" "build/test/test_stdlib2_${s2name}_xemu.prg" "00FD" 2 "FE FF"
done

# Test: math.h functions not covered elsewhere (atan2, fmod, frexp/ldexp,
# modf, log2, rounding, copysign/fdim/fmax/fmin, the double names)
for m2mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r m2name m2flags <<< "$m2mode"
    echo "Testing test_math2_xemu.c ($m2name)..."
    xemu_case "FAIL: test_math2_xemu.c $m2name (compilation/linking failed)" "src/test-resources/test_math2_xemu.c" "build/test/test_math2_${m2name}_xemu.prg" "$m2flags" -- "test_math2_$m2name" "build/test/test_math2_${m2name}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: time.h (clock from the KERNAL frame counter, CLOCKS_PER_SEC, time from
# the RTC, gmtime/mktime/asctime/ctime/difftime)
for t2mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r t2name t2flags <<< "$t2mode"
    echo "Testing test_time2_xemu.c ($t2name)..."
    xemu_case "FAIL: test_time2_xemu.c $t2name (compilation/linking failed)" "src/test-resources/test_time2_xemu.c" "build/test/test_time2_${t2name}_xemu.prg" "$t2flags" -- "test_time2_$t2name" "build/test/test_time2_${t2name}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: far pointer reads/writes, arrays, arithmetic, bulk copies, banks and
# allocation policies, dma_controller.h, memcpy_optimized
for f2mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r f2name f2flags <<< "$f2mode"
    echo "Testing test_far2_xemu.c ($f2name)..."
    xemu_case "FAIL: test_far2_xemu.c $f2name (compilation/linking failed)" "src/test-resources/test_far2_xemu.c" "build/test/test_far2_${f2name}_xemu.prg" "$f2flags" -- "test_far2_$f2name" "build/test/test_far2_${f2name}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: <far_string.h>: memcpy/memset/strlen/strcpy/strcmp/strcat/memcmp for
# every mix of local and far pointers, typed far array elements
for fsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fsname fsflags <<< "$fsmode"
    echo "Testing test_far_string_xemu.c ($fsname)..."
    xemu_case "FAIL: test_far_string_xemu.c $fsname (compilation/linking failed)" "src/test-resources/test_far_string_xemu.c" "build/test/test_far_string_${fsname}_xemu.prg" "$fsflags" -- "test_far_string_$fsname" "build/test/test_far_string_${fsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: <audio_sid.h> (register shadow, frequencies, gate/waveform,
# instruments, mirroring, volume/filter), <audio_digi.h> (audio DMA
# registers), <audio_midi.h> (parser, synth voice allocation, pedal, bend)
for aumode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r auname auflags <<< "$aumode"
    echo "Testing test_audio_xemu.c ($auname)..."
    xemu_case "FAIL: test_audio_xemu.c $auname (compilation/linking failed)" "src/test-resources/test_audio_xemu.c" "build/test/test_audio_${auname}_xemu.prg" "$auflags" -- "test_audio_$auname" "build/test/test_audio_${auname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: constants through variables (one = 1; one * x) and the cases where a
# variable must not be taken for a constant (read first, branches, address
# taken, nested functions, loops, inline asm, a local shadowing a const global)
for cpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cpname cpflags <<< "$cpmode"
    echo "Testing test_constprop_xemu.c ($cpname)..."
    xemu_case "FAIL: test_constprop_xemu.c $cpname (compilation/linking failed)" "src/test-resources/test_constprop_xemu.c" "build/test/test_constprop_${cpname}_xemu.prg" "$cpflags" -- "test_constprop_$cpname" "build/test/test_constprop_${cpname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: file-scope variables of an enum type (#337): plain, initialized,
# two declarators, an array, a pointer, const, as a function's type
for egmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r egname egflags <<< "$egmode"
    echo "Testing test_enum_global_xemu.c ($egname)..."
    if compile_link_test "src/test-resources/test_enum_global_xemu.c" "build/test/test_enum_global_${egname}_xemu.prg" "$egflags"; then
        run_xemu_test "test_enum_global_$egname" "build/test/test_enum_global_${egname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_enum_global_xemu.c $egname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: a local, parameter or for variable hides an enum constant of its
# name until its scope ends; an enum defined in a block ends with it (#286)
for esmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r esname esflags <<< "$esmode"
    echo "Testing test_enum_shadow_xemu.c ($esname)..."
    xemu_case "FAIL: test_enum_shadow_xemu.c $esname (compilation/linking failed)" "src/test-resources/test_enum_shadow_xemu.c" "build/test/test_enum_shadow_${esname}_xemu.prg" "$esflags" -- "test_enum_shadow_$esname" "build/test/test_enum_shadow_${esname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: the constants of byte operations are bytes: p & ~0x80 is and #127,
# not and #-129 (an assembler warning) (#288)
for bimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r biname biflags <<< "$bimode"
    echo "Testing test_byte_imm_xemu.c ($biname)..."
    xemu_case "FAIL: test_byte_imm_xemu.c $biname (compilation/linking failed)" "src/test-resources/test_byte_imm_xemu.c" "build/test/test_byte_imm_${biname}_xemu.prg" "$biflags" -- "test_byte_imm_$biname" "build/test/test_byte_imm_${biname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: break N leaves N enclosing loops/switches (a switch is a level,
# repeat(N) is not), releasing the VLAs of the loops it leaves (#71)
for bnmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bnname bnflags <<< "$bnmode"
    echo "Testing test_break_n_xemu.c ($bnname)..."
    xemu_case "FAIL: test_break_n_xemu.c $bnname (compilation/linking failed)" "src/test-resources/test_break_n_xemu.c" "build/test/test_break_n_${bnname}_xemu.prg" "$bnflags" -- "test_break_n_$bnname" "build/test/test_break_n_${bnname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: __likely / __unlikely (#75): the branch not expected to run after
# the function's return (else branches, !, __builtin_expect, loops, goto and
# case labels into cold code, stack frames, nested hints)
for lkmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lkname lkflags <<< "$lkmode"
    echo "Testing test_likely_xemu.c ($lkname)..."
    xemu_case "FAIL: test_likely_xemu.c $lkname (compilation/linking failed)" "src/test-resources/test_likely_xemu.c" "build/test/test_likely_${lkname}_xemu.prg" "$lkflags" -- "test_likely_$lkname" "build/test/test_likely_${lkname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: the table-driven parameter thunk of ZP-convention SAC functions
# (__zp_args, #292): static and base-page homes, skipped slots, floats,
# pointers, a recursive caller, calls through pointers, a struct return;
# also without base-page locals, and copied inline (-O3: no lists, #359)
for zamode in "zp|" "zp_nolocals|-fno-zp-locals" "stack|-fno-zpcall" "zp_inline|-O3" "stack_inline|-O3 -fno-zpcall"; do
    IFS='|' read -r zaname zaflags <<< "$zamode"
    echo "Testing test_zp_args_xemu.c ($zaname)..."
    xemu_case "FAIL: test_zp_args_xemu.c $zaname (compilation/linking failed)" "src/test-resources/test_zp_args_xemu.c" "build/test/test_zp_args_${zaname}_xemu.prg" "$zaflags" -- "test_zp_args_$zaname" "build/test/test_zp_args_${zaname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: __pure / __attribute__((pure)) and __attribute__((const)) (#76):
# repeated calls share one result, unused calls are dropped, a call in a
# loop condition is hoisted (not one in a conditional block, nor a pure one
# in a loop that stores); the functions count their calls to show it
for pumode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r puname puflags <<< "$pumode"
    echo "Testing test_pure_xemu.c ($puname)..."
    xemu_case "FAIL: test_pure_xemu.c $puname (compilation/linking failed)" "src/test-resources/test_pure_xemu.c" "build/test/test_pure_${puname}_xemu.prg" "$puflags" -- "test_pure_$puname" "build/test/test_pure_${puname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: dereferencing a pointer to a pointer (#303): **p of a char ** reads
# one char (it read 16 bits and compared them), three levels, globals, an
# array of strings (**(names + 1)), int ** and a struct ** still right
for dpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dpname dpflags <<< "$dpmode"
    echo "Testing test_derefptr_xemu.c ($dpname)..."
    xemu_case "FAIL: test_derefptr_xemu.c $dpname (compilation/linking failed)" "src/test-resources/test_derefptr_xemu.c" "build/test/test_derefptr_${dpname}_xemu.prg" "$dpflags" -- "test_derefptr_$dpname" "build/test/test_derefptr_${dpname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: 32-bit values through the Q instructions: ca45's quad moves (stq /
# ldq for byte-wise stores and loads), the shift simops as aslq/lsrq/asrq,
# cmp.32 as cpq, mul/div moving Q, a long plus a byte
for qdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r qdname qdflags <<< "$qdmode"
    echo "Testing test_quad_xemu.c ($qdname)..."
    xemu_case "FAIL: test_quad_xemu.c $qdname (compilation/linking failed)" "src/test-resources/test_quad_xemu.c" "build/test/test_quad_${qdname}_xemu.prg" "$qdflags" -- "test_quad_$qdname" "build/test/test_quad_${qdname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: a pointer as an operand of && / || (#309): its truth value is all
# of it (an earlier function's && result took it for 0/1: its low byte)
for bpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bpname bpflags <<< "$bpmode"
    echo "Testing test_bool_ptr_xemu.c ($bpname)..."
    xemu_case "FAIL: test_bool_ptr_xemu.c $bpname (compilation/linking failed)" "src/test-resources/test_bool_ptr_xemu.c" "build/test/test_bool_ptr_${bpname}_xemu.prg" "$bpflags" -- "test_bool_ptr_$bpname" "build/test/test_bool_ptr_${bpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: ca45's 16-bit compare with the high byte in A first (#1407): loop
# tests after the step that stored it, high bytes equal and not
for chmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r chname chflags <<< "$chmode"
    echo "Testing test_cmp16_hi_xemu.c ($chname)..."
    xemu_case "FAIL: test_cmp16_hi_xemu.c $chname (compilation/linking failed)" "src/test-resources/test_cmp16_hi_xemu.c" "build/test/test_cmp16_hi_${chname}_xemu.prg" "$chflags" -- "test_cmp16_hi_$chname" "build/test/test_cmp16_hi_${chname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: a ?: between a long and a narrower value (#310): the narrower arm
# widened (zero or sign), not copied with its top bytes left as they were;
# a signed char arm sign-extended by its own type
for twmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r twname twflags <<< "$twmode"
    echo "Testing test_ternary_widen_xemu.c ($twname)..."
    xemu_case "FAIL: test_ternary_widen_xemu.c $twname (compilation/linking failed)" "src/test-resources/test_ternary_widen_xemu.c" "build/test/test_ternary_widen_${twname}_xemu.prg" "$twflags" -- "test_ternary_widen_$twname" "build/test/test_ternary_widen_${twname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a call's arguments computed in their parameter slots ($10-$2F),
# not in a temporary copied there, only when nothing in between uses them
for atmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r atname atflags <<< "$atmode"
    echo "Testing test_arg_target_xemu.c ($atname)..."
    xemu_case "FAIL: test_arg_target_xemu.c $atname (compilation/linking failed)" "src/test-resources/test_arg_target_xemu.c" "build/test/test_arg_target_${atname}_xemu.prg" "$atflags" -- "test_arg_target_$atname" "build/test/test_arg_target_${atname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a 16-bit or pointer global read where its one use is (an add,
# subtract, compare or store), not copied into a temporary first
for l6mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r l6name l6flags <<< "$l6mode"
    echo "Testing test_load16_xemu.c ($l6name)..."
    xemu_case "FAIL: test_load16_xemu.c $l6name (compilation/linking failed)" "src/test-resources/test_load16_xemu.c" "build/test/test_load16_${l6name}_xemu.prg" "$l6flags" -- "test_load16_$l6name" "build/test/test_load16_${l6name}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a value computed in the base-page home of the local it is stored
# into, not in a temporary copied over (nothing in between mentions it)
for stmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r stname stflags <<< "$stmode"
    echo "Testing test_store_target_xemu.c ($stname)..."
    xemu_case "FAIL: test_store_target_xemu.c $stname (compilation/linking failed)" "src/test-resources/test_store_target_xemu.c" "build/test/test_store_target_${stname}_xemu.prg" "$stflags" -- "test_store_target_$stname" "build/test/test_store_target_${stname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: extern declarations in a block (#308): the file-scope variable (a
# local of the name hidden for the block), a function prototype
for bemode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bename beflags <<< "$bemode"
    echo "Testing test_block_extern_xemu.c ($bename)..."
    xemu_case "FAIL: test_block_extern_xemu.c $bename (compilation/linking failed)" "src/test-resources/test_block_extern_xemu.c" "build/test/test_block_extern_${bename}_xemu.prg" "$beflags" -- "test_block_extern_$bename" "build/test/test_block_extern_${bename}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: calls in a ?: (#307): a call through a function pointer has its
# pointer's result type (a long kept 16 bits); a call's arguments in a
# struct-valued ?: are values (a parameter was passed by address)
for fcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fcname fcflags <<< "$fcmode"
    echo "Testing test_fnptr_cond_xemu.c ($fcname)..."
    xemu_case "FAIL: test_fnptr_cond_xemu.c $fcname (compilation/linking failed)" "src/test-resources/test_fnptr_cond_xemu.c" "build/test/test_fnptr_cond_${fcname}_xemu.prg" "$fcflags" -- "test_fnptr_cond_$fcname" "build/test/test_fnptr_cond_${fcname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: CSE across basic blocks (#294): a costly value computed in a
# dominating block reused (if/else, join, switch, a division, a pure call),
# recomputed when an operand changes on the way (a branch, a loop, a write
# through a pointer, a store a pure function may read)
for cbmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cbname cbflags <<< "$cbmode"
    echo "Testing test_cse_blocks_xemu.c ($cbname)..."
    xemu_case "FAIL: test_cse_blocks_xemu.c $cbname (compilation/linking failed)" "src/test-resources/test_cse_blocks_xemu.c" "build/test/test_cse_blocks_${cbname}_xemu.prg" "$cbflags" -- "test_cse_blocks_$cbname" "build/test/test_cse_blocks_${cbname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: purity inference (-fipa-pure-const): inferred const / pure functions
# merged and hoisted; a volatile register read polled in a loop (not pure:
# hoisted, it would hang), writes, loops, recursion and unknown calls kept
for pimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r piname piflags <<< "$pimode"
    echo "Testing test_purity_infer_xemu.c ($piname)..."
    xemu_case "FAIL: test_purity_infer_xemu.c $piname (compilation/linking failed)" "src/test-resources/test_purity_infer_xemu.c" "build/test/test_purity_infer_${piname}_xemu.prg" "$piflags" -- "test_purity_infer_$piname" "build/test/test_purity_infer_${piname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: values put together from bytes (a | b << 8 | (long)c << 16) built
# byte by byte, loads through constant addresses, and the cases that must
# stay OR-ed (overlapping bytes, sign extension)
for bjmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bjname bjflags <<< "$bjmode"
    echo "Testing test_bytejoin_xemu.c ($bjname)..."
    xemu_case "FAIL: test_bytejoin_xemu.c $bjname (compilation/linking failed)" "src/test-resources/test_bytejoin_xemu.c" "build/test/test_bytejoin_${bjname}_xemu.prg" "$bjflags" -- "test_bytejoin_$bjname" "build/test/test_bytejoin_${bjname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: ~ on a constant in the constant's width: ~0x8000 is 0x7FFF, not the
# long -32769; ~ and - of a char cast are ints (#289)
for bfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bfname bfflags <<< "$bfmode"
    echo "Testing test_bnot_fold_xemu.c ($bfname)..."
    xemu_case "FAIL: test_bnot_fold_xemu.c $bfname (compilation/linking failed)" "src/test-resources/test_bnot_fold_xemu.c" "build/test/test_bnot_fold_${bfname}_xemu.prg" "$bfflags" -- "test_bnot_fold_$bfname" "build/test/test_bnot_fold_${bfname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a pointer parameter whose fields are read after calls is copied at
# the entry, not used in the parameter block (#470)
for zdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zdname zdflags <<< "$zdmode"
    echo "Testing test_zp_param_derived_xemu.c ($zdname)..."
    xemu_case "FAIL: test_zp_param_derived_xemu.c $zdname (compilation/linking failed)" "src/test-resources/test_zp_param_derived_xemu.c" "build/test/test_zp_param_derived_${zdname}_xemu.prg" "$zdflags" -- "test_zp_param_derived_$zdname" "build/test/test_zp_param_derived_${zdname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the code-size changes: constant arguments into the parameter block,
# ternaries computed into their result, dead pool stores, known tests,
# parameters used in place, wide zero tests (#290 #292 #293 #295)
for csmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r csname csflags <<< "$csmode"
    echo "Testing test_codesize_xemu.c ($csname)..."
    xemu_case "FAIL: test_codesize_xemu.c $csname (compilation/linking failed)" "src/test-resources/test_codesize_xemu.c" "build/test/test_codesize_${csname}_xemu.prg" "$csflags" -- "test_codesize_$csname" "build/test/test_codesize_${csname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: the scanf engine (stdlib_asm/scanf_core.s45) through sscanf:
# conversions, widths, sets, sizes, suppression, counts, floats
for scmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r scname scflags <<< "$scmode"
    echo "Testing test_scanf_xemu.c ($scname)..."
    xemu_case "FAIL: test_scanf_xemu.c $scname (compilation/linking failed)" "src/test-resources/test_scanf_xemu.c" "build/test/test_scanf_${scname}_xemu.prg" "$scflags" -- "test_scanf_$scname" "build/test/test_scanf_${scname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: code overlays (#pragma cc45 overlay, ln45), copied into a region
# and (--overlay-map) mapped into a window: calls into, out of and between
# two overlays, recursion bouncing between them, function pointers to
# overlay functions, overlay data kept across swaps, disk I/O from inside
# an overlay; the overlay file on drive 8. Then two link errors: an
# interrupt handler in an overlay, and an overlay too large for the room
# below the stack
# (and in two banks, two files: a range in bank 4 with room for overlay a
# only, then bank 5: OVLTEST.OV1 and OVLTEST.OV2, #299)
OV2="--overlay-store=0x4FD40-0x4FFFF,0x50000-0x5FFFF"   # (704 bytes: a fits, a and b do not)
# (and in attic RAM, #315: copied up from the staging bank at start; chip
# RAM in bank 4 for a, then attic RAM, the end of a bank: two files again)
OVA="--overlay-store=0x4FD40-0x4FFFF,0x80FFD40-0x810FFFF"
for ovmode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" \
              "zp_map|$STDLIB||--overlay-map" "stack_map|$STDLIB_STACK|-fno-zpcall|--overlay-map" \
              "zp_two|$STDLIB||$OV2" "stack_two_map|$STDLIB_STACK|-fno-zpcall|--overlay-map $OV2" \
              "zp_attic|$STDLIB||--overlay-store=0x8000000-0x800FFFF" "stack_attic_two|$STDLIB_STACK|-fno-zpcall|$OVA" \
              "zp_fast|$STDLIB||--overlay-fast-stubs" "stack_fast_map|$STDLIB_STACK|-fno-zpcall|--overlay-fast-stubs --overlay-map" \
              "zp_pack|$STDLIB||--pack-overlays" "stack_pack_map|$STDLIB_STACK|-fno-zpcall|--pack-overlays --overlay-map" \
              "zp_pack_two|$STDLIB||--pack-overlays $OV2" "stack_pack_attic_two|$STDLIB_STACK|-fno-zpcall|--pack-overlays $OVA"; do
    IFS='|' read -r ovname ovlib ovflags ovlink <<< "$ovmode"
    echo "Testing code overlays ($ovname)..."
    ovd=build/test/overlay_$ovname
    rm -rf $ovd; mkdir -p $ovd
    ovok=1
    for f in main ovl_a ovl_b; do
        $CC $ovflags -c src/test-resources/overlay/$f.c -o $ovd/$f.o45 >/dev/null 2>&1 || ovok=0
    done
    if [ $ovok = 1 ] && $LD -basic $ovlink -o $ovd/ovltest.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $ovlib >/dev/null 2>&1 &&
       ./bin/disk45 create $ovd/ovl.d81 -n OVLTEST >/dev/null 2>&1 &&
       ./bin/disk45 add $ovd/ovl.d81 $ovd/ovltest.ov1 OVLTEST.OV1 >/dev/null 2>&1 &&
       { [ ! -f $ovd/ovltest.ov2 ] || ./bin/disk45 add $ovd/ovl.d81 $ovd/ovltest.ov2 OVLTEST.OV2 >/dev/null 2>&1; }; then
        run_xemu_test "test_overlay_$ovname" "$ovd/ovltest.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" -8 "$PWD/$ovd/ovl.d81"
    else
        echo "FAIL: code overlays $ovname (build or link failed)"
        failed=$((failed + 1))
    fi
done
# A program's own unpack() in an overlay, overlays packed (#346): the
# loader unpacks with the library's __unpack (in attic RAM too)
for oumode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" "zp_attic|$STDLIB||--overlay-store=0x8000000-0x800FFFF"; do
    IFS='|' read -r ouname oulib ouflags oulink <<< "$oumode"
    echo "Testing a program's own unpack() with packed overlays ($ouname)..."
    oud=build/test/overlay_own_unpack_$ouname
    rm -rf $oud; mkdir -p $oud
    if $CC $ouflags -c src/test-resources/overlay/own_unpack_main.c -o $oud/main.o45 >/dev/null 2>&1 &&
       $CC $ouflags -c src/test-resources/overlay/own_unpack_ovl.c -o $oud/ovl.o45 >/dev/null 2>&1 &&
       $LD -basic --pack-overlays $oulink -o $oud/ownunp.prg $oud/main.o45 $oud/ovl.o45 $oulib >/dev/null 2>&1 &&
       ./bin/disk45 create $oud/ou.d81 -n OWNUNP >/dev/null 2>&1 &&
       ./bin/disk45 add $oud/ou.d81 $oud/ownunp.ov1 OWNUNP.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_overlay_own_unpack_$ouname" "$oud/ownunp.prg" "C0C0" 2 "01 AA" -8 "$PWD/$oud/ou.d81"
    else
        echo "FAIL: a program's own unpack() with packed overlays $ouname (build or link failed)"
        failed=$((failed + 1))
    fi
done
# Code overlays kept in attic RAM (#315), loaded through bank 4
# (--overlay-staging): both overlays come back right after far_attic_enable
# hands out the rest of the range (all of it written), which leaves the
# overlays out; then attic RAM with mapped overlays is a link error
for atmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r atname atlib atflags <<< "$atmode"
    echo "Testing code overlays in attic RAM ($atname)..."
    atd=build/test/overlay_attic_$atname
    rm -rf $atd; mkdir -p $atd
    atok=1
    for f in attic_main attic_x attic_y; do
        $CC $atflags -c src/test-resources/overlay/$f.c -o $atd/$f.o45 >/dev/null 2>&1 || atok=0
    done
    if [ $atok = 1 ] && $LD -basic --overlay-store=0x8000000-0x803FFFF --overlay-staging=4 -o $atd/attic.prg \
           $atd/attic_main.o45 $atd/attic_x.o45 $atd/attic_y.o45 $atlib >/dev/null 2>&1 &&
       ./bin/disk45 create $atd/attic.d81 -n ATTIC >/dev/null 2>&1 &&
       ./bin/disk45 add $atd/attic.d81 $atd/attic.ov1 ATTIC.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_overlay_attic_$atname" "$atd/attic.prg" "C0C0" 4 "01 01 01 AA" -8 "$PWD/$atd/attic.d81"
    else
        echo "FAIL: code overlays in attic RAM $atname (build or link failed)"
        failed=$((failed + 1))
    fi
done
if $LD -basic --overlay-map --overlay-store=0x8000000-0x800FFFF -o build/test/overlay_attic_zp/map.prg \
       build/test/overlay_attic_zp/attic_main.o45 build/test/overlay_attic_zp/attic_x.o45 \
       build/test/overlay_attic_zp/attic_y.o45 $STDLIB 2>&1 | grep -q "attic RAM .* copied overlays only"; then
    echo "SUCCESS: mapped overlays in attic RAM are a link error"
else
    echo "FAIL: mapped overlays in attic RAM are not a link error"
    failed=$((failed + 1))
fi
# <sprites.h>: the hardware sprites' registers, positions, boxes, a collision
for sprmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r sprname sprflags <<< "$sprmode"
    xemu_case "FAIL: test_sprites_xemu.c $sprname (compilation/linking failed)" "src/test-resources/test_sprites_xemu.c" "build/test/test_sprites_${sprname}_xemu.prg" "$sprflags" -- "test_sprites_$sprname" "build/test/test_sprites_${sprname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done
# <unpack.h> (#345): streams pack45 made from a pattern, unpacked into chip
# RAM, in place and into attic RAM
bash src/test/gen_unpack_stream.sh build/test
for upmode in "stack|-fno-zpcall" "zp|"; do
    IFS='|' read -r upname upflags <<< "$upmode"
    xemu_case "FAIL: test_unpack_xemu.c $upname (compilation/linking failed)" "src/test-resources/test_unpack_xemu.c" "build/test/test_unpack_${upname}_xemu.prg" "$upflags -Ibuild/test" -- "test_unpack_$upname" "build/test/test_unpack_${upname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done
# <unpack.h>'s format 2 (#666): images pack45 --image coded, unpacked into
# chip RAM, in place and into attic RAM
if bash src/test/gen_unpack2_stream.sh build/test; then
    for u2mode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r u2name u2flags <<< "$u2mode"
        xemu_case "FAIL: test_unpack2_xemu.c $u2name (compilation/linking failed)" "src/test-resources/test_unpack2_xemu.c" "build/test/test_unpack2_${u2name}_xemu.prg" "$u2flags -Ibuild/test" -- "test_unpack2_$u2name" "build/test/test_unpack2_${u2name}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
        # format 2 alone (UNPACK_EXPLICIT_FORMATS, UNPACK_FORMAT2): a format 1
        # stream gives 0, and no format 1 decoder is linked
        xemu_case "FAIL: test_unpack2only_xemu.c $u2name (compilation/linking failed)" "src/test-resources/test_unpack2only_xemu.c" "build/test/test_unpack2only_${u2name}_xemu.prg" "$u2flags -Ibuild/test" -- "test_unpack2only_$u2name" "build/test/test_unpack2only_${u2name}_xemu.prg" "C0C0" 3 "01 01 AA"
        if $CC $u2flags -Ibuild/test src/test-resources/test_unpack2only_xemu.c -o "build/test/test_unpack2only_${u2name}_map.prg" -Wl,-m 2>/dev/null > "build/test/test_unpack2only_${u2name}.map" &&
           grep -q "___unpack_format2" "build/test/test_unpack2only_${u2name}.map" &&
           ! grep -q "___unpack_format1\|__u_start" "build/test/test_unpack2only_${u2name}.map"; then
            echo "PASS: test_unpack2only $u2name links no format 1 decoder"
            passed=$((passed + 1))
        else
            echo "FAIL: test_unpack2only $u2name: a format 1 decoder in its map (or no map)"
            failed=$((failed + 1))
        fi
    done
else
    echo "FAIL: test_unpack2_xemu.c (gen_unpack2_stream.sh failed)"
    failed=$((failed + 4))
fi

# <load.h> (#444): files from a D81 to chip RAM, to attic RAM through the
# stage, unpacked; a missing file, one larger than the stage, one not packed
python3 - <<'PYEOF'
N = 3000
def e(i):
    b = (i >> 8) % 3
    return (i * 7) & 255 if b == 0 else (0x41 + i % 13) if b == 1 else 0x55
data = bytes(e(i) for i in range(N))
open('build/test/load_data.bin', 'wb').write(data)
open('build/test/load_data.prg', 'wb').write(b'\x00\x00' + data)
PYEOF
rm -f build/test/test_load_far.d81
if ./bin/pack45 build/test/load_data.bin build/test/load_pack.prg -d 0x48000 >/dev/null 2>&1 &&
   ./bin/disk45 create build/test/test_load_far.d81 -n LOAD >/dev/null 2>&1 &&
   ./bin/disk45 add build/test/test_load_far.d81 build/test/load_data.prg LDATA -p >/dev/null 2>&1 &&
   ./bin/disk45 add build/test/test_load_far.d81 build/test/load_pack.prg LPACK -p >/dev/null 2>&1; then
    for lfmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r lfname lfflags <<< "$lfmode"
        echo "Testing test_load_far_xemu.c ($lfname)..."
        xemu_case "FAIL: test_load_far_xemu.c $lfname (compilation/linking failed)" "src/test-resources/test_load_far_xemu.c" "build/test/test_load_far_${lfname}_xemu.prg" "$lfflags" -- "test_load_far_$lfname" "build/test/test_load_far_${lfname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" -8 "$PWD/build/test/test_load_far.d81"
    done
else
    echo "FAIL: test_load_far (its disk: pack45 or disk45 failed)"
    failed=$((failed + 1))
fi

# __bank(n) (#69): variables and functions kept in banks 4, 5 and attic
# RAM, in the overlay files (three: bank 5, attic RAM through bank 5, bank
# 4); a 16-bit reference to one is a link error
for bkmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r bkname bklib bkflags <<< "$bkmode"
    echo "Testing __bank(n) ($bkname)..."
    bkd=build/test/bank_$bkname
    rm -rf $bkd; mkdir -p $bkd
    bkok=1
    for f in bank_main bank_data; do
        $CC $bkflags -c src/test-resources/bank/$f.c -o $bkd/$f.o45 >/dev/null 2>&1 || bkok=0
    done
    if [ $bkok = 1 ] && $LD -basic -o $bkd/bank.prg $bkd/bank_main.o45 $bkd/bank_data.o45 $bklib >/dev/null 2>&1 &&
       ./bin/disk45 create $bkd/bank.d81 -n BANK >/dev/null 2>&1; then
        for f in $bkd/bank.ov[0-9]; do
            ./bin/disk45 add $bkd/bank.d81 $f "$(basename $f | tr a-z A-Z)" >/dev/null 2>&1 || bkok=0
        done
    else
        bkok=0
    fi
    if [ $bkok = 1 ]; then
        run_xemu_test "test_bank_$bkname" "$bkd/bank.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/$bkd/bank.d81"
    else
        echo "FAIL: __bank(n) $bkname (build or link failed)"
        failed=$((failed + 1))
    fi
done
# Arrays of arrays through far pointers (#347): a __bank T t[R][C], far
# pointers to arrays (declarators, typedef'd rows, casts), normal ones too
for brmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r brname brlib brflags <<< "$brmode"
    echo "Testing arrays of arrays through far pointers ($brname)..."
    brd=build/test/bank_rows_$brname
    rm -rf $brd; mkdir -p $brd
    brok=0
    if $CC $brflags -c src/test-resources/bank/bank_rows.c -o $brd/rows.o45 >/dev/null 2>&1 &&
       $LD -basic -o $brd/rows.prg $brd/rows.o45 $brlib >/dev/null 2>&1 &&
       ./bin/disk45 create $brd/rows.d81 -n ROWS >/dev/null 2>&1; then
        brok=1
        for f in $brd/rows.ov[0-9]; do
            ./bin/disk45 add $brd/rows.d81 $f "$(basename $f | tr a-z A-Z)" >/dev/null 2>&1 || brok=0
        done
    fi
    if [ $brok = 1 ]; then
        run_xemu_test "test_bank_rows_$brname" "$brd/rows.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/$brd/rows.d81"
    else
        echo "FAIL: arrays of arrays through far pointers $brname (build or link failed)"
        failed=$((failed + 1))
    fi
done
if $AS -c src/test-resources/bank/bank_ref16.s45 -o build/test/bank_zp/bank_ref16.o45 >/dev/null 2>&1 &&
   $LD -basic -o build/test/bank_zp/ref16.prg build/test/bank_zp/bank_main.o45 build/test/bank_zp/bank_data.o45 \
       build/test/bank_zp/bank_ref16.o45 $STDLIB 2>&1 | grep -q "'_cnt' is kept in bank 4 (__bank): .* 16-bit address"; then
    echo "SUCCESS: a 16-bit reference to a __bank variable is a link error"
    passed=$((passed + 1))
else
    echo "FAIL: a 16-bit reference to a __bank variable is not a link error"
    failed=$((failed + 1))
fi
# Several objects in one code overlay (#328): two C files and an asm file
# share overlay a (each exports its marker cc45.overlay.a: no duplicate
# symbol), overlay b calls into it; copied and mapped, both conventions
for shmode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" "zp_map|$STDLIB||--overlay-map" \
              "stack_map|$STDLIB_STACK|-fno-zpcall|--overlay-map"; do
    IFS='|' read -r shname shlib shflags shlink <<< "$shmode"
    echo "Testing code overlays shared by several objects ($shname)..."
    shd=build/test/overlay_shared_$shname
    rm -rf $shd; mkdir -p $shd
    shok=1
    for f in main a1 a2 b; do $CC $shflags -c src/test-resources/overlay_shared/$f.c -o $shd/$f.o45 >/dev/null 2>&1 || shok=0; done
    ./bin/ca45 -c src/test-resources/overlay_shared/a3.s45 -o $shd/a3.o45 >/dev/null 2>&1 || shok=0
    if [ $shok = 1 ] && $LD -basic $shlink -o $shd/shared.prg $shd/main.o45 $shd/a1.o45 $shd/a2.o45 $shd/a3.o45 $shd/b.o45 $shlib >/dev/null 2>&1 &&
       [ "$(./bin/nm45 $shd/shared.ovd 2>/dev/null | grep -cE '_a[123]  \[overlay a\]')" -eq 3 ] &&
       ./bin/disk45 create $shd/shared.d81 -n SHARED >/dev/null 2>&1 &&
       ./bin/disk45 add $shd/shared.d81 $shd/shared.ov1 SHARED.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_overlay_shared_$shname" "$shd/shared.prg" "C0C0" 3 "01 01 AA" -8 "$PWD/$shd/shared.d81"
    else
        echo "FAIL: code overlays shared by several objects $shname (build or link failed, or not one overlay)"
        failed=$((failed + 1))
    fi
done
# Many code overlays (#313): ln45 writes the overlay table as six tables of
# a byte per overlay, so __ovl_load's index is id - 1 (the 44th overlay
# used to read other overlays' entries); 255 overlays work, copied and
# mapped, and 256 are a link error. Each fK returns K, stored at $C100+K
mo=build/test/overlay_many
rm -rf $mo; mkdir -p $mo
mook=1
{
    echo 'volatile unsigned char *r = (volatile unsigned char *)0xC100;'
    k=0; while [ $k -lt 256 ]; do echo "unsigned char f$k(void);"; k=$((k+1)); done
    echo 'int main(void) {'
    echo '#ifndef N'
    echo '#define N 255'
    echo '#endif'
    k=0; while [ $k -lt 256 ]; do echo "#if $k < N"; echo "    r[$k] = f$k();"; echo '#endif'; k=$((k+1)); done
    echo '    *(volatile unsigned char *)0xC0C0 = 0xAA;'
    echo '    return 0;'
    echo '}'
} > $mo/main.c
k=0; while [ $k -lt 256 ]; do
    printf '#pragma cc45 overlay(o%d)\nunsigned char f%d(void) { return %d; }\n' $k $k $k > $mo/o$k.c
    $CC -c $mo/o$k.c -o $mo/o$k.o45 >/dev/null 2>&1 || mook=0
    k=$((k+1))
done
for momode in "44|44|" "255|255|" "255_map|255|--overlay-map"; do
    IFS='|' read -r moname mon molink <<< "$momode"
    echo "Testing $mon code overlays ($moname)..."
    moobjs=""; k=0; while [ $k -lt $mon ]; do moobjs="$moobjs $mo/o$k.o45"; k=$((k+1)); done
    moexp=$(k=0; while [ $k -lt $mon ]; do printf '%02X ' $k; k=$((k+1)); done)
    if [ $mook = 1 ] && $CC -DN=$mon -c $mo/main.c -o $mo/main_$moname.o45 >/dev/null 2>&1 &&
       $LD -basic $molink -o $mo/many_$moname.prg $mo/main_$moname.o45 $moobjs $STDLIB >/dev/null 2>&1 &&
       ./bin/disk45 create $mo/many_$moname.d81 -n MANY >/dev/null 2>&1 &&
       ./bin/disk45 add $mo/many_$moname.d81 $mo/many_$moname.ov1 "$(echo MANY_$moname.OV1 | tr a-z A-Z)" >/dev/null 2>&1; then
        run_xemu_test "test_overlay_many_$moname" "$mo/many_$moname.prg" "C100" $mon "${moexp% }" -8 "$PWD/$mo/many_$moname.d81"
    else
        echo "FAIL: $mon code overlays $moname (build or link failed)"
        failed=$((failed + 1))
    fi
done
moobjs=""; k=0; while [ $k -lt 256 ]; do moobjs="$moobjs $mo/o$k.o45"; k=$((k+1)); done
if $CC -DN=256 -c $mo/main.c -o $mo/main_256.o45 >/dev/null 2>&1 &&
   $LD -basic -o $mo/many_256.prg $mo/main_256.o45 $moobjs $STDLIB 2>&1 | grep -q "256 overlays .*at most 255"; then
    echo "SUCCESS: 256 code overlays are a link error"
else
    echo "FAIL: 256 code overlays are not a link error"
    failed=$((failed + 1))
fi
# nm45 and objdump45 read the overlay files: the description (.ovd, which
# the program never loads: the code file has none of it, #298) and the code
# (.ov1), either named; their overlays and symbols at the addresses they run
# at (copied and mapped)
ovtools=1
for ovname in zp zp_map; do
    for ovf in build/test/overlay_$ovname/ovltest.ovd build/test/overlay_$ovname/ovltest.ov1; do
        ./bin/nm45 $ovf 2>&1 | grep -q "T _a_add  \[overlay a\]" &&
        ./bin/nm45 -h $ovf 2>&1 | grep -q "^  2 b " &&
        ./bin/objdump45 -h $ovf 2>&1 | grep -q "^  1 a " &&
        ./bin/objdump45 -d $ovf 2>&1 | grep -q "<_b_mul>:" || ovtools=0
    done
    ! grep -q OVL45 build/test/overlay_$ovname/ovltest.ov1 || ovtools=0
done
# the linker map: the overlays kept in bank 5, an overlay object where it
# runs, a stub tagged with its overlay, the overlays' own symbols
ovd=build/test/overlay_zp
$LD -basic -M $ovd/ovltest.map -o $ovd/ovlmap.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $STDLIB >/dev/null 2>&1 &&
grep -qF 'kept in bank 5 $0000 - ' $ovd/ovltest.map &&
grep -qF 'ovl_a.o45  [overlay a]' $ovd/ovltest.map &&
grep -qF '[stub: overlay a, $' $ovd/ovltest.map &&
grep -qF '  overlay b (bank 5 ' $ovd/ovltest.map || ovtools=0
# two banks: overlay b in OVLTEST.OV2 in bank 5, both files in the map and
# read by nm45 / objdump45 from either file
ovd=build/test/overlay_zp_two
[ -f $ovd/ovltest.ov2 ] && [ ! -f $ovd/ovltest.ov3 ] &&
./bin/nm45 -h $ovd/ovltest.ovd 2>&1 | grep -q "^  2 b                kept \$50000" &&
./bin/objdump45 -d $ovd/ovltest.ov2 2>&1 | grep -q "<_b_mul>:" &&
$LD -basic -M $ovd/two.map $OV2 -o $ovd/twomap.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $STDLIB >/dev/null 2>&1 &&
grep -qF '(file TWOMAP.OV2, ' $ovd/two.map && grep -qF 'b              kept in bank 5 $0000' $ovd/two.map || ovtools=0
if [ $ovtools = 1 ]; then
    echo "SUCCESS: nm45, objdump45 and the linker map show code overlays"
    passed=$((passed + 1))
else
    echo "FAIL: nm45, objdump45 and the linker map show code overlays"
    failed=$((failed + 1))
fi
ovd=build/test/overlay_err
mkdir -p $ovd
printf '#pragma cc45 overlay(irq)\n__interrupt void handler(void) { }\nint main(void) { return 0; }\n' > $ovd/isr.c
printf '    .overlay big\n    .code\n.global _big\nproc _big\n    .res 46000\n    rts\n    .func_flags zp_call\nendproc\n' > $ovd/big.s45
printf 'void big(void);\nint main(void) { big(); return 0; }\n' > $ovd/bigmain.c
if $CC -c $ovd/isr.c -o $ovd/isr.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $ovd/isr.prg $ovd/isr.o45 $STDLIB > $ovd/isr.log 2>&1 && grep -q "interrupt handler" $ovd/isr.log &&
   $AS -c $ovd/big.s45 -o $ovd/big.o45 >/dev/null 2>&1 && $CC -c $ovd/bigmain.c -o $ovd/bigmain.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $ovd/big.prg $ovd/bigmain.o45 $ovd/big.o45 $STDLIB > $ovd/big.log 2>&1 && grep -q "does not fit" $ovd/big.log; then
    echo "SUCCESS: code overlay link errors (an interrupt handler, too large)"
    passed=$((passed + 1))
else
    echo "FAIL: code overlay link errors ($(cat $ovd/isr.log $ovd/big.log 2>/dev/null | head -3))"
    failed=$((failed + 1))
fi
# the overlay store (#299, #315): one range too small names the next bank
# as a second range; a range across banks is a file per bank; ranges
# outside chip and attic RAM (or across both) and a staging bank that is
# not chip RAM are refused; (two files) a name without a digit to count up
ovd=build/test/overlay_zp
ovs=build/test/overlay_err/store.log
rm -f $ovd/s2.ov1 $ovd/s2.ov2
if ! $LD -basic --overlay-store=0x4FD40 -o $ovd/s1.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $STDLIB > $ovs 2>&1 &&
   grep -q "overlay b (.*does not fit in the overlay store.*--overlay-store=0x4FD40-0x4FFFF,0x50000-0x5FFFF" $ovs &&
   $LD -basic --overlay-store=0x4FE00-0x50FFF -o $ovd/s2.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $STDLIB > $ovs 2>&1 &&
   [ -f $ovd/s2.ov1 ] && [ -f $ovd/s2.ov2 ] &&
   ! $LD -basic --overlay-store=0x8000000-0x8800000 -o $ovd/s3.prg $ovd/main.o45 $STDLIB > $ovs 2>&1 &&
   grep -q "attic RAM" $ovs &&
   ! $LD -basic --overlay-store=0x50000-0x8000FFF -o $ovd/s3.prg $ovd/main.o45 $STDLIB > $ovs 2>&1 &&
   ! $LD -basic --overlay-staging=0 -o $ovd/s3.prg $ovd/main.o45 $STDLIB > $ovs 2>&1 &&
   grep -q "chip RAM bank" $ovs &&
   ! $LD -basic $OV2 --overlay-name=OVLX -o $ovd/s4.prg $ovd/main.o45 $ovd/ovl_a.o45 $ovd/ovl_b.o45 $STDLIB > $ovs 2>&1 &&
   grep -q "must end in a digit" $ovs; then
    echo "SUCCESS: overlay store ranges: too small, across banks, outside chip and attic RAM, the staging bank, a name to count up"
    passed=$((passed + 1))
else
    echo "FAIL: overlay store ranges ($(head -2 $ovs))"
    failed=$((failed + 1))
fi

# Test: the SAC overlay shares the static-allocation blocks of functions in
# code overlays (#302): a chain overlay o1 -> resident -> overlay o2 keeps
# its storage apart (o1_f's array survives o2_g), two functions never
# active together share theirs (the map: o1_h__ar and o2_k__ar at one
# address, o1_f__ar and o2_g__ar at two)
for somode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" "zp_map|$STDLIB||--overlay-map"; do
    IFS='|' read -r soname solib soflags solink <<< "$somode"
    echo "Testing SAC overlay of code overlays ($soname)..."
    sod=build/test/sacovl_$soname
    rm -rf $sod; mkdir -p $sod
    sook=1
    for f in main o1 o2; do $CC $soflags -c src/test-resources/sacovl/$f.c -o $sod/$f.o45 >/dev/null 2>&1 || sook=0; done
    if [ $sook = 1 ] && $LD -basic $solink -M $sod/t.map -o $sod/sotest.prg $sod/main.o45 $sod/o1.o45 $sod/o2.o45 $solib >/dev/null 2>&1 &&
       ./bin/disk45 create $sod/so.d81 -n SOTEST >/dev/null 2>&1 &&
       ./bin/disk45 add $sod/so.d81 $sod/sotest.ov1 SOTEST.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_sacovl_$soname" "$sod/sotest.prg" "C0C0" 5 "01 01 01 01 AA" -8 "$PWD/$sod/so.d81"
        soaddr() { awk -v s="$1" '$2 == s { print $1; exit }' $sod/t.map; }
        if [ -n "$(soaddr _o1_h__ar)" ] && [ "$(soaddr _o1_h__ar)" = "$(soaddr _o2_k__ar)" ] &&
           [ -n "$(soaddr _o2_g__ar)" ] && [ "$(soaddr _o1_f__ar)" != "$(soaddr _o2_g__ar)" ]; then
            echo "SUCCESS: SAC overlay of code overlays ($soname): shared, and apart along the chain"
            passed=$((passed + 1))
        else
            echo "FAIL: SAC overlay of code overlays ($soname): $(grep -E '_(o1_f|o2_g|o1_h|o2_k)__ar ' $sod/t.map | tr -s ' ' | tr '\n' ';')"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: SAC overlay of code overlays $soname (build or link failed)"
        failed=$((failed + 1))
    fi
done

# Test: constants kept with an overlay's code (#301): __noescape objects and
# #pragma cc45 noescape_strings literals in a code overlay (copied, mapped)
# and in __far functions; __escape and stored literals stay resident
for nemode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" \
              "zp_map|$STDLIB||--overlay-map" "stack_map|$STDLIB_STACK|-fno-zpcall|--overlay-map"; do
    IFS='|' read -r nename nelib neflags nelink <<< "$nemode"
    echo "Testing __noescape ($nename)..."
    ned=build/test/noescape_$nename
    rm -rf $ned; mkdir -p $ned
    neok=1
    # (-fno-builtin: strlen("near text") stays a call, its literal resident
    # data the placement check below counts)
    for f in main ovl_a ovl_b far; do
        $CC $neflags -fno-builtin -c src/test-resources/noescape/$f.c -o $ned/$f.o45 >/dev/null 2>&1 || neok=0
    done
    if [ $neok = 1 ] && $LD -basic $nelink -M $ned/t.map -o $ned/netest.prg $ned/main.o45 $ned/ovl_a.o45 $ned/ovl_b.o45 \
            $ned/far.o45 $nelib >/dev/null 2>&1 &&
       ./bin/disk45 create $ned/ne.d81 -n NETEST >/dev/null 2>&1 &&
       ./bin/disk45 add $ned/ne.d81 $ned/netest.ov1 NETEST.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_noescape_$nename" "$ned/netest.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" -8 "$PWD/$ned/ne.d81"
    else
        echo "FAIL: __noescape $nename (build or link failed)"
        failed=$((failed + 1))
    fi
done
# placement: overlay a keeps only what must stay resident (the pad, the
# stored pointer, "stored", the __escape strings: 15 bytes), the far object
# only its resident function's literal; a reference to an overlay's
# __noescape data from outside it, and __noescape on a writable object, are
# errors
ned=build/test/noescape_zp
nee=build/test/noescape_err.log
printf 'extern const unsigned char weights[4];\nunsigned char peek3(void) { return weights[3]; }\n' > $ned/out.c
printf 'static char __noescape buf[4] = "abc";\nchar f(void) { return buf[0]; }\n' > $ned/rw.c
if grep -A3 'ovl_a.o45  \[overlay a\]' $ned/t.map | grep -q 'DATA .*(15 bytes)' &&
   grep -A3 'far.o45\(  (lto)\)\?$' $ned/t.map | grep -q 'overlay far1' && grep -A3 'far.o45\(  (lto)\)\?$' $ned/t.map | grep -q 'DATA .*(10 bytes)' &&
   $CC -c $ned/out.c -o $ned/out.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $ned/out.prg $ned/main.o45 $ned/ovl_a.o45 $ned/ovl_b.o45 $ned/far.o45 $ned/out.o45 $STDLIB > $nee 2>&1 &&
   grep -q "'_weights' is __noescape data kept in code overlay a" $nee &&
   ! $CC -c $ned/rw.c -o $ned/rw.o45 > $nee 2>&1 && grep -q "__noescape needs a read-only object" $nee; then
    echo "SUCCESS: __noescape placement; outside references and writable objects refused"
    passed=$((passed + 1))
else
    echo "FAIL: __noescape placement or errors ($(head -2 $nee 2>/dev/null))"
    failed=$((failed + 1))
fi
# the warning (#301 phase 2): overlay a passes kept data to msgf (resident,
# calls vfmt in overlay fmt) and through a function pointer that can reach
# fmt: two warnings; to show (resident), to a function of a itself, and
# __escape literals: none
ned=build/test/noescape_warn
mkdir -p $ned
for f in warn_a warn_fmt warn_main; do $CC -c src/test-resources/noescape/$f.c -o $ned/$f.o45 >/dev/null 2>&1; done
$LD -basic -o $ned/w.prg $ned/warn_main.o45 $ned/warn_a.o45 $ned/warn_fmt.o45 $STDLIB > $ned/w.log 2>&1
if [ "$(grep -c 'passes the address of __noescape data' $ned/w.log)" = 2 ] &&
   grep -q "line 12: '_a_run' (code overlay a) passes the address of __noescape data to '_msgf', which can call into code overlay fmt (_msgf -> _vfmt)" $ned/w.log &&
   grep -q "line 16: '_a_run' (code overlay a) passes the address of __noescape data to a call through a pointer" $ned/w.log; then
    echo "SUCCESS: __noescape data passed to code that can reach another overlay is warned about"
    passed=$((passed + 1))
else
    echo "FAIL: __noescape warning ($(head -3 $ned/w.log))"
    failed=$((failed + 1))
fi

# Test: __far functions (cc45), kept in far memory and mapped into the window
# when called (ln45 packs each file's far code into automatic overlays far1,
# far2, ...): calls from resident code, between far functions of one overlay
# and of two, from far code to resident code, static far functions, function
# pointers both ways, recursion between two overlays, far_malloc filling
# bank 5 without touching the overlays kept there, setjmp/longjmp across
# overlay calls; both conventions, with
# and without function sections. Then: a far interrupt handler is a link
# error, the map shows the automatic overlays, objdump45 disassembles them
for farmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall" \
               "zp_sections|$STDLIB|-ffunction-sections" "stack_sections|$STDLIB_STACK|-fno-zpcall -ffunction-sections"; do
    IFS='|' read -r farname farlib farflags <<< "$farmode"
    echo "Testing __far functions ($farname)..."
    fard=build/test/far_$farname
    rm -rf $fard; mkdir -p $fard
    farok=1
    for f in main far_a far_b; do
        $CC $farflags -c src/test-resources/far/$f.c -o $fard/$f.o45 >/dev/null 2>&1 || farok=0
    done
    if [ $farok = 1 ] && $LD -basic -M $fard/fartest.map -o $fard/fartest.prg $fard/main.o45 $fard/far_a.o45 $fard/far_b.o45 $farlib >/dev/null 2>&1 &&
       ./bin/disk45 create $fard/far.d81 -n FARTEST >/dev/null 2>&1 &&
       ./bin/disk45 add $fard/far.d81 $fard/fartest.ov1 FARTEST.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_far_$farname" "$fard/fartest.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA" -8 "$PWD/$fard/far.d81"
    else
        echo "FAIL: __far functions $farname (build or link failed)"
        failed=$((failed + 1))
    fi
done
# Resident code under the mapped overlays' window (#944): a program larger
# than the space below the window, with a __far function. ln45 puts there
# code that never runs while an overlay is mapped (safe.c: only main calls
# it) and keeps out what the far code calls (back.c); a far call from code
# under the window returns into it (ovl.s45 maps the window back). The map
# must show w_call in $6000-$7FFF and back below it; both conventions
for umode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r uname ulib uflags <<< "$umode"
    echo "Testing code under the mapped window ($uname)..."
    ud=build/test/under_$uname
    rm -rf $ud; mkdir -p $ud
    uok=1
    for f in main safe far back; do
        $CC $uflags -c src/test-resources/under/$f.c -o $ud/$f.o45 >/dev/null 2>&1 || uok=0
    done
    if [ $uok = 1 ] && $LD -basic -M $ud/under.map -o $ud/under.prg $ud/main.o45 $ud/safe.o45 $ud/far.o45 $ud/back.o45 $ulib >/dev/null 2>&1 &&
       grep -Eq '^  \$(6|7)[0-9A-F]{3}  _w_call ' $ud/under.map && grep -Eq '^  \$[2-5][0-9A-F]{3}  _back ' $ud/under.map &&
       grep -q '^  UNDER  \$6000 - \$7FFF' $ud/under.map &&
       ./bin/disk45 create $ud/under.d81 -n UNDER >/dev/null 2>&1 &&
       ./bin/disk45 add $ud/under.d81 $ud/under.ov1 UNDER.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_under_$uname" "$ud/under.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/$ud/under.d81"
    else
        echo "FAIL: code under the mapped window $uname (build, link or placement in the map)"
        failed=$((failed + 1))
    fi
done
# The same, a program that fits below the window although ln45's estimate
# (a stub for every far function, BSS before the SAC overlay) says it does
# not: the usual layout, no code under the window (astrocrash's regression
# from #944); N for each convention's window ($6000 / $4000)
uf=build/test/under_fits_far.c
{ for i in $(seq 0 299); do echo "__far int f$i(int x) { return x + $i; }"; done
  echo '__far int fall(int x) {'; for i in $(seq 0 299); do echo "    x = f$i(x);"; done; echo '    return x; }'; } > $uf
for umode in "zp|$STDLIB||12000" "stack|$STDLIB_STACK|-fno-zpcall|5000"; do
    IFS='|' read -r uname ulib uflags un <<< "$umode"
    echo "Testing a program that fits below the mapped window ($uname)..."
    ud=build/test/under_fits_$uname
    rm -rf $ud; mkdir -p $ud
    if $CC $uflags -DN=$un -c src/test-resources/under/fits.c -o $ud/main.o45 >/dev/null 2>&1 &&
       $CC $uflags -c $uf -o $ud/far.o45 >/dev/null 2>&1 &&
       $LD -basic -M $ud/fits.map -o $ud/fits.prg $ud/main.o45 $ud/far.o45 $ulib >/dev/null 2>&1 &&
       ! grep -q '^  UNDER ' $ud/fits.map &&
       ./bin/disk45 create $ud/fits.d81 -n FITS >/dev/null 2>&1 &&
       ./bin/disk45 add $ud/fits.d81 $ud/fits.ov1 FITS.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_under_fits_$uname" "$ud/fits.prg" "C0C0" 2 "01 AA" -8 "$PWD/$ud/fits.d81"
    else
        echo "FAIL: a program that fits below the mapped window $uname (build, link, or code under the window)"
        failed=$((failed + 1))
    fi
done
# The float runtime maps the BASIC ROM at $4000-$7FFF itself for each ROM call
# and puts the map found back (#614): float calls inside __far functions,
# which run in a mapped overlay in that window; both conventions, and with
# the RAM arithmetic (-ffast-float=1)
for fmmode in "zp|" "stack|-fno-zpcall" "fast|-ffast-float=1"; do
    IFS='|' read -r fmname fmflags <<< "$fmmode"
    echo "Testing test_float_map_xemu.c ($fmname)..."
    fmd=build/test/float_map_$fmname
    rm -rf $fmd; mkdir -p $fmd
    if $CC $fmflags src/test-resources/test_float_map_xemu.c -o $fmd/fm.prg >/dev/null 2>&1 &&
       ./bin/disk45 create $fmd/fm.d81 -n FM >/dev/null 2>&1 &&
       ./bin/disk45 add $fmd/fm.d81 $fmd/fm.ov1 FM.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_float_map_$fmname" "$fmd/fm.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/$fmd/fm.d81"
    else
        echo "FAIL: test_float_map_xemu.c $fmname (build failed)"
        failed=$((failed + 1))
    fi
done
# The automatic overlays follow the calls: far code of a.c (5 KB) calls
# d.c's (2.5 KB); with b.c (2 KB) and c.c (5 KB) linked between them,
# first fit in command-line order would put a with b and c with d. Packed
# by the calls, a and d share far1, c and b far2
fard=build/test/far_pack
rm -rf $fard; mkdir -p $fard
printf 'void d_fn(void);\n__far void a_fn(void) { d_fn(); }\n__far __naked void a_pad(void) { __asm__(".res 5000"); }\n' > $fard/a.c
printf '__far __naked void b_pad(void) { __asm__(".res 2000"); }\n' > $fard/b.c
printf '__far __naked void c_pad(void) { __asm__(".res 5000"); }\n' > $fard/c.c
printf '__far void d_fn(void) { }\n__far __naked void d_pad(void) { __asm__(".res 2500"); }\nvoid a_fn(void);\nvoid b_pad(void);\nvoid c_pad(void);\nint main(void) { a_fn(); b_pad(); c_pad(); return 0; }\n' > $fard/d.c
farok=1
for f in a b c d; do $CC -c $fard/$f.c -o $fard/$f.o45 >/dev/null 2>&1 || farok=0; done
if [ $farok = 1 ] && $LD -basic -M $fard/pack.map -o $fard/pack.prg $fard/a.o45 $fard/b.o45 $fard/c.o45 $fard/d.o45 $STDLIB >/dev/null 2>&1 &&
   grep -A2 "far_pack/a.o45" $fard/pack.map | grep -q "overlay far1," &&
   grep -A2 "far_pack/d.o45" $fard/pack.map | grep -q "overlay far1," &&
   grep -A2 "far_pack/c.o45" $fard/pack.map | grep -q "overlay far2," &&
   grep -A2 "far_pack/b.o45" $fard/pack.map | grep -q "overlay far2,"; then
    echo "SUCCESS: __far: the automatic overlays follow the calls"
    passed=$((passed + 1))
else
    echo "FAIL: __far: the automatic overlays follow the calls ($(grep 'overlay far' $fard/pack.map 2>/dev/null | tr '\n' ' '))"
    failed=$((failed + 1))
fi
fard=build/test/far_zp
printf '__far __interrupt void handler(void) { }\nint main(void) { return 0; }\n' > $fard/isr.c
# (recurse: stack frames, so the static-allocation check has nothing to say)
printf 'volatile int n;\n#pragma cc45 recurse\n__far void tick(void) { n++; }\n#pragma cc45 recurse\n__attribute__((noinline)) void helper(void) { tick(); }\n__interrupt void handler(void) { helper(); }\nint main(void) { tick(); return 0; }\n' > $fard/isrcall.c
printf 'volatile int n;\n#pragma cc45 recurse\n__far void tick(void) { n++; }\nvoid (*hook)(void) = tick;\n__interrupt void handler(void) { hook(); }\nint main(void) { return 0; }\n' > $fard/isrptr.c
if $CC -c $fard/isr.c -o $fard/isr.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $fard/isr.prg $fard/isr.o45 $STDLIB > $fard/isr.log 2>&1 && grep -q "interrupt handler" $fard/isr.log &&
   $CC -c $fard/isrcall.c -o $fard/isrcall.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $fard/isrcall.prg $fard/isrcall.o45 $STDLIB > $fard/isrcall.log 2>&1 &&
   grep -qF "is reachable from interrupt handler '_handler' (_handler -> _helper -> _tick)" $fard/isrcall.log &&
   $CC -c $fard/isrptr.c -o $fard/isrptr.o45 >/dev/null 2>&1 &&
   ! $LD -basic -o $fard/isrptr.prg $fard/isrptr.o45 $STDLIB > $fard/isrptr.log 2>&1 &&
   grep -qF "is reachable from interrupt handler '_handler'" $fard/isrptr.log &&
   grep -qF '    far1           kept in bank 5 $0000 - ' $fard/fartest.map &&
   grep -qF '    far2           kept in bank 5 ' $fard/fartest.map &&
   grep -qF '(stub $' $fard/fartest.map &&
   ./bin/objdump45 -d $fard/fartest.ov1 2>&1 | grep -q "<_fb_mul>:"; then
    echo "SUCCESS: __far: interrupt handlers refused (far, or reaching far code), map and objdump45 show the automatic overlays"
    passed=$((passed + 1))
else
    echo "FAIL: __far: interrupt handlers refused (far, or reaching far code), map and objdump45 show the automatic overlays ($(cat $fard/isr.log $fard/isrcall.log $fard/isrptr.log 2>/dev/null | head -3))"
    failed=$((failed + 1))
fi

# Test: <input.h> with keys pressed through the virtual key registers
# ($D615/$D616: the real path of typed keys), joysticks
for inmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r inname inflags <<< "$inmode"
    echo "Testing test_input_xemu.c ($inname)..."
    xemu_case "FAIL: test_input_xemu.c $inname (compilation/linking failed)" "src/test-resources/test_input_xemu.c" "build/test/test_input_${inname}_xemu.prg" "$inflags" -- "test_input_$inname" "build/test/test_input_${inname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: conio.h on the 80x25 screen (screen codes, colour RAM, wrapping,
# scrolling, revers, kbhit/getch from the KERNAL keyboard buffer)
for comode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r coname coflags <<< "$comode"
    echo "Testing test_conio_xemu.c ($coname)..."
    xemu_case "FAIL: test_conio_xemu.c $coname (compilation/linking failed)" "src/test-resources/test_conio_xemu.c" "build/test/test_conio_${coname}_xemu.prg" "$coflags" -- "test_conio_$coname" "build/test/test_conio_${coname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: <vt100.h>, a VT100 / xterm stream on the text screen (#913)
for vtmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vtname vtflags <<< "$vtmode"
    echo "Testing test_vt100_xemu.c ($vtname)..."
    xemu_case "FAIL: test_vt100_xemu.c $vtname (compilation/linking failed)" "src/test-resources/test_vt100_xemu.c" "build/test/test_vt100_${vtname}_xemu.prg" "$vtflags" -- "test_vt100_$vtname" "build/test/test_vt100_${vtname}_xemu.prg" "C0C0" 15 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <vt100.h> against ls, vi, vim, nano and less as recorded in tmux
# (src/test/gen_vt100_test.py): the screen tmux showed (#913)
for vrmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vrname vrflags <<< "$vrmode"
    echo "Testing test_vt100_rec_xemu.c ($vrname)..."
    xemu_case "FAIL: test_vt100_rec_xemu.c $vrname (compilation/linking failed)" "src/test-resources/test_vt100_rec_xemu.c" "build/test/test_vt100_rec_${vrname}_xemu.prg" "$vrflags" -- "test_vt100_rec_$vrname" "build/test/test_vt100_rec_${vrname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <crypto.h>'s X25519 against RFC 7748's vectors (#877)
for xmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r xname xflags <<< "$xmode"
    echo "Testing test_x25519_xemu.c ($xname)..."
    xemu_case "FAIL: test_x25519_xemu.c $xname (compilation/linking failed)" "src/test-resources/test_x25519_xemu.c" "build/test/test_x25519_${xname}_xemu.prg" "$xflags" -- "test_x25519_$xname" "build/test/test_x25519_${xname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <crypto.h>'s ChaCha20, Poly1305 and their AEAD against RFC 8439 (#877)
for cpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cpname cpflags <<< "$cpmode"
    echo "Testing test_chacha20_poly1305_xemu.c ($cpname)..."
    xemu_case "FAIL: test_chacha20_poly1305_xemu.c $cpname (compilation/linking failed)" "src/test-resources/test_chacha20_poly1305_xemu.c" "build/test/test_chacha20_poly1305_${cpname}_xemu.prg" "$cpflags" -- "test_chacha20_poly1305_$cpname" "build/test/test_chacha20_poly1305_${cpname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: <crypto.h>'s SHA-256, HMAC-SHA256 and HKDF (#877)
for shmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r shname shflags <<< "$shmode"
    echo "Testing test_sha256_xemu.c ($shname)..."
    xemu_case "FAIL: test_sha256_xemu.c $shname (compilation/linking failed)" "src/test-resources/test_sha256_xemu.c" "build/test/test_sha256_${shname}_xemu.prg" "$shflags" -- "test_sha256_$shname" "build/test/test_sha256_${shname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: <crypto.h>'s SHA-512 against hashlib's digests (#912)
for s5mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r s5name s5flags <<< "$s5mode"
    echo "Testing test_sha512_xemu.c ($s5name)..."
    xemu_case "FAIL: test_sha512_xemu.c $s5name (compilation/linking failed)" "src/test-resources/test_sha512_xemu.c" "build/test/test_sha512_${s5name}_xemu.prg" "$s5flags" -- "test_sha512_$s5name" "build/test/test_sha512_${s5name}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: <crypto.h>'s ed25519_verify against RFC 8032's tests and signatures
# that must fail (#912)
for edmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r edname edflags <<< "$edmode"
    echo "Testing test_ed25519_xemu.c ($edname)..."
    xemu_case "FAIL: test_ed25519_xemu.c $edname (compilation/linking failed)" "src/test-resources/test_ed25519_xemu.c" "build/test/test_ed25519_${edname}_xemu.prg" "$edflags" -- "test_ed25519_$edname" "build/test/test_ed25519_${edname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: <crypto.h>'s ed25519_public and ed25519_sign against RFC 8032's
# tests (#938, #939; data from src/test/gen_ed25519_sign_test.py)
for edmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r edname edflags <<< "$edmode"
    echo "Testing test_ed25519_sign_xemu.c ($edname)..."
    xemu_case "FAIL: test_ed25519_sign_xemu.c $edname (compilation/linking failed)" "src/test-resources/test_ed25519_sign_xemu.c" "build/test/test_ed25519_sign_${edname}_xemu.prg" "$edflags" -- "test_ed25519_sign_$edname" "build/test/test_ed25519_sign_${edname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: <ssh.h>'s key files (#938): keys ssh-keygen made (PCKEY, ENCKEY with
# a passphrase) loaded, a key saved (MYKEY, MYKEY.PUB); then the PC's
# ssh-keygen -y reads MYKEY and gives MYKEY.PUB's line
for skmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r skname skflags <<< "$skmode"
    skd="build/test/test_ssh_key_${skname}.d81"
    rm -f "$skd"
    echo "Testing test_ssh_key_xemu.c ($skname)..."
    if ./bin/disk45 create "$skd" -n KEYS >/dev/null 2>&1 &&
       ./bin/disk45 add "$skd" src/test-resources/test_ssh_key_pc.seq PCKEY >/dev/null 2>&1 &&
       ./bin/disk45 add "$skd" src/test-resources/test_ssh_key_enc.seq ENCKEY >/dev/null 2>&1 &&
       compile_link_test "src/test-resources/test_ssh_key_xemu.c" "build/test/test_ssh_key_${skname}_xemu.prg" "$skflags"; then
        XEMU_SYNC=1 run_xemu_test "test_ssh_key_$skname" "build/test/test_ssh_key_${skname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" \
            -8 "$PWD/$skd"
        if command -v ssh-keygen >/dev/null 2>&1; then
            rm -f "build/test/test_ssh_key_${skname}.key" "build/test/test_ssh_key_${skname}.pub"
            if ./bin/disk45 extract "$skd" MYKEY "build/test/test_ssh_key_${skname}.key" >/dev/null 2>&1 &&
               ./bin/disk45 extract "$skd" MYKEY.PUB "build/test/test_ssh_key_${skname}.pub" >/dev/null 2>&1 &&
               chmod 600 "build/test/test_ssh_key_${skname}.key" &&
               [ "$(ssh-keygen -y -f "build/test/test_ssh_key_${skname}.key" 2>/dev/null)" = "$(cat "build/test/test_ssh_key_${skname}.pub")" ]; then
                echo "PASS: ssh-keygen reads the key the MEGA65 wrote ($skname)"
                passed=$((passed + 1))
            else
                echo "FAIL: ssh-keygen reading the key the MEGA65 wrote ($skname)"
                failed=$((failed + 1))
            fi
        fi
    else
        echo "FAIL: test_ssh_key_xemu.c $skname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: <crypto.h>'s AES-256-CTR (FIPS 197, SP 800-38A) and bcrypt_pbkdf
# (OpenBSD's vector; #941)
for bcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bcname bcflags <<< "$bcmode"
    echo "Testing test_bcrypt_xemu.c ($bcname)..."
    xemu_case "FAIL: test_bcrypt_xemu.c $bcname (compilation/linking failed)" "src/test-resources/test_bcrypt_xemu.c" "build/test/test_bcrypt_${bcname}_xemu.prg" "$bcflags" -- "test_bcrypt_$bcname" "build/test/test_bcrypt_${bcname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <ssh.h>'s keys with a passphrase (#941): a key ssh-keygen made
# (PCKEYP, -a 1 -N secret) read, keys written and read back; then the PC's
# ssh-keygen -y -P reads MYKEYP and gives MYKEYP.PUB's line
for kpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r kpname kpflags <<< "$kpmode"
    kpd="build/test/test_ssh_keypass_${kpname}.d81"
    rm -f "$kpd"
    echo "Testing test_ssh_keypass_xemu.c ($kpname)..."
    if ./bin/disk45 create "$kpd" -n KEYS >/dev/null 2>&1 &&
       ./bin/disk45 add "$kpd" src/test-resources/test_ssh_keypass_pc.seq PCKEYP >/dev/null 2>&1 &&
       compile_link_test "src/test-resources/test_ssh_keypass_xemu.c" "build/test/test_ssh_keypass_${kpname}_xemu.prg" "$kpflags"; then
        XEMU_SYNC=1 run_xemu_test "test_ssh_keypass_$kpname" "build/test/test_ssh_keypass_${kpname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA" \
            -8 "$PWD/$kpd"
        if command -v ssh-keygen >/dev/null 2>&1; then
            rm -f "build/test/test_ssh_keypass_${kpname}.key" "build/test/test_ssh_keypass_${kpname}.pub"
            if ./bin/disk45 extract "$kpd" MYKEYP "build/test/test_ssh_keypass_${kpname}.key" >/dev/null 2>&1 &&
               ./bin/disk45 extract "$kpd" MYKEYP.PUB "build/test/test_ssh_keypass_${kpname}.pub" >/dev/null 2>&1 &&
               chmod 600 "build/test/test_ssh_keypass_${kpname}.key" &&
               [ "$(ssh-keygen -y -P megasecret -f "build/test/test_ssh_keypass_${kpname}.key" 2>/dev/null)" = "$(cat "build/test/test_ssh_keypass_${kpname}.pub")" ]; then
                echo "PASS: ssh-keygen reads the key with a passphrase the MEGA65 wrote ($kpname)"
                passed=$((passed + 1))
            else
                echo "FAIL: ssh-keygen reading the key with a passphrase the MEGA65 wrote ($kpname)"
                failed=$((failed + 1))
            fi
        fi
    else
        echo "FAIL: test_ssh_keypass_xemu.c $kpname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: <ssh.h>'s client (#912) against a server the program plays (the
# conversation made by src/test/gen_ssh_test.py)
for shmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sshname sshflags <<< "$shmode"
    echo "Testing test_ssh_xemu.c ($sshname)..."
    xemu_case "FAIL: test_ssh_xemu.c $sshname (compilation/linking failed)" "src/test-resources/test_ssh_xemu.c" "build/test/test_ssh_${sshname}_xemu.prg" "$sshflags" -- "test_ssh_$sshname" "build/test/test_ssh_${sshname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the same with <ssh.h>'s SSH_LOW_RAM: the work areas at $0400-$14F6
# instead of the BSS (filled with $FF first, put back after)
for shmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sshname sshflags <<< "$shmode"
    echo "Testing test_ssh_xemu.c -DLOW ($sshname)..."
    xemu_case "FAIL: test_ssh_xemu.c -DLOW $sshname (compilation/linking failed)" "src/test-resources/test_ssh_xemu.c" "build/test/test_ssh_low_${sshname}_xemu.prg" "-DLOW $sshflags" -- "test_ssh_low_$sshname" "build/test/test_ssh_low_${sshname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the same logging in with ssh_auth_publickey (#939): a key refused,
# another taken, the signed requests checked byte for byte (and with
# SSH_LOW_RAM, the message signed built in the client's low work area)
for shmode in "zp|" "stack|-fno-zpcall" "low|-DLOW"; do
    IFS='|' read -r sshname sshflags <<< "$shmode"
    echo "Testing test_ssh_xemu.c -DPUBKEY ($sshname)..."
    xemu_case "FAIL: test_ssh_xemu.c -DPUBKEY $sshname (compilation/linking failed)" "src/test-resources/test_ssh_xemu.c" "build/test/test_ssh_pk_${sshname}_xemu.prg" "-DPUBKEY $sshflags" -- "test_ssh_pk_$sshname" "build/test/test_ssh_pk_${sshname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a channel without a terminal (#1126) and its stderr (#1127):
# ssh_exec / ssh_subsystem, ssh_eof, ssh_recv_stderr (stderr kept, or passed
# over), against the same kind of conversation (gen_ssh_test.py exec)
for shmode in "zp|" "stack|-fno-zpcall" "low|-DLOW"; do
    IFS='|' read -r sshname sshflags <<< "$shmode"
    echo "Testing test_ssh_xemu.c -DEXEC ($sshname)..."
    xemu_case "FAIL: test_ssh_xemu.c -DEXEC $sshname (compilation/linking failed)" "src/test-resources/test_ssh_xemu.c" "build/test/test_ssh_ex_${sshname}_xemu.prg" "-DEXEC $sshflags" -- "test_ssh_ex_$sshname" "build/test/test_ssh_ex_${sshname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done


# Test: <ssh.h>'s known-hosts file (#914): ssh_known_host / _add on a disk
# with OpenSSH lines (src/test-resources/test_ssh_known_hosts.seq as HOSTS)
rm -f build/test/test_ssh_known.d81
if ./bin/disk45 create build/test/test_ssh_known.d81 -n "KNOWN" >/dev/null 2>&1 &&
   ./bin/disk45 add build/test/test_ssh_known.d81 src/test-resources/test_ssh_known_hosts.seq HOSTS >/dev/null 2>&1; then
    for shmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r sshname sshflags <<< "$shmode"
        echo "Testing test_ssh_known_xemu.c ($sshname)..."
        xemu_case "FAIL: test_ssh_known_xemu.c $sshname (compilation/linking failed)" "src/test-resources/test_ssh_known_xemu.c" "build/test/test_ssh_known_${sshname}_xemu.prg" "$sshflags" -- "test_ssh_known_$sshname" "build/test/test_ssh_known_${sshname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA" -8 "$PWD/build/test/test_ssh_known.d81"
    done
else
    echo "FAIL: test_ssh_known_xemu.c (disk45 failed)"
    failed=$((failed + 1))
fi
# The same with ssh_known.s45 in a mapped overlay (ln45 --far-object, as
# examples/mega65/c/sshterm links it): its disk I/O and the KERNAL reading its
# file names from the window; a disk each (the overlay file on it)
for shmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sshname sshflags <<< "$shmode"
    echo "Testing test_ssh_known_xemu.c, ssh_known far ($sshname)..."
    kfd=build/test/ssh_known_far_$sshname
    rm -rf $kfd; mkdir -p $kfd
    if $CC $sshflags -Wl,--far-object=_ssh_known_host src/test-resources/test_ssh_known_xemu.c -o $kfd/kf.prg >/dev/null 2>&1 &&
       ./bin/disk45 create $kfd/kf.d81 -n "KNOWN" >/dev/null 2>&1 &&
       ./bin/disk45 add $kfd/kf.d81 src/test-resources/test_ssh_known_hosts.seq HOSTS >/dev/null 2>&1 &&
       ./bin/disk45 add $kfd/kf.d81 $kfd/kf.ov1 KF.OV1 >/dev/null 2>&1; then
        run_xemu_test "test_ssh_known_far_$sshname" "$kfd/kf.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA" -8 "$PWD/$kfd/kf.d81"
    else
        echo "FAIL: test_ssh_known_xemu.c far $sshname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: __striped arrays (#767): one byte plane per byte of the element
for stmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r stname stflags <<< "$stmode"
    echo "Testing test_striped_xemu.c ($stname)..."
    xemu_case "FAIL: test_striped_xemu.c $stname (compilation/linking failed)" "src/test-resources/test_striped_xemu.c" "build/test/test_striped_${stname}_xemu.prg" "$stflags" -- "test_striped_$stname" "build/test/test_striped_${stname}_xemu.prg" "C0C0" 14 "01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: -fauto-striped (#1272): static arrays used only as a[i] / a[i].m /
# sizeof kept as __striped at -O2 / -O3 / -Os, the others as written; the
# same results at -O0 and with -fno-auto-striped
for asmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O3||-O3" "zp_Os||-Os" "zp_nolto||-O2 -fno-lto" "zp_O0||-O0" "zp_off||-O2 -fno-auto-striped"; do
    IFS='|' read -r asname asconv asopt <<< "$asmode"
    echo "Testing test_auto_striped_xemu.c ($asname; #1272)..."
    xemu_case "FAIL: test_auto_striped_xemu.c $asname (compilation/linking failed)" "src/test-resources/test_auto_striped_xemu.c" "build/test/test_auto_striped_${asname}_xemu.prg" "$asconv $asopt" -- "test_auto_striped_$asname" "build/test/test_auto_striped_${asname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: <crypto.h>'s crypto_random (the hardware RNG through SHA-256; #877)
for crmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r crname crflags <<< "$crmode"
    echo "Testing test_crypto_random_xemu.c ($crname)..."
    xemu_case "FAIL: test_crypto_random_xemu.c $crname (compilation/linking failed)" "src/test-resources/test_crypto_random_xemu.c" "build/test/test_crypto_random_${crname}_xemu.prg" "$crflags" -- "test_crypto_random_$crname" "build/test/test_crypto_random_${crname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: <time.h>'s clock_us (frames and the raster line)
for cumode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cuname cuflags <<< "$cumode"
    echo "Testing test_clock_us_xemu.c ($cuname)..."
    xemu_case "FAIL: test_clock_us_xemu.c $cuname (compilation/linking failed)" "src/test-resources/test_clock_us_xemu.c" "build/test/test_clock_us_${cuname}_xemu.prg" "$cuflags" -- "test_clock_us_$cuname" "build/test/test_clock_us_${cuname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: <conio.h>'s videomode (the KERNAL's ESC 4 / 8 / 5) and the far
# heap keeping the 80x50 screen ($40000-$41FFF) and the KERNAL's regions
for vmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vmname vmflags <<< "$vmmode"
    echo "Testing test_videomode_xemu.c ($vmname)..."
    xemu_case "FAIL: test_videomode_xemu.c $vmname (compilation/linking failed)" "src/test-resources/test_videomode_xemu.c" "build/test/test_videomode_${vmname}_xemu.prg" "$vmflags" -- "test_videomode_$vmname" "build/test/test_videomode_${vmname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: the rest of cc65's conio (gotox/gotoy, cputcxy, lines, hex,
# cpeek*, vcprintf with %f, cgets / cscanf from the KERNAL keyboard buffer,
# conio_set_width, the earlier names)
for ccmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ccname ccflags <<< "$ccmode"
    echo "Testing test_conio_cc65_xemu.c ($ccname)..."
    xemu_case "FAIL: test_conio_cc65_xemu.c $ccname (compilation/linking failed)" "src/test-resources/test_conio_cc65_xemu.c" "build/test/test_conio_cc65_${ccname}_xemu.prg" "$ccflags" -- "test_conio_cc65_$ccname" "build/test/test_conio_cc65_${ccname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: cc65's string / stdlib / ctype / inttypes / signal / locale / time
# functions and crc32
for fmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fname fflags <<< "$fmode"
    echo "Testing test_far_cast_store_xemu.c ($fname)..."
    xemu_case "FAIL: test_far_cast_store_xemu.c $fname (compilation/linking failed)" "src/test-resources/test_far_cast_store_xemu.c" "build/test/test_far_cast_store_${fname}_xemu.prg" "$fflags" -- "test_far_cast_store_$fname" "build/test/test_far_cast_store_${fname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done
for gmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r gname gflags <<< "$gmode"
    echo "Testing test_cc65_gaps_xemu.c ($gname)..."
    xemu_case "FAIL: test_cc65_gaps_xemu.c $gname (compilation/linking failed)" "src/test-resources/test_cc65_gaps_xemu.c" "build/test/test_cc65_gaps_${gname}_xemu.prg" "$gflags" -- "test_cc65_gaps_$gname" "build/test/test_cc65_gaps_${gname}_xemu.prg" "C0C0" 14 "01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <serial.h> on the buffered UART, xemu's -serialtcp connected to
# serial_echo.py (a byte back XOR $55 for each one sent)
for smode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sname sflags <<< "$smode"
    echo "Testing test_serial_xemu.c ($sname)..."
    sport="build/test/serial_echo_${sname}.port"
    rm -f "$sport"
    python3 src/test/serial_echo.py "$sport" 30 &
    for i in $(seq 50); do [ -s "$sport" ] && break; sleep 0.1; done
    xemu_case "FAIL: test_serial_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_serial_xemu.c" "build/test/test_serial_${sname}_xemu.prg" "$sflags" -- "test_serial_$sname" "build/test/test_serial_${sname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA" -serialtcp "127.0.0.1:$(cat "$sport" 2>/dev/null)"
done

# Test: adler32, joystick.h, sleep, getopt, cc65's cbm_k_ / cbm_load /
# cbm_save (an empty D81 as drive 8)
for mmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r mname mflags <<< "$mmode"
    echo "Testing test_cc65_more_xemu.c ($mname)..."
    compile_link_test "src/test-resources/test_cc65_more_xemu.c" "build/test/test_cc65_more_${mname}_xemu.prg" "$mflags"
    if [ $? -eq 0 ] && rm -f "build/test/test_cc65_more_${mname}.d81" &&
       ./bin/disk45 create "build/test/test_cc65_more_${mname}.d81" -n "MORE" >/dev/null 2>&1; then
        run_xemu_test "test_cc65_more_$mname" "build/test/test_cc65_more_${mname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_cc65_more_${mname}.d81"
    else
        echo "FAIL: test_cc65_more_xemu.c $mname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: the cbm_k_ wrappers test_cc65_more_xemu.c does not reach: settim, a
# file through the channel (ckout / bsout / basin / clrch) and through the
# serial bus by hand (listen / second / ciout / talk / tksa / acptr ...),
# cbm_k_save, clall, udtim (the STOP key) and scnkey (the modifier keys),
# each checked against what the MEGA65 KERNAL does (an empty D81 as drive 8)
for kmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r kname kflags <<< "$kmode"
    echo "Testing test_cbmk_xemu.c ($kname)..."
    compile_link_test "src/test-resources/test_cbmk_xemu.c" "build/test/test_cbmk_${kname}_xemu.prg" "$kflags"
    if [ $? -eq 0 ] && rm -f "build/test/test_cbmk_${kname}.d81" &&
       ./bin/disk45 create "build/test/test_cbmk_${kname}.d81" -n "CBMK" >/dev/null 2>&1; then
        run_xemu_test "test_cbmk_$kname" "build/test/test_cbmk_${kname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" \
            -8 "$PWD/build/test/test_cbmk_${kname}.d81"
    else
        echo "FAIL: test_cbmk_xemu.c $kname (build failed)"
        failed=$((failed + 1))
    fi
done

# Test: headers implemented from the future ones (#645): <event_system.h>,
# <mem_pool.h>, <mega65_version.h> (xemu: model 3, "Xemu"), <hw_raster.h>
# (the library's raster interrupt handler: __interrupt functions and plain
# callbacks at lines, the KERNAL's handler still once a frame),
# <hw_scroll.h> (the VIC-IV's pointers and text position)
for fmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fname fflags <<< "$fmode"
    for ft in "event_system|7|01 01 01 01 01 01 AA" "mem_pool|7|01 01 01 01 01 01 AA" \
              "mega65_version|6|01 01 01 01 01 AA" "hw_raster|9|01 01 01 01 01 01 01 01 AA" \
              "hw_scroll|7|01 01 01 01 01 01 AA"; do
        IFS='|' read -r ftn ftb ftx <<< "$ft"
        echo "Testing test_${ftn}_xemu.c ($fname)..."
        xemu_case "FAIL: test_${ftn}_xemu.c $fname (compilation/linking failed)" "src/test-resources/test_${ftn}_xemu.c" "build/test/test_${ftn}_${fname}_xemu.prg" "$fflags" -- "test_${ftn}_$fname" "build/test/test_${ftn}_${fname}_xemu.prg" "C0C0" "$ftb" "$ftx"
    done
done

# Test: <tgi.h>'s tgi_polygon and <tgi3d.h> (#848): polygons filled (a
# rectangle, a triangle, a U, clipped, a pentagram, 640x200 and a pattern),
# every pixel of a box around each compared; a cube in wireframe, hidden-line
# and flat shading (its projected corners, the edges and faces drawn)
for tmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tname tflags <<< "$tmode"
    for tt in "tgi_polygon|8|01 01 01 01 01 01 01 AA" "tgi3d|7|01 01 01 01 01 01 AA"; do
        IFS='|' read -r ttn ttb ttx <<< "$tt"
        echo "Testing test_${ttn}_xemu.c ($tname)..."
        xemu_case "FAIL: test_${ttn}_xemu.c $tname (compilation/linking failed)" "src/test-resources/test_${ttn}_xemu.c" "build/test/test_${ttn}_${tname}_xemu.prg" "$tflags" -- "test_${ttn}_$tname" "build/test/test_${ttn}_${tname}_xemu.prg" "C0C0" "$ttb" "$ttx"
    done
done

# Test: <sprites.h>'s multiplexer, vspr_* (#849): two of the program's
# raster functions take copies of the hardware sprites' registers (the rows
# loaded by then), sorting, dropping, hidden sprites, other lines going on,
# vspr_done; the sprites shown (collisions with a text row)
for vmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vname vflags <<< "$vmode"
    echo "Testing test_vspr_xemu.c ($vname)..."
    xemu_case "FAIL: test_vspr_xemu.c $vname (compilation/linking failed)" "src/test-resources/test_vspr_xemu.c" "build/test/test_vspr_${vname}_xemu.prg" "$vflags" -- "test_vspr_$vname" "build/test/test_vspr_${vname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: <hw_audio_mixer.h> (the SIDs' gains in the audio mixer, read back),
# <hw_peripherals.h> and <input.h>'s joystick port functions (#645)
for gmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r gname gflags <<< "$gmode"
    for gt in hw_audio_mixer hw_peripherals; do
        echo "Testing test_${gt}_xemu.c ($gname)..."
        xemu_case "FAIL: test_${gt}_xemu.c $gname (compilation/linking failed)" "src/test-resources/test_${gt}_xemu.c" "build/test/test_${gt}_${gname}_xemu.prg" "$gflags" -- "test_${gt}_$gname" "build/test/test_${gt}_${gname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    done
done

# Test: <hw_io.h> (#645) on a scratch SD card image (never xemu's own): the
# ROM, MEGA65.D81 as drive 0 (the F011), HWIO.BIN for the hypervisor's
# loadfile; the program's SD write goes to a sector before the first
# partition and is put back. Needs xemu's MEGA65.ROM
XEMU_ROM="${XEMU_PREF_DIR:-$HOME/.local/share/xemu-lgb/mega65}/MEGA65.ROM"
if [ -f "$XEMU_ROM" ]; then
    for hmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r hname hflags <<< "$hmode"
        echo "Testing test_hw_io_xemu.c ($hname)..."
        HSD=build/test/test_hw_io_$hname.img
        rm -f "$HSD" "build/test/test_hw_io_$hname.d81"
        python3 -c "import sys; open(sys.argv[1],'wb').write(bytes(i*7 for i in range(16)))" build/test/test_hw_io.bin
        if ./bin/disk45 sd create "$HSD" 64M --onboarded >/dev/null 2>&1 &&
           ./bin/disk45 sd add "$HSD" "$XEMU_ROM" MEGA65.ROM >/dev/null 2>&1 &&
           ./bin/disk45 create "build/test/test_hw_io_$hname.d81" -n HWIO >/dev/null 2>&1 &&
           ./bin/disk45 sd add "$HSD" "build/test/test_hw_io_$hname.d81" MEGA65.D81 >/dev/null 2>&1 &&
           ./bin/disk45 sd add "$HSD" build/test/test_hw_io.bin HWIO.BIN >/dev/null 2>&1 &&
           compile_link_test "src/test-resources/test_hw_io_xemu.c" "build/test/test_hw_io_${hname}_xemu.prg" "$hflags"; then
            run_xemu_test "test_hw_io_$hname" "build/test/test_hw_io_${hname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" \
                -sdimg "$PWD/$HSD" -defd81fromsd -romfromsd
        else
            echo "FAIL: test_hw_io_xemu.c $hname (build failed)"
            failed=$((failed + 1))
        fi
    done
fi

# Test: <tgi.h>'s generic drivers (the text screens with block characters,
# the VIC-II bitmap modes, the shared drawing, tgi_copyrect) and <rrb.h>
# (#645)
for tmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tname tflags <<< "$tmode"
    for tt in tgi_modes rrb; do
        echo "Testing test_${tt}_xemu.c ($tname)..."
        xemu_case "FAIL: test_${tt}_xemu.c $tname (compilation/linking failed)" "src/test-resources/test_${tt}_xemu.c" "build/test/test_${tt}_${tname}_xemu.prg" "$tflags" -- "test_${tt}_$tname" "build/test/test_${tt}_${tname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    done
done

# Test: sizeof of a string literal inside a larger integer constant
# expression: array sizes, enum values, _Static_assert, case labels (#749)
for zmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zname zflags <<< "$zmode"
    echo "Testing test_sizeof_string_xemu.c ($zname)..."
    xemu_case "FAIL: test_sizeof_string_xemu.c $zname (compilation/linking failed)" "src/test-resources/test_sizeof_string_xemu.c" "build/test/test_sizeof_string_${zname}_xemu.prg" "$zflags" -- "test_sizeof_string_$zname" "build/test/test_sizeof_string_${zname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: C23 literals and keywords: binary constants, digit separators,
# static_assert without a message, bool / true / false / nullptr (#799-#802)
for zmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zname zflags <<< "$zmode"
    echo "Testing test_c23_syntax_xemu.c ($zname)..."
    xemu_case "FAIL: test_c23_syntax_xemu.c $zname (compilation/linking failed)" "src/test-resources/test_c23_syntax_xemu.c" "build/test/test_c23_syntax_${zname}_xemu.prg" "$zflags" -- "test_c23_syntax_$zname" "build/test/test_c23_syntax_${zname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: functions returning a function pointer declared without a typedef,
# T (*f(params))(sig): prototypes, definitions, calls through the result (#752)
for zmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zname zflags <<< "$zmode"
    echo "Testing test_fnret_fnptr_xemu.c ($zname)..."
    xemu_case "FAIL: test_fnret_fnptr_xemu.c $zname (compilation/linking failed)" "src/test-resources/test_fnret_fnptr_xemu.c" "build/test/test_fnret_fnptr_${zname}_xemu.prg" "$zflags" -- "test_fnret_fnptr_$zname" "build/test/test_fnret_fnptr_${zname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: ZP-convention asm calling C functions with arguments: ln45's
# zp_call -> stack_call bridges, a tail call ca45 made a jmp too (#753)
for zmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zname zflags <<< "$zmode"
    echo "Testing test_asm_calls_c_xemu.c ($zname)..."
    xemu_case "FAIL: test_asm_calls_c_xemu.c $zname (compilation/linking failed)" "src/test-resources/test_asm_calls_c_xemu.c" "build/test/test_asm_calls_c_${zname}_xemu.prg" "$zflags" "src/test-resources/test_asm_calls_c.s45" -- "test_asm_calls_c_$zname" "build/test/test_asm_calls_c_${zname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: scanf / vscanf on stdin (keys typed into the KERNAL's buffer),
# vsscanf, fflush, putc / getc (#750); far_attic_hook after far_attic_init
for smode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sname sflags <<< "$smode"
    echo "Testing test_stdin_scanf_xemu.c ($sname)..."
    xemu_case "FAIL: test_stdin_scanf_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_stdin_scanf_xemu.c" "build/test/test_stdin_scanf_${sname}_xemu.prg" "$sflags" -- "test_stdin_scanf_$sname" "build/test/test_stdin_scanf_${sname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    echo "Testing test_far_attic_hook_xemu.c ($sname)..."
    xemu_case "FAIL: test_far_attic_hook_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_far_attic_hook_xemu.c" "build/test/test_far_attic_hook_${sname}_xemu.prg" "$sflags" -- "test_far_attic_hook_$sname" "build/test/test_far_attic_hook_${sname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: the tune player's controls for a game (api_xemu.c): tune_volume
# (the SIDs' and the digi voices'), tune_fade and tune_fading, tune_borrow
# (the voice left alone, then the music's), tune_queue (the next tune at
# the bar line, not before), tune_voice_stop / _play / _busy, tune_filter,
# in both conventions
for apmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r apname aplib apflags <<< "$apmode"
    echo "Testing the tune player's controls (api_$apname)..."
    TD=build/test/tune
    mkdir -p $TD/api
    if ./bin/tune45 convert src/test-resources/tune/api.txt -o $TD/api/music.c >/dev/null 2>&1 &&
       $CC $apflags -I$TD/api -c src/test-resources/tune/api_xemu.c -o $TD/api_$apname.o45 &&
       $CC $apflags -I$TD/api -c $TD/api/music.c -o $TD/apimusic_$apname.o45 &&
       ./bin/ln45 -basic -o $TD/api_$apname.prg $TD/api_$apname.o45 $TD/apimusic_$apname.o45 $aplib >/dev/null; then
        run_xemu_test "tune_api_$apname" "$TD/api_$apname.prg" "C0C0" 17 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: the tune player's controls (api_$apname): build failed"
        failed=$((failed + 1))
    fi
done

# Test: <font.h> (#466) with fonts font45 makes from tiny.txt: font_from,
# widths, drawing into bank 4 (clipping, the ramp), font_install / font_select
mkdir -p build/test/font
if ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --proportional -o build/test/font/tiny.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 2 --range 193-193 -o build/test/font/tiny2.c >/dev/null 2>&1; then
    for fmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r fname fflags <<< "$fmode"
        echo "Testing test_font_xemu.c ($fname)..."
        xemu_case "FAIL: test_font_xemu.c $fname (compilation/linking failed)" "src/test-resources/test_font_xemu.c" "build/test/test_font_${fname}_xemu.prg" "$fflags -Ibuild/test/font" "build/test/font/tiny.c build/test/font/tiny2.c" -- "test_font_$fname" "build/test/test_font_${fname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
        echo "Testing test_font_tgi_xemu.c ($fname; #656)..."
        xemu_case "FAIL: test_font_tgi_xemu.c $fname (compilation/linking failed)" "src/test-resources/test_font_tgi_xemu.c" "build/test/test_font_tgi_${fname}_xemu.prg" "$fflags -Ibuild/test/font" "build/test/font/tiny.c build/test/font/tiny2.c" -- "test_font_tgi_$fname" "build/test/test_font_tgi_${fname}_xemu.prg" "C0C0" 8 "01 02 03 04 05 06 07 AA"
    done
else
    echo "FAIL: test_font_xemu.c: font45 failed"
    failed=$((failed + 1))
fi

# Test: <font.h>'s glyph sets (font45 --fcm: font_put_cells), font_draw_fcm /
# font_draw_ncm, font_load (a font file and a packed one, from a disk)
FC=build/test/fontc
mkdir -p $FC
rm -f $FC/fonts.d81
if ./bin/font45 convert --segments 7 --size 16 --bpp 2 --fcm --palette 16,3 --range 48-57 -o $FC/seg.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --proportional -o $FC/tiny.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --proportional --load-at 0x2000 -o $FC/font.prg >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --proportional --pack 0x46000 --load-at 0x2000 -o $FC/fpack.prg >/dev/null 2>&1 &&
   ./bin/disk45 create $FC/fonts.d81 -n FONTS >/dev/null 2>&1 &&
   ./bin/disk45 add $FC/fonts.d81 $FC/font.prg FONT -p >/dev/null 2>&1 &&
   ./bin/disk45 add $FC/fonts.d81 $FC/fpack.prg FPACK -p >/dev/null 2>&1; then
    for fcmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r fcname fcflags <<< "$fcmode"
        echo "Testing test_font_cells_xemu.c ($fcname)..."
        xemu_case "FAIL: test_font_cells_xemu.c $fcname (compilation/linking failed)" "src/test-resources/test_font_cells_xemu.c" "build/test/test_font_cells_${fcname}_xemu.prg" "$fcflags -I$FC" "$FC/seg.c $FC/tiny.c" -- "test_font_cells_$fcname" "build/test/test_font_cells_${fcname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA" -8 "$PWD/$FC/fonts.d81"
    done
else
    echo "FAIL: test_font_cells_xemu.c: font45 or disk45 failed"
    failed=$((failed + 1))
fi

# Test: <font.h> in assembly (font.s45) against the C it replaced: font_from,
# widths, the three ways of drawing (each edge of the clip, ramps), font_put_cells
FR=build/test/fontr
mkdir -p $FR
if ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --proportional -o $FR/tiny.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --range 48-57 -o $FR/seg2.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 4 --range 48-57 -o $FR/seg4.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --fcm --palette 16,3 --range 48-57 -o $FR/segf.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --proportional --fcm --range 193-201 -o $FR/tinyf.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --proportional --ncm --palette 3,1 --range 193-201 -o $FR/tinyn.c >/dev/null 2>&1; then
    for frmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r frname frflags <<< "$frmode"
        echo "Testing test_font_ref_xemu.c ($frname)..."
        xemu_case "FAIL: test_font_ref_xemu.c $frname (compilation/linking failed)" "src/test-resources/test_font_ref_xemu.c" "build/test/test_font_ref_${frname}_xemu.prg" "$frflags -I$FR" "$FR/tiny.c $FR/seg2.c $FR/seg4.c $FR/segf.c $FR/tinyf.c $FR/tinyn.c" -- "test_font_ref_$frname" "build/test/test_font_ref_${frname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    done
else
    echo "FAIL: test_font_ref_xemu.c: font45 failed"
    failed=$((failed + 1))
fi

# Test: basic45 --compile's number reader in assembly (basic_fin.s45, #369)
# against the C library's strtof: the same bytes and end for 50 texts
for bfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bfname bfflags <<< "$bfmode"
    echo "Testing test_basic_fin_xemu.c ($bfname)..."
    xemu_case "FAIL: test_basic_fin_xemu.c $bfname (compilation/linking failed)" "src/test-resources/test_basic_fin_xemu.c" "build/test/test_basic_fin_${bfname}_xemu.prg" "$bfflags" -- "test_basic_fin_$bfname" "build/test/test_basic_fin_${bfname}_xemu.prg" "C0C0" 3 "00 00 AA"
done

# Test: #548 (a loop over an array of structs: a pointer stepped by sizeof)
# and #552 (shared routines for repeated multiply shapes) compute the same
for lsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lsname lsflags <<< "$lsmode"
    echo "Testing test_lsr_struct_xemu.c ($lsname)..."
    xemu_case "FAIL: test_lsr_struct_xemu.c $lsname (compilation/linking failed)" "src/test-resources/test_lsr_struct_xemu.c" "build/test/test_lsr_struct_${lsname}_xemu.prg" "$lsflags" -- "test_lsr_struct_$lsname" "build/test/test_lsr_struct_${lsname}_xemu.prg" "C0C0" 9 "00 00 00 00 00 00 00 00 AA"
    echo "Testing test_mul_shapes_xemu.c ($lsname)..."
    xemu_case "FAIL: test_mul_shapes_xemu.c $lsname (compilation/linking failed)" "src/test-resources/test_mul_shapes_xemu.c" "build/test/test_mul_shapes_${lsname}_xemu.prg" "$lsflags" -- "test_mul_shapes_$lsname" "build/test/test_mul_shapes_${lsname}_xemu.prg" "C0C0" 7 "00 00 00 00 00 00 AA"
done

# Test: #547 (8-bit narrowing through >> and 16-bit operands), #549 (abs,y
# in loops), #550 (widened shifts), #551 (CSE across && / ||) compute the same
for ndmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ndname ndflags <<< "$ndmode"
    echo "Testing test_narrow_demand_xemu.c ($ndname)..."
    xemu_case "FAIL: test_narrow_demand_xemu.c $ndname (compilation/linking failed)" "src/test-resources/test_narrow_demand_xemu.c" "build/test/test_narrow_demand_${ndname}_xemu.prg" "$ndflags" -- "test_narrow_demand_$ndname" "build/test/test_narrow_demand_${ndname}_xemu.prg" "C0C0" 11 "00 00 00 00 00 00 00 00 00 00 AA"
done

# Test: #676 (unsigned long)x << k, x staged where the destination starts
for swmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r swname swflags <<< "$swmode"
    echo "Testing test_shl_widen_xemu.c ($swname)..."
    xemu_case "FAIL: test_shl_widen_xemu.c $swname (compilation/linking failed)" "src/test-resources/test_shl_widen_xemu.c" "build/test/test_shl_widen_${swname}_xemu.prg" "$swflags" -- "test_shl_widen_$swname" "build/test/test_shl_widen_${swname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: the code #542-#545 made smaller (dead loads, cmp #0, array + offset,
# p[-k] through p - 256) computes the same
for cwmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cwname cwflags <<< "$cwmode"
    echo "Testing test_codegen_waste_xemu.c ($cwname)..."
    xemu_case "FAIL: test_codegen_waste_xemu.c $cwname (compilation/linking failed)" "src/test-resources/test_codegen_waste_xemu.c" "build/test/test_codegen_waste_${cwname}_xemu.prg" "$cwflags" -- "test_codegen_waste_$cwname" "build/test/test_codegen_waste_${cwname}_xemu.prg" "C0C0" 17 "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 AA"
done

# Test: HEX$ / STRBIN$, DEC, INSTR and the logical operators' integer in
# assembly (basic_fns.s45, #369) against their former C as the reference
for bsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bsname bsflags <<< "$bsmode"
    echo "Testing test_basic_fns_xemu.c ($bsname)..."
    xemu_case "FAIL: test_basic_fns_xemu.c $bsname (compilation/linking failed)" "src/test-resources/test_basic_fns_xemu.c" "build/test/test_basic_fns_${bsname}_xemu.prg" "$bsflags" -- "test_basic_fns_$bsname" "build/test/test_basic_fns_${bsname}_xemu.prg" "C0C0" 5 "00 00 00 00 AA"
done

# Test: INPUT's and READ's items in assembly (basic_items.s45, #369) against
# their former C as the reference
for bimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r biname biflags <<< "$bimode"
    echo "Testing test_basic_items_xemu.c ($biname)..."
    xemu_case "FAIL: test_basic_items_xemu.c $biname (compilation/linking failed)" "src/test-resources/test_basic_items_xemu.c" "build/test/test_basic_items_${biname}_xemu.prg" "$biflags" -- "test_basic_items_$biname" "build/test/test_basic_items_${biname}_xemu.prg" "C0C0" 3 "00 00 AA"
done

# Test: TI, CLR TI, TI$ and SLEEP in assembly (basic_ti.s45, #369) against
# their former C as the reference
for btmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r btname btflags <<< "$btmode"
    echo "Testing test_basic_ti_xemu.c ($btname)..."
    xemu_case "FAIL: test_basic_ti_xemu.c $btname (compilation/linking failed)" "src/test-resources/test_basic_ti_xemu.c" "build/test/test_basic_ti_${btname}_xemu.prg" "$btflags" -- "test_basic_ti_$btname" "build/test/test_basic_ti_${btname}_xemu.prg" "C0C0" 6 "00 00 00 00 00 AA"
done

# Test: tgi_bar's fill patterns (both drivers), gets / gets_s from the
# KERNAL's keyboard buffer, heapfree, ftoa
for tpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tpname tpflags <<< "$tpmode"
    echo "Testing test_tgi_pattern_xemu.c ($tpname)..."
    xemu_case "FAIL: test_tgi_pattern_xemu.c $tpname (compilation/linking failed)" "src/test-resources/test_tgi_pattern_xemu.c" "build/test/test_tgi_pattern_${tpname}_xemu.prg" "$tpflags" -- "test_tgi_pattern_$tpname" "build/test/test_tgi_pattern_${tpname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: <tgi.h>'s images (#756): tgi_getimage / tgi_putimage / tgi_putimage_scaled
# on 320x200 (DMA a column), 640x200 (byte columns, nibbles) and a generic
# driver (bitplanes), clipped, masked, scaled, from bank 4/5
for timode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tiname tiflags <<< "$timode"
    echo "Testing test_tgi_image_xemu.c ($tiname)..."
    xemu_case "FAIL: test_tgi_image_xemu.c $tiname (compilation/linking failed)" "src/test-resources/test_tgi_image_xemu.c" "build/test/test_tgi_image_${tiname}_xemu.prg" "$tiflags" -- "test_tgi_image_$tiname" "build/test/test_tgi_image_${tiname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: <bob.h>'s software sprites (#756): bob_blit (save-under, restore from
# attic RAM, none), depth, hot spots, clipping, animation, collisions, 4 bpp
# bobs at 640x200, bob_hw on the hardware sprites
for bbmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bbname bbflags <<< "$bbmode"
    echo "Testing test_bob_xemu.c ($bbname)..."
    xemu_case "FAIL: test_bob_xemu.c $bbname (compilation/linking failed)" "src/test-resources/test_bob_xemu.c" "build/test/test_bob_${bbname}_xemu.prg" "$bbflags" -- "test_bob_$bbname" "build/test/test_bob_${bbname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: <bob.h>'s bob_rrb and <tgi.h>'s TGI_IOCTL_RRB / TGI_IOCTL_SCREEN
# (#756): the rows' RRB cells, a bob's GOTOX tokens and characters (Y offset,
# clipping, depth, two sets), bob_chars_from_rows, 640x200
for brmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r brname brflags <<< "$brmode"
    echo "Testing test_bob_rrb_xemu.c ($brname)..."
    xemu_case "FAIL: test_bob_rrb_xemu.c $brname (compilation/linking failed)" "src/test-resources/test_bob_rrb_xemu.c" "build/test/test_bob_rrb_${brname}_xemu.prg" "$brflags" -- "test_bob_rrb_$brname" "build/test/test_bob_rrb_${brname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done
# Test: <particle.h>'s emitters (#757): spawning by a style, the motion, drag,
# the colour ramps, the rate, the screen's edges, the floor, drawing and
# erasing on the 320x200 full-colour driver, the presets
echo "Testing test_particle_xemu.c (<particle.h>; #757)..."
xemu_case "FAIL: test_particle_xemu.c (compilation/linking failed)" "src/test-resources/test_particle_xemu.c" "build/test/test_particle_xemu.prg" -- "test_particle" "build/test/test_particle_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
xemu_case "FAIL: test_particle_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_particle_xemu.c" "build/test/test_particle_stack_xemu.prg" "-fno-zpcall" -- "test_particle_stack" "build/test/test_particle_stack_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
# Test: <particle.h> on the 640x200 and generic drivers, particle_draw_with,
# the presets particle_smoke, particle_rain, particle_explosion (#757 step 2)
# Test: <http.h>'s http_get (#880) on a simulated server (tcp_sim.h's
# TCP_SIM_HTTP): Content-Length, chunked, to the close, redirects (to another
# port, a loop), the body callback stopping, EPROTO, EINVAL,
# EPROTONOSUPPORT, a 404
for htmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r htname htflags <<< "$htmode"
    echo "Testing test_http_xemu.c ($htname)..."
    xemu_case "FAIL: test_http_xemu.c $htname (compilation/linking failed)" "src/test-resources/test_http_xemu.c" "build/test/test_http_${htname}_xemu.prg" "$htflags" -- "test_http_$htname" "build/test/test_http_${htname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <net.h>'s net_irq (#882): the handler into the KERNAL's IRQ vector
# and out, chained with hw_raster's, the ring's far memory (xemu raises no
# Ethernet interrupt: the frames are a MEGA65's, src/test/hw/net_irq_hw.c);
# and the __dma_copy / __dma_fill builtins: interrupts held off while they
# start their job, the flag as it was after
for nimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r niname niflags <<< "$nimode"
    echo "Testing test_net_irq_xemu.c ($niname)..."
    xemu_case "FAIL: test_net_irq_xemu.c $niname (compilation/linking failed)" "src/test-resources/test_net_irq_xemu.c" "build/test/test_net_irq_${niname}_xemu.prg" "$niflags" -- "test_net_irq_$niname" "build/test/test_net_irq_${niname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    echo "Testing test_dma_builtin_xemu.c ($niname)..."
    xemu_case "FAIL: test_dma_builtin_xemu.c $niname (compilation/linking failed)" "src/test-resources/test_dma_builtin_xemu.c" "build/test/test_dma_builtin_${niname}_xemu.prg" "$niflags" -- "test_dma_builtin_$niname" "build/test/test_dma_builtin_${niname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: <tls.h>'s tls_close gives its record buffer back to the far heap
# (TLS itself is tested on a MEGA65)
for tlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tlname tlflags <<< "$tlmode"
    echo "Testing test_tls_xemu.c ($tlname)..."
    xemu_case "FAIL: test_tls_xemu.c $tlname (compilation/linking failed)" "src/test-resources/test_tls_xemu.c" "build/test/test_tls_${tlname}_xemu.prg" "$tlflags" -- "test_tls_$tlname" "build/test/test_tls_${tlname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: <time.h>'s calendar and strftime in assembly (time_cal.s45,
# strftime.s45) against the C they replaced (time_ref.h): gmtime across the
# time_t range, mktime round trips and normalizing, every strftime conversion
for tamode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r taname taflags <<< "$tamode"
    echo "Testing test_time_asm_xemu.c ($taname)..."
    xemu_case "FAIL: test_time_asm_xemu.c $taname (compilation/linking failed)" "src/test-resources/test_time_asm_xemu.c" "build/test/test_time_asm_${taname}_xemu.prg" "$taflags" -- "test_time_asm_$taname" "build/test/test_time_asm_${taname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a signed value read through & keeps its sign widened to long, and
# addresses compare unsigned (#1233); -O2 and -O0, both conventions
for asmode in "zp||-O2" "stack|-fno-zpcall|-O2" "zp_O0||-O0" "stack_O0|-fno-zpcall|-O0"; do
    IFS='|' read -r asname asconv asopt <<< "$asmode"
    echo "Testing test_addr_signed_xemu.c ($asname; #1233)..."
    xemu_case "FAIL: test_addr_signed_xemu.c $asname (compilation/linking failed)" "src/test-resources/test_addr_signed_xemu.c" "build/test/test_addr_signed_${asname}_xemu.prg" "$asconv $asopt" -- "test_addr_signed_$asname" "build/test/test_addr_signed_${asname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

echo "Testing test_particle_drv_xemu.c (<particle.h>'s drivers; #757)..."
xemu_case "FAIL: test_particle_drv_xemu.c (compilation/linking failed)" "src/test-resources/test_particle_drv_xemu.c" "build/test/test_particle_drv_xemu.prg" -- "test_particle_drv" "build/test/test_particle_drv_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
xemu_case "FAIL: test_particle_drv_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_particle_drv_xemu.c" "build/test/test_particle_drv_stack_xemu.prg" "-fno-zpcall" -- "test_particle_drv_stack" "build/test/test_particle_drv_stack_xemu.prg" "C0C0" 5 "01 01 01 01 AA"

# Test: <path.h> (#847): path_lines (exact points, a closed square, a step
# that is not a divisor), path_catmull through its points (open and closed),
# path_bezier (two segments; a straight one), the limits (max, n 0, one
# point, step 0, +-30000), path_step (8.8 speed, the offset, the end, a
# loop), path_heading
echo "Testing test_path_xemu.c (<path.h>; #847)..."
xemu_case "FAIL: test_path_xemu.c (compilation/linking failed)" "src/test-resources/test_path_xemu.c" "build/test/test_path_xemu.prg" -- "test_path" "build/test/test_path_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
xemu_case "FAIL: test_path_xemu.c -fno-zpcall (compilation/linking failed)" "src/test-resources/test_path_xemu.c" "build/test/test_path_stack_xemu.prg" "-fno-zpcall" -- "test_path_stack" "build/test/test_path_stack_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"

# Test: the tune player's digi voices against tune45's model: SID 1 and
# the audio DMA's registers (channels 2-3: tune_digi_channels(2), the third
# voice left out) after each of 150 frames, in both conventions (hits alone
# and mixed, pitched, looping; a voice's volume; a stop), its data plain and
# coded (read as it plays)
for drmode in "zp|$STDLIB||" "stack|$STDLIB_STACK|-fno-zpcall|" "zp|$STDLIB||coded-all" "stack|$STDLIB_STACK|-fno-zpcall|coded-all"; do
    IFS='|' read -r drname drlib drflags drdata <<< "$drmode"
    drname=${drname}${drdata:+_coded}
    echo "Testing tune45 trace against the tune player (digi_$drname)..."
    TD=build/test/tune
    mkdir -p $TD/digi
    if ./bin/tune45 convert ${drdata:+--$drdata} src/test-resources/tune/digi.txt -o $TD/digi/music.c >/dev/null 2>&1 &&
       $CC $drflags -I$TD/digi -DDIGI -DFRAMES=150 -DTUNE=0 -c src/test-resources/tune/trace_xemu.c -o $TD/dtrace_$drname.o45 &&
       $CC $drflags -I$TD/digi -c $TD/digi/music.c -o $TD/digi_$drname.o45 &&
       ./bin/ln45 -basic -o $TD/dtrace_$drname.prg $TD/dtrace_$drname.o45 $TD/digi_$drname.o45 $drlib >/dev/null; then
        rm -f $TD/dtrace_$drname.mem
        timeout 60 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $TD/dtrace_$drname.mem \
            -prg $TD/dtrace_$drname.prg >/dev/null 2>&1
        ./bin/tune45 trace ${drdata:+--$drdata} src/test-resources/tune/digi.txt --samples-at 0x40000 --digi-first 2 --mono --frames 150 \
            > $TD/dmodel.txt 2>/dev/null
        if python3 - $TD/dtrace_$drname.mem $TD/dmodel.txt <<'PY'
import sys
mem = open(sys.argv[1], 'rb').read()
lines = [bytes.fromhex(l.strip()) for l in open(sys.argv[2])]
model = [l[:25] + l[128 + 0x30:128 + 0x50] + bytes([l[128 + 1], l[128 + 0x0E], l[128 + 0x0F]]) for l in lines]
if mem[0xC0C0] != 0xAA or len(model) != 150:
    sys.exit("did not finish")
if not any(m[25] in (0xA2, 0xE2) for m in model) or not any(m[41] in (0xA2, 0xE2) for m in model):
    sys.exit("the model's digi voices never played")
if not any(m[41] == 0xE2 for m in model) or not any(m[25 + 9] == 0x7F for m in model):
    sys.exit("the model's loop or volume never came")
bad = [f for f in range(150) if mem[0x8000 + 60 * f:0x8000 + 60 * f + 60] != model[f]]
if bad:
    sys.exit("they differ from frame %d (%d frames)" % (bad[0] + 1, len(bad)))
PY
        then
            echo "SUCCESS: tune45 trace = the tune player (digi_$drname)"
            passed=$((passed + 1))
        else
            echo "FAIL: tune45 trace differs from the tune player (digi_$drname)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: tune45 trace test (digi_$drname): build failed"
        failed=$((failed + 1))
    fi
done

# Test: <audio_tune.h>, the tune player (its SID writes into a RAM buffer)
for tumode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tuname tuflags <<< "$tumode"
    echo "Testing test_tune_xemu.c ($tuname)..."
    xemu_case "FAIL: test_tune_xemu.c $tuname (compilation/linking failed)" "src/test-resources/test_tune_xemu.c" "build/test/test_tune_${tuname}_xemu.prg" "$tuflags" -- "test_tune_$tuname" "build/test/test_tune_${tuname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: tune45's model of the tune player against the player itself: SID
# 1's registers (voices 0-2, the filter) after each of 300 frames (a tune
# with every effect; one of glides, after a tune_seek; one of the filter,
# wave tables and hard restart, patterns and loop points; one of BASIC 65's
# PLAY events: vol:, filt:, mod:, port:), in both
# conventions, the data plain and coded (read as it plays: patterns nested)
mkdir -p build/test/tune
for trmode in "zp|$STDLIB||effects|0|0" "stack|$STDLIB_STACK|-fno-zpcall|effects|0|0" \
              "zp|$STDLIB||glides|1|40" "stack|$STDLIB_STACK|-fno-zpcall|glides|1|40" \
              "zp|$STDLIB||synth|2|0" "stack|$STDLIB_STACK|-fno-zpcall|synth|2|0" \
              "zp|$STDLIB||basic|3|0" "stack|$STDLIB_STACK|-fno-zpcall|basic|3|0"; do
  for trdata in "" coded-all; do
    IFS='|' read -r trname trlib trflags trtune trn trseek <<< "$trmode"
    trname=${trtune}_${trname}${trdata:+_coded}
    echo "Testing tune45 trace against the tune player ($trname)..."
    TD=build/test/tune
    if ./bin/tune45 convert ${trdata:+--$trdata} src/test-resources/tune/tunes.txt -o $TD/music.c >/dev/null &&
       $CC $trflags -I$TD -DTUNE=$trn -DSEEK=$trseek -c src/test-resources/tune/trace_xemu.c -o $TD/trace_$trname.o45 &&
       $CC $trflags -I$TD -c $TD/music.c -o $TD/music_$trname.o45 &&
       ./bin/ln45 -basic -o $TD/trace_$trname.prg $TD/trace_$trname.o45 $TD/music_$trname.o45 $trlib >/dev/null; then
        rm -f $TD/trace_$trname.mem
        timeout 60 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $TD/trace_$trname.mem \
            -prg $TD/trace_$trname.prg >/dev/null 2>&1
        ./bin/tune45 trace ${trdata:+--$trdata} src/test-resources/tune/tunes.txt --tune $trtune --seek $trseek --mono --frames 300 > $TD/model.txt
        if python3 - $TD/trace_$trname.mem $TD/model.txt <<'PY'
import sys
mem = open(sys.argv[1], 'rb').read()
model = [bytes.fromhex(l.strip())[:25] for l in open(sys.argv[2])]
if mem[0xC0C0] != 0xAA or len(model) != 300:
    sys.exit("did not finish")
bad = [f for f in range(300) if mem[0x8000 + 25 * f:0x8000 + 25 * f + 25] != model[f]]
if bad:
    sys.exit("they differ from frame %d (%d frames)" % (bad[0] + 1, len(bad)))
PY
        then
            echo "SUCCESS: tune45 trace = the tune player ($trname)"
            passed=$((passed + 1))
        else
            echo "FAIL: tune45 trace differs from the tune player ($trname)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: tune45 trace test ($trname): build failed"
        failed=$((failed + 1))
    fi
  done
done

# Test: #pragma cc45 optimize(off) / (on): functions compiled as written still
# compute what their optimized twins do
for nomode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r noname noflags <<< "$nomode"
    echo "Testing test_noopt_xemu.c ($noname)..."
    xemu_case "FAIL: test_noopt_xemu.c $noname (compilation/linking failed)" "src/test-resources/test_noopt_xemu.c" "build/test/test_noopt_${noname}_xemu.prg" "$noflags" -- "test_noopt_$noname" "build/test/test_noopt_${noname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: conio.h's full-colour mode (a background colour for each character:
# glyphs made from the font in a cache) and conio_set_width
for fcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fcname fcflags <<< "$fcmode"
    echo "Testing test_conio_fcm_xemu.c ($fcname)..."
    xemu_case "FAIL: test_conio_fcm_xemu.c $fcname (compilation/linking failed)" "src/test-resources/test_conio_fcm_xemu.c" "build/test/test_conio_fcm_${fcname}_xemu.prg" "$fcflags" -- "test_conio_fcm_$fcname" "build/test/test_conio_fcm_${fcname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: <palette.h> (stdlib_asm/palette.s45) at its edges: entries 0 and 255,
# indexes and counts out of range, the whole palette saved, rotation over 0-255
for plmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r plname plflags <<< "$plmode"
    echo "Testing test_palette_xemu.c ($plname)..."
    xemu_case "FAIL: test_palette_xemu.c $plname (compilation/linking failed)" "src/test-resources/test_palette_xemu.c" "build/test/test_palette_${plname}_xemu.prg" "$plflags" -- "test_palette_$plname" "build/test/test_palette_${plname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: <far_ptr.h>'s chip RAM heap (stdlib_asm/far_heap.s45): first fit,
# splits and merges, the 32-record limit, far_reserve, bank_reset, the API's
# C part, 1500 random operations against a model of the algorithm
for fmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fmname fmflags <<< "$fmmode"
    echo "Testing test_far_malloc_xemu.c ($fmname)..."
    xemu_case "FAIL: test_far_malloc_xemu.c $fmname (compilation/linking failed)" "src/test-resources/test_far_malloc_xemu.c" "build/test/test_far_malloc_${fmname}_xemu.prg" "$fmflags" -- "test_far_malloc_$fmname" "build/test/test_far_malloc_${fmname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <tgi.h> (cc65's TGI) on the VIC-IV full-colour screen: the driver,
# pixels and the page layout, clipped lines, bars, arcs, bitmap and vector
# text, errors, the palette, text mode back, the two-page driver
for tgmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tgname tgflags <<< "$tgmode"
    echo "Testing test_tgi_xemu.c ($tgname)..."
    xemu_case "FAIL: test_tgi_xemu.c $tgname (compilation/linking failed)" "src/test-resources/test_tgi_xemu.c" "build/test/test_tgi_${tgname}_xemu.prg" "$tgflags" -- "test_tgi_$tgname" "build/test/test_tgi_${tgname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <tgi.h>'s 640x200, 16-colour drivers (nibble-colour characters at
# H640): the mode, pixels as nibbles, lines, bars, text, a circle, the palette
for tnmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tnname tnflags <<< "$tnmode"
    echo "Testing test_tgi_ncm_xemu.c ($tnname)..."
    xemu_case "FAIL: test_tgi_ncm_xemu.c $tnname (compilation/linking failed)" "src/test-resources/test_tgi_ncm_xemu.c" "build/test/test_tgi_ncm_${tnname}_xemu.prg" "$tnflags" -- "test_tgi_ncm_$tnname" "build/test/test_tgi_ncm_${tnname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: <tgi.h>'s page layout for direct drawing (TGI_IOCTL_LAYOUT,
# TGI_PIXEL_ADDR, the column table; all four drivers; #653)
for tlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tlname tlflags <<< "$tlmode"
    echo "Testing test_tgi_layout_xemu.c ($tlname)..."
    xemu_case "FAIL: test_tgi_layout_xemu.c $tlname (compilation/linking failed)" "src/test-resources/test_tgi_layout_xemu.c" "build/test/test_tgi_layout_${tlname}_xemu.prg" "$tlflags" -- "test_tgi_layout_$tlname" "build/test/test_tgi_layout_${tlname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: <tgi.h>'s .vfn vector font files (written to an empty D81, loaded,
# drawn; a missing file, a bad magic)
for tvmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r tvname tvflags <<< "$tvmode"
    echo "Testing test_tgi_vfn_xemu.c ($tvname)..."
    rm -f "build/test/test_tgi_vfn_${tvname}.d81"
    if ./bin/disk45 create "build/test/test_tgi_vfn_${tvname}.d81" -n "TGIVFN" >/dev/null 2>&1; then
        xemu_case "FAIL: test_tgi_vfn_xemu.c $tvname (compilation/linking failed)" "src/test-resources/test_tgi_vfn_xemu.c" "build/test/test_tgi_vfn_${tvname}_xemu.prg" "$tvflags" -- "test_tgi_vfn_$tvname" "build/test/test_tgi_vfn_${tvname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA" -8 "$PWD/build/test/test_tgi_vfn_${tvname}.d81"
    else
        echo "FAIL: test_tgi_vfn_xemu.c $tvname (disk45 create failed)"
        failed=$((failed + 1))
    fi
done

# Test: font45 --vfn's files drawn by <tgi.h>: two bitmap fonts filled with
# strokes, pixel for pixel against their <font.h> forms; a Hershey font's
# strokes, at scales 1 and 2; the library's futural.vfn (#1286) (USR files:
# tgi_load_vectorfont opens "rb")
VF=build/test/vfnf
mkdir -p $VF
rm -f $VF/vfn.d81
if ./bin/font45 convert src/test-resources/font45/tiny.txt --vfn -o $VF/tiny.vfn >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.bdf --vfn -o $VF/bdf.vfn >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.jhf --first 72 --vfn -o $VF/her.vfn >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.txt --bpp 1 --encoding ascii -o $VF/tinyf.c >/dev/null 2>&1 &&
   ./bin/font45 convert src/test-resources/font45/tiny.bdf --bpp 1 --encoding ascii -o $VF/bdff.c >/dev/null 2>&1 &&
   ./bin/disk45 create $VF/vfn.d81 -n VFN >/dev/null 2>&1 &&
   ./bin/disk45 add $VF/vfn.d81 $VF/tiny.vfn TINY.VFN -t usr >/dev/null 2>&1 &&
   ./bin/disk45 add $VF/vfn.d81 $VF/bdf.vfn BDF.VFN -t usr >/dev/null 2>&1 &&
   ./bin/disk45 add $VF/vfn.d81 $VF/her.vfn HER.VFN -t usr >/dev/null 2>&1 &&
   ./bin/disk45 add $VF/vfn.d81 lib/build/fonts/futural.vfn FUTURAL.VFN -t usr >/dev/null 2>&1; then
    for vfmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r vfname vfflags <<< "$vfmode"
        echo "Testing test_vfn_font45_xemu.c ($vfname)..."
        xemu_case "FAIL: test_vfn_font45_xemu.c $vfname (compilation/linking failed)" "src/test-resources/test_vfn_font45_xemu.c" "build/test/test_vfn_font45_${vfname}_xemu.prg" "$vfflags -I$VF" "$VF/tinyf.c $VF/bdff.c" -- "test_vfn_font45_$vfname" "build/test/test_vfn_font45_${vfname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA" -8 "$PWD/$VF/vfn.d81"
    done
else
    echo "FAIL: test_vfn_font45_xemu.c: font45 or disk45 failed"
    failed=$((failed + 1))
fi

# Test: 8x16 characters (CHARY16): font45 --charset ascii --tall's 4096 bytes
# copied into the character ROM at $FF7E000 and read back, font_tall setting
# and clearing $D07A bit 4, the machine's font put back
FT=build/test/fonttall
mkdir -p $FT
if ./bin/font45 convert src/test-resources/font45/tiny.txt --charset ascii --tall --name tall -o $FT/tall.c >/dev/null 2>&1; then
    for ftmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r ftname ftflags <<< "$ftmode"
        echo "Testing test_font_tall_xemu.c ($ftname)..."
        xemu_case "FAIL: test_font_tall_xemu.c $ftname (compilation/linking failed)" "src/test-resources/test_font_tall_xemu.c" "build/test/test_font_tall_${ftname}_xemu.prg" "$ftflags -I$FT" "$FT/tall.c" -- "test_font_tall_$ftname" "build/test/test_font_tall_${ftname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    done
else
    echo "FAIL: test_font_tall_xemu.c: font45 failed"
    failed=$((failed + 1))
fi

# Test: 8x16 full-colour and 16x16 nibble-colour glyph sets for CHARY16
# (font45 --fcm / --ncm --tall) against the 8-row sets, font_put_cells
FTC=build/test/fonttc
mkdir -p $FTC
if ./bin/font45 convert --segments 7 --size 16 --bpp 2 --palette 1,3 --range 48-57 --fcm --name segf -o $FTC/segf.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --palette 1,3 --range 48-57 --fcm --tall --name segft -o $FTC/segft.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --palette 1,3 --range 48-57 --ncm --name segn -o $FTC/segn.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --palette 1,3 --range 48-57 --ncm --tall --name segnt -o $FTC/segnt.c >/dev/null 2>&1 &&
   ./bin/font45 convert --segments 7 --size 16 --bpp 2 --range 48-57 --name segb -o $FTC/segb.c >/dev/null 2>&1; then
    for ftcmode in "zp|" "stack|-fno-zpcall"; do
        IFS='|' read -r ftcname ftcflags <<< "$ftcmode"
        echo "Testing test_font_tall_cells_xemu.c ($ftcname)..."
        xemu_case "FAIL: test_font_tall_cells_xemu.c $ftcname (compilation/linking failed)" "src/test-resources/test_font_tall_cells_xemu.c" "build/test/test_font_tall_cells_${ftcname}_xemu.prg" "$ftcflags -I$FTC" "$FTC/segf.c $FTC/segft.c $FTC/segn.c $FTC/segnt.c $FTC/segb.c" -- "test_font_tall_cells_$ftcname" "build/test/test_font_tall_cells_${ftcname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    done
else
    echo "FAIL: test_font_tall_cells_xemu.c: font45 failed"
    failed=$((failed + 1))
fi

# Test: the code the size passes change (a global's member at its address,
# sxt.8, constant masks byte by byte, 32-bit shifts by bytes and bits,
# ca45's dropped flag tests and register transfers)
for pmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r pname pflags <<< "$pmode"
    echo "Testing test_peephole_xemu.c ($pname)..."
    xemu_case "FAIL: test_peephole_xemu.c $pname (compilation/linking failed)" "src/test-resources/test_peephole_xemu.c" "build/test/test_peephole_${pname}_xemu.prg" "$pflags" -- "test_peephole_$pname" "build/test/test_peephole_${pname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: loop strength reduction (g[i] and i * K in a loop as a variable
# stepped with i)
for lsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lsname lsflags <<< "$lsmode"
    echo "Testing test_lsr_xemu.c ($lsname)..."
    xemu_case "FAIL: test_lsr_xemu.c $lsname (compilation/linking failed)" "src/test-resources/test_lsr_xemu.c" "build/test/test_lsr_${lsname}_xemu.prg" "$lsflags" -- "test_lsr_$lsname" "build/test/test_lsr_${lsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: an unrolled loop's b[k + j] as &b[k] + j, shared by its copies (#1345)
for ucmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ucname ucflags <<< "$ucmode"
    echo "Testing test_unroll_cse_xemu.c ($ucname)..."
    xemu_case "FAIL: test_unroll_cse_xemu.c $ucname (compilation/linking failed)" "src/test-resources/test_unroll_cse_xemu.c" "build/test/test_unroll_cse_${ucname}_xemu.prg" "$ucflags" -- "test_unroll_cse_$ucname" "build/test/test_unroll_cse_${ucname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: x & C == / != 0 with C in one byte: that byte tested (#1345)
for btmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r btname btflags <<< "$btmode"
    echo "Testing test_byte_test_xemu.c ($btname)..."
    xemu_case "FAIL: test_byte_test_xemu.c $btname (compilation/linking failed)" "src/test-resources/test_byte_test_xemu.c" "build/test/test_byte_test_${btname}_xemu.prg" "$btflags" -- "test_byte_test_$btname" "build/test/test_byte_test_${btname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: a long local shifted left by 1..3 in place, aslq (#1345)
for qsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r qsname qsflags <<< "$qsmode"
    echo "Testing test_qshift_inplace_xemu.c ($qsname)..."
    xemu_case "FAIL: test_qshift_inplace_xemu.c $qsname (compilation/linking failed)" "src/test-resources/test_qshift_inplace_xemu.c" "build/test/test_qshift_inplace_${qsname}_xemu.prg" "$qsflags" -- "test_qshift_inplace_$qsname" "build/test/test_qshift_inplace_${qsname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: a field kept in a temp for a loop, its inner loop (large, maybe not
# run) reading through a char pointer that may be it: stored back before the
# read, not on each way in (puff2's bits(), #1345)
for spmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r spname spflags <<< "$spmode"
    echo "Testing test_sp_flush_xemu.c ($spname)..."
    xemu_case "FAIL: test_sp_flush_xemu.c $spname (compilation/linking failed)" "src/test-resources/test_sp_flush_xemu.c" "build/test/test_sp_flush_${spname}_xemu.prg" "$spflags" -- "test_sp_flush_$spname" "build/test/test_sp_flush_${spname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: ints worked on their own bytes (asl / rol, dew / inw, computed into
# the local), not when the add's result is stored elsewhere; signed x < 1 as
# the sign and a test for 0 (#1345)
for ipmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r ipname ipflags <<< "$ipmode"
    echo "Testing test_inplace16_xemu.c ($ipname)..."
    xemu_case "FAIL: test_inplace16_xemu.c $ipname (compilation/linking failed)" "src/test-resources/test_inplace16_xemu.c" "build/test/test_inplace16_${ipname}_xemu.prg" "$ipflags" -- "test_inplace16_$ipname" "build/test/test_inplace16_${ipname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: 4 x 4 loops unrolled inner, then outer (an inner loop found by a
# branch back), &b[x + c] on a shared x + c, a do / while kept in its for (#1345)
for unmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r unname unflags <<< "$unmode"
    echo "Testing test_unroll_nested_xemu.c ($unname)..."
    xemu_case "FAIL: test_unroll_nested_xemu.c $unname (compilation/linking failed)" "src/test-resources/test_unroll_nested_xemu.c" "build/test/test_unroll_nested_${unname}_xemu.prg" "$unflags" -- "test_unroll_nested_$unname" "build/test/test_unroll_nested_${unname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: loop exit peeling: the way past a while loop with its own copy of
# the exit, the value stored before the loop known there; a value widened
# and narrowed back folded (#1345)
for epmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r epname epflags <<< "$epmode"
    echo "Testing test_exit_peel_xemu.c ($epname)..."
    xemu_case "FAIL: test_exit_peel_xemu.c $epname (compilation/linking failed)" "src/test-resources/test_exit_peel_xemu.c" "build/test/test_exit_peel_${epname}_xemu.prg" "$epflags" -- "test_exit_peel_$epname" "build/test/test_exit_peel_${epname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: puff's decode (#1345): the length loop counted down (a pointer
# stepped too, the start stored blocks before), bitbuf's write moved after
# its old value's read and shifted in place, x |= t on the low byte
for plmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r plname plflags <<< "$plmode"
    echo "Testing test_puff_len_xemu.c ($plname)..."
    xemu_case "FAIL: test_puff_len_xemu.c $plname (compilation/linking failed)" "src/test-resources/test_puff_len_xemu.c" "build/test/test_puff_len_${plname}_xemu.prg" "$plflags" -- "test_puff_len_$plname" "build/test/test_puff_len_${plname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: an if's arm in a loop that holds a loop of its own, placed after
# the expected code (#1407): sieve, an arm that returns from its loop, an
# if / else with a loop in each arm (not moved), an arm in an inner loop
for camode in "zp|" "stack|-fno-zpcall" "os|-Os" "off|-fno-cold-loop-arms"; do
    IFS='|' read -r caname caflags <<< "$camode"
    echo "Testing test_cold_arm_xemu.c ($caname)..."
    xemu_case "FAIL: test_cold_arm_xemu.c $caname (compilation/linking failed)" "src/test-resources/test_cold_arm_xemu.c" "build/test/test_cold_arm_${caname}_xemu.prg" "$caflags" -- "test_cold_arm_$caname" "build/test/test_cold_arm_${caname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 00 00 AA"
done

# Test: a pointer walk that stores a byte (#1407): p's low byte in Y,
# (p),y with p's own low byte 0; steps across pages and above 255, < and
# <=, a start at the end, a loop that does not run, sieve's shape
for pwmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r pwname pwflags <<< "$pwmode"
    echo "Testing test_ptr_walk_xemu.c ($pwname)..."
    xemu_case "FAIL: test_ptr_walk_xemu.c $pwname (compilation/linking failed)" "src/test-resources/test_ptr_walk_xemu.c" "build/test/test_ptr_walk_${pwname}_xemu.prg" "$pwflags" -- "test_ptr_walk_$pwname" "build/test/test_ptr_walk_${pwname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 00 00 AA"
done

# Test: a[K + i] and a constant pointer's p[i + K] with a byte i (#1417):
# a+K,y / $nnnn,y; offsets below and above 255, indexes up to 255, loads and
# stores, a signed byte index
for cimode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r ciname ciflags <<< "$cimode"
    echo "Testing test_const_index_xemu.c ($ciname)..."
    xemu_case "FAIL: test_const_index_xemu.c $ciname (compilation/linking failed)" "src/test-resources/test_const_index_xemu.c" "build/test/test_const_index_${ciname}_xemu.prg" "$ciflags" -- "test_const_index_$ciname" "build/test/test_const_index_${ciname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 00 00 AA"
done

# Test: p[k] = tbl[p[k]] (#1345): the table read with X, Y kept for
# (p),y; p[k] through (p),y when p is not written in the loop
for txmode in "zp|" "stack|-fno-zpcall" "os|-Os"; do
    IFS='|' read -r txname txflags <<< "$txmode"
    echo "Testing test_table_x_xemu.c ($txname)..."
    xemu_case "FAIL: test_table_x_xemu.c $txname (compilation/linking failed)" "src/test-resources/test_table_x_xemu.c" "build/test/test_table_x_${txname}_xemu.prg" "$txflags" -- "test_table_x_$txname" "build/test/test_table_x_${txname}_xemu.prg" "C0C0" 8 "01 01 01 01 00 00 00 AA"
done

# Test: loop registers (#827): a loop's byte values kept in X / Y / Z
for lrmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lrname lrflags <<< "$lrmode"
    echo "Testing test_loop_regs_xemu.c ($lrname)..."
    xemu_case "FAIL: test_loop_regs_xemu.c $lrname (compilation/linking failed)" "src/test-resources/test_loop_regs_xemu.c" "build/test/test_loop_regs_${lrname}_xemu.prg" "$lrflags" -- "test_loop_regs_$lrname" "build/test/test_loop_regs_${lrname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: block-scope statics of the same name in one function (#828)
for bsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bsname bsflags <<< "$bsmode"
    echo "Testing test_block_statics_xemu.c ($bsname)..."
    xemu_case "FAIL: test_block_statics_xemu.c $bsname (compilation/linking failed)" "src/test-resources/test_block_statics_xemu.c" "build/test/test_block_statics_${bsname}_xemu.prg" "$bsflags" -- "test_block_statics_$bsname" "build/test/test_block_statics_${bsname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: the second size pass (mul / div from X/Y/Z, __mul16y, (p),y at a
# byte index, zero-extended byte temporaries read where they live)
for mmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r mname mflags <<< "$mmode"
    echo "Testing test_mulidx_xemu.c ($mname)..."
    xemu_case "FAIL: test_mulidx_xemu.c $mname (compilation/linking failed)" "src/test-resources/test_mulidx_xemu.c" "build/test/test_mulidx_${mname}_xemu.prg" "$mflags" -- "test_mulidx_$mname" "build/test/test_mulidx_${mname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: dma.h's stepped DMA, palette.h, seam.h (two-byte cell screens with
# full-colour characters)
for smode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sname sflags <<< "$smode"
    echo "Testing test_seam_xemu.c ($sname)..."
    xemu_case "FAIL: test_seam_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_seam_xemu.c" "build/test/test_seam_${sname}_xemu.prg" "$sflags" -- "test_seam_$sname" "build/test/test_seam_${sname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: seam.h's edges (offsets over 16 bits, cells across a 64 KB boundary,
# seam_show of 200 columns, shown / hidden twice)
for smode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sname sflags <<< "$smode"
    echo "Testing test_seam2_xemu.c ($sname)..."
    xemu_case "FAIL: test_seam2_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_seam2_xemu.c" "build/test/test_seam2_${sname}_xemu.prg" "$sflags" -- "test_seam2_$sname" "build/test/test_seam2_${sname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: constant initializers of aggregate globals / local statics (struct
# layout, nested braces, brace elision, designators, unions, bitfields)
for simode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r siname siflags <<< "$simode"
    echo "Testing test_struct_init_xemu.c ($siname)..."
    xemu_case "FAIL: test_struct_init_xemu.c $siname (compilation/linking failed)" "src/test-resources/test_struct_init_xemu.c" "build/test/test_struct_init_${siname}_xemu.prg" "$siflags" -- "test_struct_init_$siname" "build/test/test_struct_init_${siname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: float <-> integer conversions, -0.0, floor/ceil/trunc, float ternary,
# float global initializers, va_arg after a double parameter
for fcmode in "zp|" "stack|-fno-zpcall" "fast|-ffast-float"; do
    IFS='|' read -r fcname fcflags <<< "$fcmode"
    echo "Testing test_float_conv_xemu.c ($fcname)..."
    xemu_case "FAIL: test_float_conv_xemu.c $fcname (compilation/linking failed)" "src/test-resources/test_float_conv_xemu.c" "build/test/test_float_conv_${fcname}_xemu.prg" "$fcflags" -- "test_float_conv_$fcname" "build/test/test_float_conv_${fcname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: _Complex without <complex.h> (constant initializers, real/complex
# mixing, casts, by-value parameters, int <-> float complex, conjugate)
for cxmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cxname cxflags <<< "$cxmode"
    echo "Testing test_complex_xemu.c ($cxname)..."
    xemu_case "FAIL: test_complex_xemu.c $cxname (compilation/linking failed)" "src/test-resources/test_complex_xemu.c" "build/test/test_complex_${cxname}_xemu.prg" "$cxflags" -- "test_complex_$cxname" "build/test/test_complex_${cxname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: function declarators in declaration lists (int f(void), g(void); int x, f(void);)
for dlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dlname dlflags <<< "$dlmode"
    echo "Testing test_decl_lists_xemu.c ($dlname)..."
    xemu_case "FAIL: test_decl_lists_xemu.c $dlname (compilation/linking failed)" "src/test-resources/test_decl_lists_xemu.c" "build/test/test_decl_lists_${dlname}_xemu.prg" "$dlflags" -- "test_decl_lists_$dlname" "build/test/test_decl_lists_${dlname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: read-modify-write through a pointer done in place (p->f += v, p->f++)
for rmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r rmname rmflags <<< "$rmmode"
    echo "Testing test_rmw_ptr_xemu.c ($rmname)..."
    xemu_case "FAIL: test_rmw_ptr_xemu.c $rmname (compilation/linking failed)" "src/test-resources/test_rmw_ptr_xemu.c" "build/test/test_rmw_ptr_${rmname}_xemu.prg" "$rmflags" -- "test_rmw_ptr_$rmname" "build/test/test_rmw_ptr_${rmname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: unsigned comparisons with 0 and 1 (folded to tests for zero)
for ucmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ucname ucflags <<< "$ucmode"
    echo "Testing test_ucmp_zero_xemu.c ($ucname)..."
    xemu_case "FAIL: test_ucmp_zero_xemu.c $ucname (compilation/linking failed)" "src/test-resources/test_ucmp_zero_xemu.c" "build/test/test_ucmp_zero_${ucname}_xemu.prg" "$ucflags" -- "test_ucmp_zero_$ucname" "build/test/test_ucmp_zero_${ucname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the heap of a program ending above $C000 (#pragma cc45 stack_size);
# without the pragma ln45 warns that there is no heap
for hlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r hlname hlflags <<< "$hlmode"
    echo "Testing test_heap_layout_xemu.c ($hlname)..."
    xemu_case "FAIL: test_heap_layout_xemu.c $hlname (compilation/linking failed)" "src/test-resources/test_heap_layout_xemu.c" "build/test/test_heap_layout_${hlname}_xemu.prg" "$hlflags" -- "test_heap_layout_$hlname" "build/test/test_heap_layout_${hlname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done
grep -v 'pragma cc45 stack_size' src/test-resources/test_heap_layout_xemu.c > build/test/test_heap_layout_nopragma.c
if $CC build/test/test_heap_layout_nopragma.c -o build/test/test_heap_layout_nopragma.prg 2>&1 |
   grep -qE "ln45: warning: (no heap: the program ends at|only [0-9]+ bytes for the heap)"; then
    echo "SUCCESS: ln45 warns when a program using malloc leaves (almost) no room for the heap"
    passed=$((passed + 1))
else
    echo "FAIL: ln45 'no heap' warning"
    failed=$((failed + 1))
fi
# a program ending inside a stack share chosen (cc45 -fstack-size, ln45
# --stack-size) is an error (#467); one ending below it links
printf 'char big[43567];\nint main(void){ big[0]=1; return big[0]; }\n' > build/test/test_stack_share_in.c
printf 'char big[30000];\nint main(void){ big[0]=1; return big[0]; }\n' > build/test/test_stack_share_ok.c
if ! $CC -fstack-size=1024 build/test/test_stack_share_in.c -o build/test/test_stack_share_in.prg > build/test/test_stack_share_in.log 2>&1 &&
   grep -q "ln45: error: program ends at \$CD00, inside the 1024-byte stack share (\$CC00-\$CFFF)" build/test/test_stack_share_in.log &&
   $CC -fstack-size=1024 build/test/test_stack_share_ok.c -o build/test/test_stack_share_ok.prg >/dev/null 2>&1; then
    echo "SUCCESS: ln45 refuses a program ending inside the stack share"
    passed=$((passed + 1))
else
    echo "FAIL: ln45 stack share check: $(head -2 build/test/test_stack_share_in.log)"
    failed=$((failed + 1))
fi

# Test: printf("text") without % is written without the formatter (puts /
# putstr): the same screen as through "%s", and a program far smaller
echo "Testing test_printf_literal_xemu.c (printf of plain text)..."
pl_ok=0
if $CC src/test-resources/test_printf_literal_xemu.c -o build/test/test_printf_literal_xemu.prg >/dev/null 2>&1 &&
   $CC -DFORMATTED src/test-resources/test_printf_literal_xemu.c -o build/test/test_printf_literal_fmt_xemu.prg >/dev/null 2>&1; then
    for plv in "" "_fmt"; do
        timeout 15 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem "build/test/test_printf_literal${plv}.bin" \
            -prg "build/test/test_printf_literal${plv}_xemu.prg" </dev/null >/dev/null 2>&1
        # the program's output starts on the screen row after the banner ($0800 + 9 * 80)
        dd if="build/test/test_printf_literal${plv}.bin" bs=1 skip=$((0x800 + 720)) count=400 2>/dev/null \
            > "build/test/test_printf_literal${plv}.scr"
    done
    plsize=$(stat -c %s build/test/test_printf_literal_xemu.prg)
    if cmp -s build/test/test_printf_literal.scr build/test/test_printf_literal_fmt.scr &&
       [ "$(head -c 5 build/test/test_printf_literal.scr)" = "HELLO" ] && [ "$plsize" -lt 1500 ]; then
        pl_ok=1
    fi
fi
if [ $pl_ok -eq 1 ]; then
    echo "SUCCESS: test_printf_literal (same screen as %s, $plsize bytes)"
    passed=$((passed + 1))
else
    echo "FAIL: test_printf_literal (screen differs from %s, or the formatter was linked)"
    failed=$((failed + 1))
fi

# Test: printf's digit hooks (both conventions), linked only as the format
# strings need them
for phmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r phname phflags <<< "$phmode"
    echo "Testing test_printf_hooks_xemu.c ($phname)..."
    xemu_case "FAIL: test_printf_hooks_xemu.c $phname (compilation/linking failed)" "src/test-resources/test_printf_hooks_xemu.c" "build/test/test_printf_hooks_${phname}_xemu.prg" "$phflags" -- "test_printf_hooks_$phname" "build/test/test_printf_hooks_${phname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done
ph_map() {   # ph_map <C body of main> -> the link map
    printf '#include <stdio.h>\nint main(void) { %s return 0; }\n' "$1" > build/test/ph_map.c
    $CC -c build/test/ph_map.c -o build/test/ph_map.o45 >/dev/null 2>&1 &&
        $LD -basic -m -o build/test/ph_map.prg lib/build/crt0_zp.o45 build/test/ph_map.o45 $STDLIB 2>/dev/null
}
M1=$(ph_map 'printf("%s\n", "x");')
M2=$(ph_map 'printf("%d\n", 5);')
M3=$(ph_map 'void *p = (void *)printf; printf("%s", "x"); if (!p) return 1;')
# (the markers: the hooks' names are also the core's weak stubs)
if [ -n "$M1" ] && ! grep -q '___fmt_.*_linked' <<< "$M1" &&
   grep -q '___fmt_int_linked' <<< "$M2" && ! grep -q '___fmt_long_linked' <<< "$M2" &&
   grep -q '___fmt_long_linked' <<< "$M3"; then
    echo "SUCCESS: printf's digit hooks linked as the formats need (%s: none, %d: 16-bit, printf as a value: all)"
    passed=$((passed + 1))
else
    echo "FAIL: printf's digit hooks linked wrongly"
    failed=$((failed + 1))
fi

# Test: cc45 -ffunction-sections trims the program's own code too (ln45 --gc-inputs)
for gimode in "zp|-ffunction-sections" "stack|-ffunction-sections -fno-zpcall"; do
    IFS='|' read -r giname giflags <<< "$gimode"
    echo "Testing test_gc_inputs_xemu.c ($giname)..."
    if $CC $giflags src/test-resources/test_gc_inputs_xemu.c -o build/test/test_gc_inputs_${giname}_xemu.prg >/dev/null 2>&1; then
        run_xemu_test "test_gc_inputs_$giname" "build/test/test_gc_inputs_${giname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    else
        echo "FAIL: test_gc_inputs_xemu.c $giname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done
if $CC -ffunction-sections -c src/test-resources/test_gc_inputs_xemu.c -o build/test/test_gc_inputs.o45 >/dev/null 2>&1 &&
   GI=$($LD -basic --gc-inputs --print-gc -m -o build/test/test_gc_inputs_map.prg lib/build/crt0_zp.o45 \
        build/test/test_gc_inputs.o45 $STDLIB 2>&1) &&
   grep -q "dropped section .*: _unused " <<< "$GI" && grep -q "dropped section .*: _big_table " <<< "$GI" &&
   grep -q " _via_ptr_b$" <<< "$GI" && grep -q " _inner$" <<< "$GI"; then
    echo "SUCCESS: --gc-inputs drops the program's unreached function and data, keeps what is reached"
    passed=$((passed + 1))
else
    echo "FAIL: --gc-inputs"
    failed=$((failed + 1))
fi

# Test: the printf formatter's flags, width, precision, %n, snprintf
for pfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r pfname pfflags <<< "$pfmode"
    echo "Testing test_printf_format_xemu.c ($pfname)..."
    xemu_case "FAIL: test_printf_format_xemu.c $pfname (compilation/linking failed)" "src/test-resources/test_printf_format_xemu.c" "build/test/test_printf_format_${pfname}_xemu.prg" "$pfflags" -- "test_printf_format_$pfname" "build/test/test_printf_format_${pfname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: calls through pointers to variadic functions (stack convention)
for fvmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fvname fvflags <<< "$fvmode"
    echo "Testing test_fnptr_varargs_xemu.c ($fvname)..."
    xemu_case "FAIL: test_fnptr_varargs_xemu.c $fvname (compilation/linking failed)" "src/test-resources/test_fnptr_varargs_xemu.c" "build/test/test_fnptr_varargs_${fvname}_xemu.prg" "$fvflags" -- "test_fnptr_varargs_$fvname" "build/test/test_fnptr_varargs_${fvname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: calls through a dereferenced function pointer that is an array
# element or a struct member, (*t[i])() (#1095)
for fdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r fdname fdflags <<< "$fdmode"
    echo "Testing test_fnptr_deref_xemu.c ($fdname)..."
    xemu_case "FAIL: test_fnptr_deref_xemu.c $fdname (compilation/linking failed)" "src/test-resources/test_fnptr_deref_xemu.c" "build/test/test_fnptr_deref_${fdname}_xemu.prg" "$fdflags" -- "test_fnptr_deref_$fdname" "build/test/test_fnptr_deref_${fdname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: extern / static / const struct __attribute__((packed)) S { ... } v; (#1095)
for samode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r saname saflags <<< "$samode"
    echo "Testing test_struct_attr_storage_xemu.c ($saname)..."
    xemu_case "FAIL: test_struct_attr_storage_xemu.c $saname (compilation/linking failed)" "src/test-resources/test_struct_attr_storage_xemu.c" "build/test/test_struct_attr_storage_${saname}_xemu.prg" "$saflags" -- "test_struct_attr_storage_$saname" "build/test/test_struct_attr_storage_${saname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: what run_csmith.sh found: T * const parameters, comparisons' types, && arguments (#1097)
for csmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r csname csflags <<< "$csmode"
    echo "Testing test_csmith_found_xemu.c ($csname)..."
    xemu_case "FAIL: test_csmith_found_xemu.c $csname (compilation/linking failed)" "src/test-resources/test_csmith_found_xemu.c" "build/test/test_csmith_found_${csname}_xemu.prg" "$csflags" -- "test_csmith_found_$csname" "build/test/test_csmith_found_${csname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: a self-call that starts a loop saves the values live around the loop (#1107)
for scmode in "zp|" "stack|-fno-zpcall" "zp_nolocals|-fno-zp-locals" "stack_nolocals|-fno-zp-locals -fno-zpcall"; do
    IFS='|' read -r scname scflags <<< "$scmode"
    echo "Testing test_selfcall_loop_xemu.c ($scname)..."
    xemu_case "FAIL: test_selfcall_loop_xemu.c $scname (compilation/linking failed)" "src/test-resources/test_selfcall_loop_xemu.c" "build/test/test_selfcall_loop_${scname}_xemu.prg" "$scflags" -- "test_selfcall_loop_$scname" "build/test/test_selfcall_loop_${scname}_xemu.prg" "C0C0" 2 "01 AA"
done

# Test: pointer locals and parameters in ZP registers in leaf functions
for zpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zpname zpflags <<< "$zpmode"
    echo "Testing test_zp_pointers_xemu.c ($zpname)..."
    xemu_case "FAIL: test_zp_pointers_xemu.c $zpname (compilation/linking failed)" "src/test-resources/test_zp_pointers_xemu.c" "build/test/test_zp_pointers_${zpname}_xemu.prg" "$zpflags" -- "test_zp_pointers_$zpname" "build/test/test_zp_pointers_${zpname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: stored values taken where they live (byte of a variable, constants)
for svmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r svname svflags <<< "$svmode"
    echo "Testing test_store_value_xemu.c ($svname)..."
    xemu_case "FAIL: test_store_value_xemu.c $svname (compilation/linking failed)" "src/test-resources/test_store_value_xemu.c" "build/test/test_store_value_${svname}_xemu.prg" "$svflags" -- "test_store_value_$svname" "build/test/test_store_value_${svname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a leaf function's parameters used in the ZP parameter block
for zqmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r zqname zqflags <<< "$zqmode"
    echo "Testing test_zp_params_xemu.c ($zqname)..."
    xemu_case "FAIL: test_zp_params_xemu.c $zqname (compilation/linking failed)" "src/test-resources/test_zp_params_xemu.c" "build/test/test_zp_params_${zqname}_xemu.prg" "$zqflags" -- "test_zp_params_$zqname" "build/test/test_zp_params_${zqname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: large stack frames (pushed in a loop, dropped by setting SP)
for flmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r flname flflags <<< "$flmode"
    echo "Testing test_frame_large_xemu.c ($flname)..."
    xemu_case "FAIL: test_frame_large_xemu.c $flname (compilation/linking failed)" "src/test-resources/test_frame_large_xemu.c" "build/test/test_frame_large_${flname}_xemu.prg" "$flflags" -- "test_frame_large_$flname" "build/test/test_frame_large_${flname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: ++/-- on variables updated in place
for idmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r idname idflags <<< "$idmode"
    echo "Testing test_incdec_xemu.c ($idname)..."
    xemu_case "FAIL: test_incdec_xemu.c $idname (compilation/linking failed)" "src/test-resources/test_incdec_xemu.c" "build/test/test_incdec_${idname}_xemu.prg" "$idflags" -- "test_incdec_$idname" "build/test/test_incdec_${idname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: qsort and bsearch
for qsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r qsname qsflags <<< "$qsmode"
    echo "Testing test_qsort_xemu.c ($qsname)..."
    xemu_case "FAIL: test_qsort_xemu.c $qsname (compilation/linking failed)" "src/test-resources/test_qsort_xemu.c" "build/test/test_qsort_${qsname}_xemu.prg" "$qsflags" -- "test_qsort_$qsname" "build/test/test_qsort_${qsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: division and remainder (library routines; inline for a 32-bit stack-frame dividend)
for dmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dmname dmflags <<< "$dmmode"
    echo "Testing test_divmod_xemu.c ($dmname)..."
    xemu_case "FAIL: test_divmod_xemu.c $dmname (compilation/linking failed)" "src/test-resources/test_divmod_xemu.c" "build/test/test_divmod_${dmname}_xemu.prg" "$dmflags" -- "test_divmod_$dmname" "build/test/test_divmod_${dmname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: / and % over tables of values against a division written in C (#794, #795;
# with -fdiv1-fix: a run-time divisor of 1 is checked, the MEGA65's divider being
# one low then for a dividend over $88000000, which xemu models)
for dsmode in "zp|-fdiv1-fix" "stack|-fno-zpcall -fdiv1-fix"; do
    IFS='|' read -r dsname dsflags <<< "$dsmode"
    echo "Testing test_divmod_sweep_xemu.c ($dsname)..."
    xemu_case "FAIL: test_divmod_sweep_xemu.c $dsname (compilation/linking failed)" "src/test-resources/test_divmod_sweep_xemu.c" "build/test/test_divmod_sweep_${dsname}_xemu.prg" "$dsflags" -- "test_divmod_sweep_$dsname" "build/test/test_divmod_sweep_${dsname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: 32-bit / and % by 1 without -fdiv1-fix (the default, #795): a constant
# divisor is exact; a run-time one the divider's (right below $88000000)
for d1mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r d1name d1flags <<< "$d1mode"
    echo "Testing test_div1_default_xemu.c ($d1name)..."
    xemu_case "FAIL: test_div1_default_xemu.c $d1name (compilation/linking failed)" "src/test-resources/test_div1_default_xemu.c" "build/test/test_div1_default_${d1name}_xemu.prg" "$d1flags" -- "test_div1_default_$d1name" "build/test/test_div1_default_${d1name}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: signed compares with 0 as a sign test
for csmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r csname csflags <<< "$csmode"
    echo "Testing test_cmp_sign_xemu.c ($csname)..."
    xemu_case "FAIL: test_cmp_sign_xemu.c $csname (compilation/linking failed)" "src/test-resources/test_cmp_sign_xemu.c" "build/test/test_cmp_sign_${csname}_xemu.prg" "$csflags" -- "test_cmp_sign_$csname" "build/test/test_cmp_sign_${csname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: signed 16-bit compares (subtraction form)
for cgmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cgname cgflags <<< "$cgmode"
    echo "Testing test_cmp_signed_xemu.c ($cgname)..."
    xemu_case "FAIL: test_cmp_signed_xemu.c $cgname (compilation/linking failed)" "src/test-resources/test_cmp_signed_xemu.c" "build/test/test_cmp_signed_${cgname}_xemu.prg" "$cgflags" -- "test_cmp_signed_$cgname" "build/test/test_cmp_signed_${cgname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: chars in int arithmetic (a + (b + c) kept the carry), as int
# arguments (widened by their own signedness) and against signed ints
# (signed: the char promotes to int), also with -fsigned-default
for cpmode in "zp|" "stack|-fno-zpcall" "zp_sd|-fsigned-default" "stack_sd|-fno-zpcall -fsigned-default"; do
    IFS='|' read -r cpname cpflags <<< "$cpmode"
    echo "Testing test_char_promotion_xemu.c ($cpname)..."
    xemu_case "FAIL: test_char_promotion_xemu.c $cpname (compilation/linking failed)" "src/test-resources/test_char_promotion_xemu.c" "build/test/test_char_promotion_${cpname}_xemu.prg" "$cpflags" -- "test_char_promotion_$cpname" "build/test/test_char_promotion_${cpname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: a stored comparison reloaded for a branch's flags (ca45 redundant
# load, Issue #282)
for rlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r rlname rlflags <<< "$rlmode"
    echo "Testing test_redundant_load_flags_xemu.c ($rlname)..."
    xemu_case "FAIL: test_redundant_load_flags_xemu.c $rlname (compilation/linking failed)" "src/test-resources/test_redundant_load_flags_xemu.c" "build/test/test_redundant_load_flags_${rlname}_xemu.prg" "$rlflags" -- "test_redundant_load_flags_$rlname" "build/test/test_redundant_load_flags_${rlname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: int parameters every call passes 0-255, passed as bytes and read
# zero-extended from where they live (cc45 parameter narrowing)
for pnmode in "zp|" "stack|-fno-zpcall" "zp_sd|-fsigned-default" "stack_sd|-fno-zpcall -fsigned-default"; do
    IFS='|' read -r pnname pnflags <<< "$pnmode"
    echo "Testing test_param_narrowing_xemu.c ($pnname)..."
    xemu_case "FAIL: test_param_narrowing_xemu.c $pnname (compilation/linking failed)" "src/test-resources/test_param_narrowing_xemu.c" "build/test/test_param_narrowing_${pnname}_xemu.prg" "$pnflags" -- "test_param_narrowing_$pnname" "build/test/test_param_narrowing_${pnname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: multiplication as library calls (-Os = -O2 -fmul-call)
for mcmode in "zp|-Os" "stack|-Os -fno-zpcall"; do
    IFS='|' read -r mcname mcflags <<< "$mcmode"
    echo "Testing test_mul_call_xemu.c ($mcname)..."
    xemu_case "FAIL: test_mul_call_xemu.c $mcname (compilation/linking failed)" "src/test-resources/test_mul_call_xemu.c" "build/test/test_mul_call_${mcname}_xemu.prg" "$mcflags" -- "test_mul_call_$mcname" "build/test/test_mul_call_${mcname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: static locals (uninitialized ones in BSS)
for slmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r slname slflags <<< "$slmode"
    echo "Testing test_static_local_xemu.c ($slname)..."
    xemu_case "FAIL: test_static_local_xemu.c $slname (compilation/linking failed)" "src/test-resources/test_static_local_xemu.c" "build/test/test_static_local_${slname}_xemu.prg" "$slflags" -- "test_static_local_$slname" "build/test/test_static_local_${slname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: sizeof of arrays of pointers, array members and array type names
for szmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r szname szflags <<< "$szmode"
    echo "Testing test_sizeof_xemu.c ($szname)..."
    xemu_case "FAIL: test_sizeof_xemu.c $szname (compilation/linking failed)" "src/test-resources/test_sizeof_xemu.c" "build/test/test_sizeof_${szname}_xemu.prg" "$szflags" -- "test_sizeof_$szname" "build/test/test_sizeof_${szname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: variadic functions with static allocation
for vsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vsname vsflags <<< "$vsmode"
    echo "Testing test_varargs_sac_xemu.c ($vsname)..."
    xemu_case "FAIL: test_varargs_sac_xemu.c $vsname (compilation/linking failed)" "src/test-resources/test_varargs_sac_xemu.c" "build/test/test_varargs_sac_${vsname}_xemu.prg" "$vsflags" -- "test_varargs_sac_$vsname" "build/test/test_varargs_sac_${vsname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a weak function with static storage overridden by a strong one while
# its object stays linked (its storage symbols are weak), with and without GC
for wsmode in "zp|||lib/build/c45.lib" "stack|-fno-zpcall||lib/build/c45_stack.lib" "nogc||--no-gc|lib/build/c45.lib"; do
    IFS='|' read -r wsname wsflags wsld wslib <<< "$wsmode"
    echo "Testing test_weak_sac_xemu.c ($wsname)..."
    wsbase="build/test/test_weak_sac_${wsname}"
    if $CC $wsflags -c src/test-resources/test_weak_sac_xemu.c -o ${wsbase}_a.o45 2>/dev/null &&
       $CC $wsflags -c src/test-resources/test_weak_sac_b.c -o ${wsbase}_b.o45 2>/dev/null &&
       $LD $wsld -basic -o ${wsbase}_xemu.prg $CRT0 ${wsbase}_a.o45 ${wsbase}_b.o45 $wslib >/dev/null 2>&1; then
        run_xemu_test "test_weak_sac_$wsname" "${wsbase}_xemu.prg" "C0C0" 3 "01 01 AA"
    else
        echo "FAIL: test_weak_sac_xemu.c $wsname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: #pragma weak defaults called from their own file and replaced by strong
# ones from C and assembly: not inlined, nor called by their static storage (#357)
for wdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r wdname wdflags <<< "$wdmode"
    echo "Testing test_weak_default_xemu.c ($wdname)..."
    xemu_case "FAIL: test_weak_default_xemu.c $wdname (compilation/linking failed)" "src/test-resources/test_weak_default_xemu.c" "build/test/test_weak_default_${wdname}_xemu.prg" "$wdflags" "src/test-resources/test_weak_default_b.c src/test-resources/test_weak_default_asm.s45" -- "test_weak_default_$wdname" "build/test/test_weak_default_${wdname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: parameters copied on entry from another file by a list (-O2) or
# inline (-O3, -Ospeed: faster), both conventions (#359)
for zsmode in "zp_lists|-O2" "zp_inline|-O3" "stack_lists|-O2 -fno-zpcall" "stack_inline|-O3 -fno-zpcall"; do
    IFS='|' read -r zsname zsflags <<< "$zsmode"
    echo "Testing test_zp_args_speed_xemu.c ($zsname)..."
    xemu_case "FAIL: test_zp_args_speed_xemu.c $zsname (compilation/linking failed)" "src/test-resources/test_zp_args_speed_xemu.c" "build/test/test_zp_args_speed_${zsname}_xemu.prg" "$zsflags" "src/test-resources/test_zp_args_speed_b.c" -- "test_zp_args_speed_$zsname" "build/test/test_zp_args_speed_${zsname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# Test: fields of an extern struct and elements of an extern array at
# constant offsets as absolute addresses (lda _pl+86), two files (#356)
for efmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r efname efflags <<< "$efmode"
    echo "Testing test_extern_field_xemu.c ($efname)..."
    xemu_case "FAIL: test_extern_field_xemu.c $efname (compilation/linking failed)" "src/test-resources/test_extern_field_xemu.c" "build/test/test_extern_field_${efname}_xemu.prg" "$efflags" "src/test-resources/test_extern_field_b.c" -- "test_extern_field_$efname" "build/test/test_extern_field_${efname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: an element address reused across blocks when its index is the same
# value, not when it changes; hoisted out of a loop (#361)
for cvmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cvname cvflags <<< "$cvmode"
    echo "Testing test_cse_value_xemu.c ($cvname)..."
    xemu_case "FAIL: test_cse_value_xemu.c $cvname (compilation/linking failed)" "src/test-resources/test_cse_value_xemu.c" "build/test/test_cse_value_${cvname}_xemu.prg" "$cvflags" -- "test_cse_value_$cvname" "build/test/test_cse_value_${cvname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a strong definition in a library member replaces a weak one only when
# the member is reached from live code, not from code ln45 drops (#358);
# without z() used the member (2000 bytes of data) is dropped too
for wmmode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r wmname wmflags wmlib <<< "$wmmode"
    echo "Testing test_weak_member_xemu.c ($wmname)..."
    wmbase="build/test/test_weak_member_${wmname}"
    rm -f ${wmbase}.lib
    if $CC $wmflags -ffunction-sections -c src/test-resources/test_weak_member_x.c -o ${wmbase}_x.o45 2>/dev/null &&
       $CC $wmflags -ffunction-sections -c src/test-resources/test_weak_member_z.c -o ${wmbase}_z.o45 2>/dev/null &&
       ./bin/ar45 c ${wmbase}.lib ${wmbase}_x.o45 ${wmbase}_z.o45 >/dev/null 2>&1 &&
       $CC $wmflags -c src/test-resources/test_weak_member_xemu.c -o ${wmbase}_m.o45 2>/dev/null &&
       $CC $wmflags -DUSE_Z -c src/test-resources/test_weak_member_xemu.c -o ${wmbase}_mz.o45 2>/dev/null &&
       $LD -basic -o ${wmbase}_xemu.prg $CRT0 ${wmbase}_m.o45 ${wmbase}.lib $wmlib >/dev/null 2>&1 &&
       $LD -basic -o ${wmbase}_z_xemu.prg $CRT0 ${wmbase}_mz.o45 ${wmbase}.lib $wmlib >/dev/null 2>&1; then
        if [ $(stat -c %s ${wmbase}_xemu.prg) -lt 1500 ]; then
            run_xemu_test "test_weak_member_$wmname" "${wmbase}_xemu.prg" "C0C0" 3 "01 01 AA"
        else
            echo "FAIL: test_weak_member_xemu.c $wmname (the unused member linked: $(stat -c %s ${wmbase}_xemu.prg) bytes)"
            failed=$((failed + 1))
        fi
        run_xemu_test "test_weak_member_z_$wmname" "${wmbase}_z_xemu.prg" "C0C0" 3 "01 01 AA"
    else
        echo "FAIL: test_weak_member_xemu.c $wmname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: pointer variables in functions' base-page blocks (placed by ln45
# above the register pool the program uses), two modules
for zlmode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib" "off|-fno-zp-locals|lib/build/c45.lib"; do
    IFS='|' read -r zlname zlflags zllib <<< "$zlmode"
    echo "Testing test_zp_locals_xemu.c ($zlname)..."
    zlbase="build/test/test_zp_locals_${zlname}"
    if $CC $zlflags -c src/test-resources/test_zp_locals_xemu.c -o ${zlbase}_a.o45 2>/dev/null &&
       $CC $zlflags -c src/test-resources/test_zp_locals_b.c -o ${zlbase}_b.o45 2>/dev/null &&
       $LD -basic -o ${zlbase}_xemu.prg $CRT0 ${zlbase}_a.o45 ${zlbase}_b.o45 $zllib >/dev/null 2>&1; then
        run_xemu_test "test_zp_locals_$zlname" "${zlbase}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_zp_locals_xemu.c $zlname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done
# A call chain whose blocks do not fit in the area (14 x 16 bytes; at most
# $30-$F1): ln45 warns, and the functions sharing bytes with others active
# together are called through save/restore wrappers (f7, wrapped, also
# through a function pointer)
zlsrc=build/test/zp_locals_overflow.c
{
    echo "#define N __attribute__((noinline))"
    echo "#define OUT ((volatile unsigned char *)0xC0C0)"
    echo "unsigned char g[24] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24};"
    echo "N static unsigned char f15(unsigned char *a) { return a[0]; }"
    for lv in 14 13 12 11 10 9 8 7 6 5 4 3 2 1; do
        echo "N static unsigned char f$lv(unsigned char *a);"
    done
    echo "static unsigned char (*fp7)(unsigned char *) = f7;"
    for lv in 14 13 12 11 10 9 8 7 6 5 4 3 2 1; do
        call="f$((lv + 1))"; [ $lv = 6 ] && call="fp7"
        echo "N static unsigned char f$lv(unsigned char *a) {"
        echo "    unsigned char *p0 = a, *p1 = a + 1, *p2 = a + 2, *p3 = a + 3, *p4 = a + 4, *p5 = a + 5, *p6 = a + 6, *p7 = a + 7;"
        echo "    unsigned char r = $call(a + 1);"
        echo "    return r + *p0 + *p1 + *p2 + *p3 + *p4 + *p5 + *p6 + *p7;"
        echo "}"
    done
    echo "int main(void) { OUT[0] = f1(g); OUT[1] = 0xAA; return 0; }"
} > $zlsrc
# f(lv, a) = f(lv+1, a+1) + g[a..a+7], f(15, a) = g[a]: f(1, 0) = $DF (mod 256)
for zomode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r zoname zoflags zolib <<< "$zomode"
    zobase=build/test/zp_locals_overflow_$zoname
    # (16-byte blocks: the default 8 fits the chain)
    # (-fno-lto: with link-time code generation the link chooses blocks that
    # fit, below; this is the wrappers' test)
    if $CC $zoflags -fno-lto -fzp-locals-max=16 -c $zlsrc -o $zobase.o45 2>/dev/null &&
       $LD -basic -o ${zobase}_xemu.prg $CRT0 $zobase.o45 $zolib 2>$zobase.err >/dev/null; then
        if grep -q "base-page storage: .* save and restore" $zobase.err; then
            run_xemu_test "zp_locals_overflow_$zoname" "${zobase}_xemu.prg" "C0C0" 2 "DF AA"
        else
            echo "FAIL: zp_locals_overflow_$zoname (no base-page storage warning)"
            failed=$((failed + 1))
        fi
        # the same chain with link-time code generation (#1052): blocks chosen
        # for the program, no wrapper, the same result
        if [ "${LTO:-1}" != 0 ] && $CC $zoflags -c $zlsrc -o ${zobase}_lto.o45 2>/dev/null &&
           $LD -basic -o ${zobase}_lto_xemu.prg $CRT0 ${zobase}_lto.o45 $zolib 2>${zobase}_lto.err >/dev/null &&
           ! grep -q "save and restore" ${zobase}_lto.err; then
            run_xemu_test "zp_locals_overflow_lto_$zoname" "${zobase}_lto_xemu.prg" "C0C0" 2 "DF AA"
        elif [ "${LTO:-1}" != 0 ]; then
            echo "FAIL: zp_locals_overflow_lto_$zoname (LTO: a wrapper, or the link failed: $(head -1 ${zobase}_lto.err))"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: zp_locals_overflow_$zoname (compilation/linking failed: $(head -1 $zobase.err))"
        failed=$((failed + 1))
    fi
done

# Test: the base-page blocks' area starts above the register pool the
# program names (ca45's cc45.bptop): below $80 alone, at $80 with an asm
# object writing all of $30-$7F (the blocks survive its calls), unchanged
# with one that names $7E but says .bptop $30
for zamode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r zaname zaflags zalib <<< "$zamode"
    echo "Testing test_zp_area_xemu.c ($zaname)..."
    zabase=build/test/test_zp_area_$zaname
    if $CC $zaflags -c src/test-resources/test_zp_area_xemu.c -o ${zabase}.o45 2>/dev/null &&
       $CC $zaflags -DCLOBBER -c src/test-resources/test_zp_area_xemu.c -o ${zabase}_c.o45 2>/dev/null &&
       $AS -c src/test-resources/test_zp_area_clob.s45 -o ${zabase}_clob.o45 >/dev/null 2>&1 &&
       $AS -c src/test-resources/test_zp_area_rom.s45 -o ${zabase}_rom.o45 >/dev/null 2>&1 &&
       $LD -basic -M ${zabase}.map -o ${zabase}_xemu.prg $CRT0 ${zabase}.o45 $zalib >/dev/null 2>&1 &&
       $LD -basic -M ${zabase}_rom.map -o ${zabase}_rom_xemu.prg $CRT0 ${zabase}.o45 ${zabase}_rom.o45 $zalib >/dev/null 2>&1 &&
       $LD -basic -M ${zabase}_c.map -o ${zabase}_c_xemu.prg $CRT0 ${zabase}_c.o45 ${zabase}_clob.o45 $zalib >/dev/null 2>&1; then
        zalo=$(grep -o "base-page blocks \$[0-9A-F]*" ${zabase}.map | tr -dc '0-9A-F')
        zarom=$(grep -o "base-page blocks \$[0-9A-F]*" ${zabase}_rom.map | tr -dc '0-9A-F')
        zaclob=$(grep -o "base-page blocks \$[0-9A-F]*" ${zabase}_c.map | tr -dc '0-9A-F')
        if [ -n "$zalo" ] && [ $((16#$zalo)) -lt 128 ] && [ "$zarom" = "$zalo" ] && [ "$zaclob" = "80" ]; then
            run_xemu_test "test_zp_area_$zaname" "${zabase}_xemu.prg" "C0C0" 3 "01 01 AA"
            run_xemu_test "test_zp_area_clob_$zaname" "${zabase}_c_xemu.prg" "C0C0" 3 "01 01 AA"
        else
            echo "FAIL: test_zp_area_$zaname (blocks at \$$zalo alone, \$$zarom with .bptop, \$$zaclob with the pool written)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: test_zp_area_$zaname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: the debug file (#202): cc45 -g's <program>.dbg against the program's
# memory: its variables' addresses hold what the program left there, its
# functions and lines are where the code is
mkdir -p build/test/debug_file
for dfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dfname dfflags <<< "$dfmode"
    echo "Testing the debug file ($dfname)..."
    dfp=build/test/debug_file/df_$dfname
    rm -f $dfp.prg $dfp.dbg $dfp.mem
    if $CC $dfflags -g src/test-resources/test_debug_file_xemu.c -o $dfp.prg >/dev/null 2>&1 && [ -f $dfp.dbg ]; then
        timeout 15 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem $dfp.mem -prg $dfp.prg >/dev/null 2>&1
        if python3 src/test/check_debug_file.py $dfp.dbg $dfp.mem $dfp.prg; then
            echo "SUCCESS: the debug file ($dfname)"
            passed=$((passed + 1))
        else
            echo "FAIL: the debug file ($dfname)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: the debug file ($dfname): cc45 -g wrote no .dbg"
        failed=$((failed + 1))
    fi
done

# Test: dbg45, the debugger (#202): a command-line session, the Debug Adapter
# Protocol (test_dbg45.sh). It needs an xemu with the monitor's breakpoint
# list ($DBG45_XEMU, else xemu-xmega65): without one it is skipped
# (both run in the background from the start, one after the other: they
# take a while, and use xemu's monitor, which no other test does; their
# results are counted at the end)

# Test: ca45 -c relocations: a difference of two labels is a constant
# (#336), "zp" segment labels are bytes of the program's base page (#335)
for crmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r crname crflags <<< "$crmode"
    echo "Testing test_ca45_reloc_xemu.c ($crname)..."
    if compile_link_test "src/test-resources/test_ca45_reloc_xemu.c" "build/test/test_ca45_reloc_${crname}_xemu.prg" "$crflags" "src/test-resources/test_ca45_reloc.s45"; then
        run_xemu_test "test_ca45_reloc_$crname" "build/test/test_ca45_reloc_${crname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_ca45_reloc_xemu.c $crname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: with the base page moved off page 0, base-page $00/$01 are RAM, not
# the CPU port (which answers only at CPU address $0000/$0001)
for cpmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cpname cpflags <<< "$cpmode"
    echo "Testing test_bp_cpuport_xemu.c ($cpname)..."
    if compile_link_test "src/test-resources/test_bp_cpuport_xemu.c" "build/test/test_bp_cpuport_${cpname}_xemu.prg" "$cpflags" "src/test-resources/test_bp_cpuport.s45"; then
        run_xemu_test "test_bp_cpuport_$cpname" "build/test/test_bp_cpuport_${cpname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    else
        echo "FAIL: test_bp_cpuport_xemu.c $cpname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: calls through function pointers and base-page blocks: a prototyped
# pointer reaches only functions with its parameter slots (cc45.isig /
# cc45.fsig), an unprototyped one or a cast every function whose address is
# used; callers' blocks survive. Without -DANY_CALLS, other_sig (no pointer
# has its parameters) shares caller_typed's bytes (ln45 -vv placement)
for ismode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r isname isflags islib <<< "$ismode"
    for isvar in "typed|" "any|-DANY_CALLS"; do
        IFS='|' read -r isvn isvf <<< "$isvar"
        echo "Testing test_icall_sig_xemu.c ($isname, $isvn)..."
        isbase=build/test/test_icall_sig_${isname}_$isvn
        if $CC $isflags $isvf -c src/test-resources/test_icall_sig_xemu.c -o $isbase.o45 2>/dev/null &&
           $LD -vv -basic -o ${isbase}_xemu.prg $CRT0 $isbase.o45 $islib > $isbase.log 2>&1; then
            iscaller=$(grep -o "base-page block: _caller_typed at \$[0-9a-f]*" $isbase.log | grep -o '[0-9a-f]*$')
            isother=$(grep -o "base-page block: _other_sig at \$[0-9a-f]*" $isbase.log | grep -o '[0-9a-f]*$')
            if [ "$isvn" = typed ] && { [ -z "$iscaller" ] || [ "$iscaller" != "$isother" ]; }; then
                echo "FAIL: test_icall_sig_${isname}_$isvn (other_sig at \$$isother, not with caller_typed at \$$iscaller)"
                failed=$((failed + 1))
            else
                run_xemu_test "test_icall_sig_${isname}_$isvn" "${isbase}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
            fi
        else
            echo "FAIL: test_icall_sig_xemu.c $isname $isvn (compilation/linking failed)"
            failed=$((failed + 1))
        fi
    done
done

# Test: 'signed' / 'unsigned' alone as a function pointer's return type at
# file scope, sizeof of a function pointer type
for pumode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r puname puflags <<< "$pumode"
    echo "Testing test_plain_unsigned_fnptr_xemu.c ($puname)..."
    if compile_link_test "src/test-resources/test_plain_unsigned_fnptr_xemu.c" "build/test/test_plain_unsigned_fnptr_${puname}_xemu.prg" "$puflags"; then
        run_xemu_test "test_plain_unsigned_fnptr_$puname" "build/test/test_plain_unsigned_fnptr_${puname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_plain_unsigned_fnptr_xemu.c $puname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: sizeof of a variable (an extern array, defined in another module)
# in static initializers (#312)
for esmode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r esname esflags eslib <<< "$esmode"
    echo "Testing test_extern_sizeof_xemu.c ($esname)..."
    esbase=build/test/test_extern_sizeof_$esname
    if $CC $esflags -c src/test-resources/test_extern_sizeof_xemu.c -o ${esbase}_a.o45 2>/dev/null &&
       $CC $esflags -c src/test-resources/test_extern_sizeof_b.c -o ${esbase}_b.o45 2>/dev/null &&
       $LD -basic -o ${esbase}_xemu.prg $CRT0 ${esbase}_a.o45 ${esbase}_b.o45 $eslib >/dev/null 2>&1; then
        run_xemu_test "test_extern_sizeof_$esname" "${esbase}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_extern_sizeof_xemu.c $esname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: constant expressions in static initializers and case labels, through
# ConstEval (#93)
for cemode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cename ceflags <<< "$cemode"
    echo "Testing test_const_eval_xemu.c ($cename)..."
    if compile_link_test "src/test-resources/test_const_eval_xemu.c" "build/test/test_const_eval_${cename}_xemu.prg" "$ceflags"; then
        run_xemu_test "test_const_eval_$cename" "build/test/test_const_eval_${cename}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_const_eval_xemu.c $cename (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: constant expressions the parser evaluates (array sizes, enum values,
# bit-field widths, _Static_assert), through ConstEval (#93)
for cpmode2 in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cp2name cp2flags <<< "$cpmode2"
    echo "Testing test_const_parse_xemu.c ($cp2name)..."
    if compile_link_test "src/test-resources/test_const_parse_xemu.c" "build/test/test_const_parse_${cp2name}_xemu.prg" "$cp2flags"; then
        run_xemu_test "test_const_parse_$cp2name" "build/test/test_const_parse_${cp2name}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_const_parse_xemu.c $cp2name (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: the constant folder decides on a literal's typed value (if / ?: /
# while with (unsigned)65536), _Alignas with a constant expression (#93)
for cfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cfname cfflags <<< "$cfmode"
    echo "Testing test_const_fold_xemu.c ($cfname)..."
    if compile_link_test "src/test-resources/test_const_fold_xemu.c" "build/test/test_const_fold_${cfname}_xemu.prg" "$cfflags"; then
        run_xemu_test "test_const_fold_$cfname" "build/test/test_const_fold_${cfname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_const_fold_xemu.c $cfname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: multiplies as calls of __mul16 / __mul32 outside loops, inline inside
# them, by default; every one a call with -fmul-call, none with -fno-mul-call
# (#317)
for mlmode in "zp_default|" "stack_default|-fno-zpcall" "zp_call|-fmul-call" "zp_inline|-fno-mul-call"; do
    IFS='|' read -r mlname mlflags <<< "$mlmode"
    echo "Testing test_mul_loop_xemu.c ($mlname)..."
    mlprg="build/test/test_mul_loop_${mlname}_xemu.prg"
    if compile_link_test "src/test-resources/test_mul_loop_xemu.c" "$mlprg" "$mlflags"; then
        mlcalls=$(./bin/nm45 -r "${mlprg%.prg}.o45" 2>/dev/null | grep -cE "__mul(16|32)")
        mlok=1
        case "$mlname" in
            *_inline) [ "$mlcalls" -eq 0 ] || mlok=0 ;;
            *) [ "$mlcalls" -gt 0 ] || mlok=0 ;;
        esac
        if [ $mlok = 1 ]; then
            run_xemu_test "test_mul_loop_$mlname" "$mlprg" "C0C0" 6 "01 01 01 01 01 AA"
        else
            echo "FAIL: test_mul_loop_$mlname ($mlcalls calls of __mul16/__mul32)"
            failed=$((failed + 1))
        fi
    else
        echo "FAIL: test_mul_loop_xemu.c $mlname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: elements of global arrays as name+off,y, no address built (#318)
for eymode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib"; do
    IFS='|' read -r eyname eyflags eylib <<< "$eymode"
    echo "Testing test_elem_y_xemu.c ($eyname)..."
    eybase=build/test/test_elem_y_$eyname
    if $CC $eyflags -c src/test-resources/test_elem_y_xemu.c -o ${eybase}_a.o45 2>/dev/null &&
       $CC $eyflags -c src/test-resources/test_elem_y_b.c -o ${eybase}_b.o45 2>/dev/null &&
       $LD -basic -o ${eybase}_xemu.prg $CRT0 ${eybase}_a.o45 ${eybase}_b.o45 $eylib >/dev/null 2>&1; then
        run_xemu_test "test_elem_y_$eyname" "${eybase}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_elem_y_xemu.c $eyname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: copy and fill loops as memmove / memset (#323): the loops' results,
# and that the ones that should are calls (and the others not)
for limode in "zp|-floop-idioms" "stack|-fno-zpcall -floop-idioms"; do
    IFS='|' read -r liname liflags <<< "$limode"
    echo "Testing test_loop_idiom_xemu.c ($liname)..."
    liprg="build/test/test_loop_idiom_${liname}_xemu.prg"
    if compile_link_test "src/test-resources/test_loop_idiom_xemu.c" "$liprg" "$liflags" &&
       $CC $liflags -S src/test-resources/test_loop_idiom_xemu.c -o "${liprg%.prg}.s45" 2>/dev/null &&
       [ "$(grep -cE 'jsr (_memmove|_memset)' "${liprg%.prg}.s45")" -eq 14 ]; then
        run_xemu_test "test_loop_idiom_$liname" "$liprg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_loop_idiom_xemu.c $liname (build failed or not 14 memmove / memset calls)"
        failed=$((failed + 1))
    fi
done

# Test: a global's address as a condition tests all its bytes (#315)
for acmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r acname acflags <<< "$acmode"
    echo "Testing test_addr_cond_xemu.c ($acname)..."
    if compile_link_test "src/test-resources/test_addr_cond_xemu.c" "build/test/test_addr_cond_${acname}_xemu.prg" "$acflags"; then
        run_xemu_test "test_addr_cond_$acname" "build/test/test_addr_cond_${acname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_addr_cond_xemu.c $acname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: static functions named in array and struct initializers, with or
# without & (#326)
for sfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sfname sfflags <<< "$sfmode"
    echo "Testing test_static_fn_table_xemu.c ($sfname)..."
    if compile_link_test "src/test-resources/test_static_fn_table_xemu.c" "build/test/test_static_fn_table_${sfname}_xemu.prg" "$sfflags"; then
        run_xemu_test "test_static_fn_table_$sfname" "build/test/test_static_fn_table_${sfname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_static_fn_table_xemu.c $sfname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: memcpy, memmove, memset by DMA (#325), dma_copy_far / dma_fill_far
# in asm (#319)
for dmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r dmname dmflags <<< "$dmmode"
    echo "Testing test_dma_mem_xemu.c ($dmname)..."
    if compile_link_test "src/test-resources/test_dma_mem_xemu.c" "build/test/test_dma_mem_${dmname}_xemu.prg" "$dmflags"; then
        run_xemu_test "test_dma_mem_$dmname" "build/test/test_dma_mem_${dmname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_dma_mem_xemu.c $dmname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: the faster strcmp, strcpy, memcpy and divisions (#1370): lengths
# around pages and pairs, strcpy's return value past a page, strcpy of a
# literal (a memcpy from -O2 on the MEGA65, not at -Os), dividends with zero
# high bytes
for sfmode in "zp|" "stack|-fno-zpcall" "o3|-O3" "os|-Os"; do
    IFS='|' read -r sfname sfflags <<< "$sfmode"
    echo "Testing test_strmem_fast_xemu.c ($sfname)..."
    xemu_case "FAIL: test_strmem_fast_xemu.c $sfname (compilation/linking failed)" "src/test-resources/test_strmem_fast_xemu.c" "build/test/test_strmem_fast_${sfname}_xemu.prg" "$sfflags" -- "test_strmem_fast_$sfname" "build/test/test_strmem_fast_${sfname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: arguments converted to the parameter's type: an integer to a wide
# integer parameter of a static function returning a struct, u128 -= a char
# variable, -1 to an unsigned long (found with pr93213)
for wamode in "zp|" "stack|-fno-zpcall" "signed|-fsigned-default"; do
    IFS='|' read -r waname waflags <<< "$wamode"
    echo "Testing test_wide_args_xemu.c ($waname)..."
    if compile_link_test "src/test-resources/test_wide_args_xemu.c" "build/test/test_wide_args_${waname}_xemu.prg" "$waflags"; then
        run_xemu_test "test_wide_args_$waname" "build/test/test_wide_args_${waname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
    else
        echo "FAIL: test_wide_args_xemu.c $waname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: SAC locals never live at the same time share their storage (#324);
# those live together (a loop's, values across calls) keep theirs. Built
# with -fno-zp-locals too (the values in the SAC block, not the base-page one)
for ssmode in "zp|-fno-zp-locals|lib/build/c45.lib" "stack|-fno-zpcall -fno-zp-locals|lib/build/c45_stack.lib" \
              "zp_bp||lib/build/c45.lib" "frame|-fno-staticalloc|lib/build/c45.lib"; do
    IFS='|' read -r ssname ssflags sslib <<< "$ssmode"
    echo "Testing test_sac_share_xemu.c ($ssname)..."
    ssbase=build/test/test_sac_share_$ssname
    if $CC $ssflags -c src/test-resources/test_sac_share_xemu.c -o ${ssbase}_a.o45 2>/dev/null &&
       $CC $ssflags -c src/test-resources/test_sac_share_b.c -o ${ssbase}_b.o45 2>/dev/null &&
       $LD -basic -o ${ssbase}_xemu.prg ${ssbase}_a.o45 ${ssbase}_b.o45 $sslib >/dev/null 2>&1; then
        run_xemu_test "test_sac_share_$ssname" "${ssbase}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_sac_share_xemu.c $ssname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: a stack frame's locals never live at the same time share their bytes
# (#65); those live together (a loop's, values across calls, recursion) keep
# theirs. With -fno-frame-slot-sharing too (each its own bytes)
for fsmode in "zp||lib/build/c45.lib" "stack|-fno-zpcall|lib/build/c45_stack.lib" \
              "zp_off|-fno-frame-slot-sharing|lib/build/c45.lib"; do
    IFS='|' read -r fsname fsflags fslib <<< "$fsmode"
    echo "Testing test_frame_share_xemu.c ($fsname)..."
    fsbase=build/test/test_frame_share_$fsname
    if $CC $fsflags -c src/test-resources/test_frame_share_xemu.c -o ${fsbase}_a.o45 2>/dev/null &&
       $CC $fsflags -c src/test-resources/test_sac_share_b.c -o ${fsbase}_b.o45 2>/dev/null &&
       $LD -basic -o ${fsbase}_xemu.prg ${fsbase}_a.o45 ${fsbase}_b.o45 $fslib >/dev/null 2>&1; then
        run_xemu_test "test_frame_share_$fsname" "${fsbase}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_frame_share_xemu.c $fsname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: CSE reuses loads of a global across stores to other globals (#320),
# loads again after a store into the same one, through a pointer, a call;
# a volatile global is read each time (tick_twice reads _tick twice)
for lrmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lrname lrflags <<< "$lrmode"
    echo "Testing test_load_reuse_xemu.c ($lrname)..."
    lrprg="build/test/test_load_reuse_${lrname}_xemu.prg"
    if compile_link_test "src/test-resources/test_load_reuse_xemu.c" "$lrprg" "$lrflags" &&
       $CC $lrflags -S src/test-resources/test_load_reuse_xemu.c -o "${lrprg%.prg}.s45" 2>/dev/null &&
       [ "$(sed -n '/proc _tick_twice/,/endproc/p' "${lrprg%.prg}.s45" | grep -cE '(lda|adc|ldx|ldy) _tick')" -ge 2 ]; then
        run_xemu_test "test_load_reuse_$lrname" "$lrprg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_load_reuse_xemu.c $lrname (build failed, or tick_twice reads _tick once)"
        failed=$((failed + 1))
    fi
done

# Test: several wide integer operations in one expression (#329)
for wcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r wcname wcflags <<< "$wcmode"
    echo "Testing test_wide_chain_xemu.c ($wcname)..."
    if compile_link_test "src/test-resources/test_wide_chain_xemu.c" "build/test/test_wide_chain_${wcname}_xemu.prg" "$wcflags"; then
        run_xemu_test "test_wide_chain_$wcname" "build/test/test_wide_chain_${wcname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_wide_chain_xemu.c $wcname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: shifts and division of wide integers (#330): <<, >> (arithmetic),
# / and % (signed), the compound assignments
for sdmode in "zp|" "stack|-fno-zpcall" "signed|-fsigned-default"; do
    IFS='|' read -r sdname sdflags <<< "$sdmode"
    echo "Testing test_wide_shiftdiv_xemu.c ($sdname)..."
    if compile_link_test "src/test-resources/test_wide_shiftdiv_xemu.c" "build/test/test_wide_shiftdiv_${sdname}_xemu.prg" "$sdflags"; then
        run_xemu_test "test_wide_shiftdiv_$sdname" "build/test/test_wide_shiftdiv_${sdname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
    else
        echo "FAIL: test_wide_shiftdiv_xemu.c $sdname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: ln45's program-wide base-page plan (#304), both conventions: pass 1
# writes it (--zp-plan-out), pass 2 follows it (-fzp-plan) and runs; many()'s
# block gets more than the 16 bytes a function gets without a plan; a plan
# written from pass 2 is the same (two passes converge); a stale plan (names
# that no longer exist) still links and runs
for zpmode in "zp|$STDLIB|" "stack|$STDLIB_STACK|-fno-zpcall"; do
    IFS='|' read -r zpname zplib zpflags <<< "$zpmode"
    echo "Testing the base-page plan ($zpname)..."
    zpd=build/test/zp_plan_$zpname
    rm -rf $zpd; mkdir -p $zpd
    zpok=1
    for f in main chain; do $CC $zpflags -c src/test-resources/zp_plan/$f.c -o $zpd/$f.o45 >/dev/null 2>&1 || zpok=0; done
    $LD -basic --zp-plan-out=$zpd/plan.zar -o $zpd/p1.prg $zpd/main.o45 $zpd/chain.o45 $zplib >/dev/null 2>&1 || zpok=0
    for f in main chain; do $CC $zpflags -fzp-plan=$zpd/plan.zar -c src/test-resources/zp_plan/$f.c -o $zpd/$f.o45 >/dev/null 2>&1 || zpok=0; done
    $LD -basic --zp-plan-out=$zpd/plan2.zar -o $zpd/p2.prg $zpd/main.o45 $zpd/chain.o45 $zplib > $zpd/p2.log 2>&1 || zpok=0
    many=$(./bin/nm45 $zpd/main.o45 2>/dev/null | awk '$3 == "cc45.zarsize._many" { print $1 }')
    many=$((16#${many:-0}))
    printf 'fn _many _many__local_999 _gone__local_1\nfn _gone _gone__local_1\n' > $zpd/stale.zar
    for f in main chain; do $CC $zpflags -fzp-plan=$zpd/stale.zar -c src/test-resources/zp_plan/$f.c -o $zpd/s_$f.o45 >/dev/null 2>&1 || zpok=0; done
    $LD -basic -o $zpd/stale.prg $zpd/s_main.o45 $zpd/s_chain.o45 $zplib >/dev/null 2>&1 || zpok=0
    if [ $zpok = 1 ] && grep -q "^fn _many _many__" $zpd/plan.zar && [ "${many:-0}" -gt 16 ] &&
       cmp -s <(grep "^fn" $zpd/plan.zar) <(grep "^fn" $zpd/plan2.zar) && ! grep -q "base-page storage" $zpd/p2.log; then
        run_xemu_test "test_zp_plan_$zpname" "$zpd/p2.prg" "C0C0" 4 "01 01 01 AA"
        run_xemu_test "test_zp_plan_stale_$zpname" "$zpd/stale.prg" "C0C0" 4 "01 01 01 AA"
    else
        echo "FAIL: the base-page plan $zpname (build or link failed, many() block ${many:-?} bytes, or the plans differ)"
        failed=$((failed + 1))
    fi
done

# Test: struct members declared several to a line (#333)
for mdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r mdname mdflags <<< "$mdmode"
    echo "Testing test_member_decls_xemu.c ($mdname)..."
    if compile_link_test "src/test-resources/test_member_decls_xemu.c" "build/test/test_member_decls_${mdname}_xemu.prg" "$mdflags"; then
        run_xemu_test "test_member_decls_$mdname" "build/test/test_member_decls_${mdname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
    else
        echo "FAIL: test_member_decls_xemu.c $mdname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: GCC statement expressions ({ stmt; ...; expr; })
for semode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sename seflags <<< "$semode"
    echo "Testing test_stmt_expr_xemu.c ($sename)..."
    xemu_case "FAIL: test_stmt_expr_xemu.c $sename (compilation/linking failed)" "src/test-resources/test_stmt_expr_xemu.c" "build/test/test_stmt_expr_${sename}_xemu.prg" "$seflags" -- "test_stmt_expr_$sename" "build/test/test_stmt_expr_${sename}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: float overflow saturation, float literals, function-pointer argument
# conversion, byte-indexed access to a float's bytes
for frmode in "zp|" "stack|-fno-zpcall" "fast|-ffast-float"; do
    IFS='|' read -r frname frflags <<< "$frmode"
    echo "Testing test_float_range_xemu.c ($frname)..."
    xemu_case "FAIL: test_float_range_xemu.c $frname (compilation/linking failed)" "src/test-resources/test_float_range_xemu.c" "build/test/test_float_range_${frname}_xemu.prg" "$frflags" -- "test_float_range_$frname" "build/test/test_float_range_${frname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: structs through '...', 2-D array members, ++/-- on stack-frame
# locals, signed int -> float conversion
for vsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vsname vsflags <<< "$vsmode"
    echo "Testing test_varargs_struct_xemu.c ($vsname)..."
    xemu_case "FAIL: test_varargs_struct_xemu.c $vsname (compilation/linking failed)" "src/test-resources/test_varargs_struct_xemu.c" "build/test/test_varargs_struct_${vsname}_xemu.prg" "$vsflags" -- "test_varargs_struct_$vsname" "build/test/test_varargs_struct_${vsname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: sign extension (signed shifts, int -> long before a 32-bit add),
# sprintf %f, va_list passed to always_inline functions
for sxmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sxname sxflags <<< "$sxmode"
    echo "Testing test_signext_xemu.c ($sxname)..."
    xemu_case "FAIL: test_signext_xemu.c $sxname (compilation/linking failed)" "src/test-resources/test_signext_xemu.c" "build/test/test_signext_${sxname}_xemu.prg" "$sxflags" -- "test_signext_$sxname" "build/test/test_signext_${sxname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: local aggregate initializers (nested braces, unions, designators,
# run-time values), pp-numbers and char constants vs macros, float limits
for limode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r liname liflags <<< "$limode"
    echo "Testing test_local_init_xemu.c ($liname)..."
    xemu_case "FAIL: test_local_init_xemu.c $liname (compilation/linking failed)" "src/test-resources/test_local_init_xemu.c" "build/test/test_local_init_${liname}_xemu.prg" "$liflags" -- "test_local_init_$liname" "build/test/test_local_init_${liname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: math domain/range errors return (no ROM ?ILLEGAL QUANTITY/?OVERFLOW
# stop) with EDOM/ERANGE in errno; strtof overflow/underflow
for memode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r mename meflags <<< "$memode"
    echo "Testing test_math_errors_xemu.c ($mename)..."
    xemu_case "FAIL: test_math_errors_xemu.c $mename (compilation/linking failed)" "src/test-resources/test_math_errors_xemu.c" "build/test/test_math_errors_${mename}_xemu.prg" "$meflags" -- "test_math_errors_$mename" "build/test/test_math_errors_${mename}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: bitfield stores (16/32-bit units, signed fields, char units next to
# other members, unnamed ':0' fields in initializers)
for bsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bsname bsflags <<< "$bsmode"
    echo "Testing test_bitfield_store_xemu.c ($bsname)..."
    xemu_case "FAIL: test_bitfield_store_xemu.c $bsname (compilation/linking failed)" "src/test-resources/test_bitfield_store_xemu.c" "build/test/test_bitfield_store_${bsname}_xemu.prg" "$bsflags" -- "test_bitfield_store_$bsname" "build/test/test_bitfield_store_${bsname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: link-time constant initializers (label tables for goto *, string +
# offset, &a[i][j], arr + n, global char arrays, extern then definition)
for simode2 in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sname sflags <<< "$simode2"
    echo "Testing test_static_init_xemu.c ($sname)..."
    xemu_case "FAIL: test_static_init_xemu.c $sname (compilation/linking failed)" "src/test-resources/test_static_init_xemu.c" "build/test/test_static_init_${sname}_xemu.prg" "$sflags" -- "test_static_init_$sname" "build/test/test_static_init_${sname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: code generation fixes (variable shifts, sign extension, ++/-- on
# lvalues, array parameters, variable-length arrays, compound literals,
# static locals)
for cgmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r cgname cgflags <<< "$cgmode"
    echo "Testing test_codegen_fixes_xemu.c ($cgname)..."
    xemu_case "FAIL: test_codegen_fixes_xemu.c $cgname (compilation/linking failed)" "src/test-resources/test_codegen_fixes_xemu.c" "build/test/test_codegen_fixes_${cgname}_xemu.prg" "$cgflags" -- "test_codegen_fixes_$cgname" "build/test/test_codegen_fixes_${cgname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: GCC builtins (bit ops, offsetof, expect, choose_expr, return
# address, overflow) and printf formatting
for bimode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r biname biflags <<< "$bimode"
    echo "Testing test_builtins_xemu.c ($biname)..."
    xemu_case "FAIL: test_builtins_xemu.c $biname (compilation/linking failed)" "src/test-resources/test_builtins_xemu.c" "build/test/test_builtins_${biname}_xemu.prg" "$biflags" -- "test_builtins_$biname" "build/test/test_builtins_${biname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: the __builtin_ library functions with no #include (#891)
for bnmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bnname bnflags <<< "$bnmode"
    echo "Testing test_builtin_nodecl_xemu.c ($bnname)..."
    xemu_case "FAIL: test_builtin_nodecl_xemu.c $bnname (compilation/linking failed)" "src/test-resources/test_builtin_nodecl_xemu.c" "build/test/test_builtin_nodecl_${bnname}_xemu.prg" "$bnflags" -- "test_builtin_nodecl_$bnname" "build/test/test_builtin_nodecl_${bnname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: nested struct definitions, zero-length arrays, extended asm
# operands, written constant SAC parameters
for samode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r saname saflags <<< "$samode"
    echo "Testing test_struct_asm_xemu.c ($saname)..."
    xemu_case "FAIL: test_struct_asm_xemu.c $saname (compilation/linking failed)" "src/test-resources/test_struct_asm_xemu.c" "build/test/test_struct_asm_${saname}_xemu.prg" "$saflags" -- "test_struct_asm_$saname" "build/test/test_struct_asm_${saname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: nested functions (static chain, non-local goto, trampolines),
# pointers to arrays, alias/aligned attributes, preprocessor forms
for ndmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ndname ndflags <<< "$ndmode"
    echo "Testing test_nested_decl_xemu.c ($ndname)..."
    xemu_case "FAIL: test_nested_decl_xemu.c $ndname (compilation/linking failed)" "src/test-resources/test_nested_decl_xemu.c" "build/test/test_nested_decl_${ndname}_xemu.prg" "$ndflags" -- "test_nested_decl_$ndname" "build/test/test_nested_decl_${ndname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: structs with run-time member sizes, large stack frames, __int128 from
# int, wide strings, complex members, label differences, push/pop_macro
for vmmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vmname vmflags <<< "$vmmode"
    echo "Testing test_vmstruct_misc_xemu.c ($vmname)..."
    xemu_case "FAIL: test_vmstruct_misc_xemu.c $vmname (compilation/linking failed)" "src/test-resources/test_vmstruct_misc_xemu.c" "build/test/test_vmstruct_misc_${vmname}_xemu.prg" "$vmflags" -- "test_vmstruct_misc_$vmname" "build/test/test_vmstruct_misc_${vmname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: GCC vector extension (vector_size) and compound literal initializers
for vcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r vcname vcflags <<< "$vcmode"
    echo "Testing test_vector_xemu.c ($vcname)..."
    xemu_case "FAIL: test_vector_xemu.c $vcname (compilation/linking failed)" "src/test-resources/test_vector_xemu.c" "build/test/test_vector_${vcname}_xemu.prg" "$vcflags" -- "test_vector_$vcname" "build/test/test_vector_${vcname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: the IR optimizer passes keep results (all on at -O2; all off at -O0)
for iomode in "zp|" "stack|-fno-zpcall" "O0|-O0"; do
    IFS='|' read -r ioname ioflags <<< "$iomode"
    echo "Testing test_iropt_xemu.c ($ioname)..."
    xemu_case "FAIL: test_iropt_xemu.c $ioname (compilation/linking failed)" "src/test-resources/test_iropt_xemu.c" "build/test/test_iropt_${ioname}_xemu.prg" "$ioflags" -- "test_iropt_$ioname" "build/test/test_iropt_${ioname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: __jsr with several register values that are not constants: each
# register loaded from where its value lives, or through its __jsr byte (a
# frame local, a value another value's evaluation changes), with and without
# the optimizer and static allocation
for jrmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O0stack|-O0 -fno-zpcall" "frame|-fno-staticalloc"; do
    IFS='|' read -r jrname jrflags <<< "$jrmode"
    echo "Testing test_jsr_regs_xemu.c ($jrname)..."
    xemu_case "FAIL: test_jsr_regs_xemu.c $jrname (compilation/linking failed)" "src/test-resources/test_jsr_regs_xemu.c" "build/test/test_jsr_regs_${jrname}_xemu.prg" "$jrflags" -- "test_jsr_regs_$jrname" "build/test/test_jsr_regs_${jrname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: a value computed inside a loop and used after it keeps its register
# over the whole loop (#561: a break out of a rotated loop's body)
for llmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "frame|-fno-staticalloc"; do
    IFS='|' read -r llname llflags <<< "$llmode"
    echo "Testing test_loop_live_xemu.c ($llname)..."
    xemu_case "FAIL: test_loop_live_xemu.c $llname (compilation/linking failed)" "src/test-resources/test_loop_live_xemu.c" "build/test/test_loop_live_${llname}_xemu.prg" "$llflags" -- "test_loop_live_$llname" "build/test/test_loop_live_${llname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: constant expressions as the array sizes of the struct members after
# the first in a declarator list (#563)
for sdmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r sdname sdflags <<< "$sdmode"
    echo "Testing test_struct_dims_xemu.c ($sdname)..."
    xemu_case "FAIL: test_struct_dims_xemu.c $sdname (compilation/linking failed)" "src/test-resources/test_struct_dims_xemu.c" "build/test/test_struct_dims_${sdname}_xemu.prg" "$sdflags" -- "test_struct_dims_$sdname" "build/test/test_struct_dims_${sdname}_xemu.prg" "C0C0" 3 "01 01 AA"
done

# Test: 16-bit elements of small static arrays as name,y / name+1,y, in the
# element address's block and in others; the cases that keep a pointer (#568)
for awmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "frame|-fno-staticalloc"; do
    IFS='|' read -r awname awflags <<< "$awmode"
    echo "Testing test_absy_word_xemu.c ($awname)..."
    xemu_case "FAIL: test_absy_word_xemu.c $awname (compilation/linking failed)" "src/test-resources/test_absy_word_xemu.c" "build/test/test_absy_word_${awname}_xemu.prg" "$awflags" -- "test_absy_word_$awname" "build/test/test_absy_word_${awname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: an arm of ?: reuses what its condition computed and loaded, and
# loads again when memory may have changed (#567)
for crmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nocse|-fno-cse"; do
    IFS='|' read -r crname crflags <<< "$crmode"
    echo "Testing test_cond_reuse_xemu.c ($crname)..."
    xemu_case "FAIL: test_cond_reuse_xemu.c $crname (compilation/linking failed)" "src/test-resources/test_cond_reuse_xemu.c" "build/test/test_cond_reuse_${crname}_xemu.prg" "$crflags" -- "test_cond_reuse_$crname" "build/test/test_cond_reuse_${crname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: an element address every arm of a switch or an if computes is
# computed once before the branch; not when the index may change on the way
# to an arm (#566)
for hamode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nocse|-fno-cse"; do
    IFS='|' read -r haname haflags <<< "$hamode"
    echo "Testing test_hoist_addr_xemu.c ($haname)..."
    xemu_case "FAIL: test_hoist_addr_xemu.c $haname (compilation/linking failed)" "src/test-resources/test_hoist_addr_xemu.c" "build/test/test_hoist_addr_${haname}_xemu.prg" "$haflags" -- "test_hoist_addr_$haname" "build/test/test_hoist_addr_${haname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: the comma operator in if/while/do/switch conditions, return, a
# subscript, the middle of ?: and sizeof (#572)
for cemode in "zp|" "stack|-fno-zpcall" "O0|-O0"; do
    IFS='|' read -r cename ceflags <<< "$cemode"
    echo "Testing test_comma_expr_xemu.c ($cename)..."
    xemu_case "FAIL: test_comma_expr_xemu.c $cename (compilation/linking failed)" "src/test-resources/test_comma_expr_xemu.c" "build/test/test_comma_expr_${cename}_xemu.prg" "$ceflags" -- "test_comma_expr_$cename" "build/test/test_comma_expr_${cename}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: a ?: used as a byte with a constant arm is computed in 8 bits, one
# used wider is not; a loop with an early return (ca45's BRA to the next
# instruction) (the leftovers of #567 and #566)
for ctmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nonarrow|-fno-type-narrowing"; do
    IFS='|' read -r ctname ctflags <<< "$ctmode"
    echo "Testing test_clamp_tail_xemu.c ($ctname)..."
    xemu_case "FAIL: test_clamp_tail_xemu.c $ctname (compilation/linking failed)" "src/test-resources/test_clamp_tail_xemu.c" "build/test/test_clamp_tail_${ctname}_xemu.prg" "$ctflags" -- "test_clamp_tail_$ctname" "build/test/test_clamp_tail_${ctname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# Test: ca45 drops a base-page store no path reads (branches followed) and
# keeps the registers at a label several forward branches reach
for blmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O3|-O3" "noinline|-fno-inline-small-functions"; do
    IFS='|' read -r blname blflags <<< "$blmode"
    echo "Testing test_branch_liveness_xemu.c ($blname)..."
    xemu_case "FAIL: test_branch_liveness_xemu.c $blname (compilation/linking failed)" "src/test-resources/test_branch_liveness_xemu.c" "build/test/test_branch_liveness_${blname}_xemu.prg" "$blflags" -- "test_branch_liveness_$blname" "build/test/test_branch_liveness_${blname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# Test: a store through a pointer goes to a constant address only while the
# pointer holds it (#581: *p ^= K, pointers stepped / assigned / aliased)
for pcmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1" "O3|-O3" "noinl|-fno-inline-small-functions"; do
    IFS='|' read -r pcname pcflags <<< "$pcmode"
    echo "Testing test_ptr_const_store_xemu.c ($pcname)..."
    xemu_case "FAIL: test_ptr_const_store_xemu.c $pcname (compilation/linking failed)" "src/test-resources/test_ptr_const_store_xemu.c" "build/test/test_ptr_const_store_${pcname}_xemu.prg" "$pcflags" -- "test_ptr_const_store_$pcname" "build/test/test_ptr_const_store_${pcname}_xemu.prg" "C0C0" 11 "01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: ca45 drops an ldy #0 with Y already 0 and loads of A / Y a function's
# rts does not return (#586); Y still loaded after a loop, a merge, a call
# (and ldx $zp ... txa as lda $zp)
for rlmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1" "O3|-O3"; do
    IFS='|' read -r rlname rlflags <<< "$rlmode"
    echo "Testing test_redundant_ldy_xemu.c ($rlname)..."
    xemu_case "FAIL: test_redundant_ldy_xemu.c $rlname (compilation/linking failed)" "src/test-resources/test_redundant_ldy_xemu.c" "build/test/test_redundant_ldy_${rlname}_xemu.prg" "$rlflags" -- "test_redundant_ldy_$rlname" "build/test/test_redundant_ldy_${rlname}_xemu.prg" "C0C0" 12 "01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: a 16-bit value times a byte constant as a 32-bit product (a far struct
# array's element offset, #585): __mul16y32, the value read before its widening
for fmmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1" "O3|-O3" "nocall|-fno-mul-call"; do
    IFS='|' read -r fmname fmflags <<< "$fmmode"
    echo "Testing test_far_index_mul_xemu.c ($fmname)..."
    xemu_case "FAIL: test_far_index_mul_xemu.c $fmname (compilation/linking failed)" "src/test-resources/test_far_index_mul_xemu.c" "build/test/test_far_index_mul_${fmname}_xemu.prg" "$fmflags" -- "test_far_index_mul_$fmname" "build/test/test_far_index_mul_${fmname}_xemu.prg" "C0C0" 14 "01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: an array member of a struct / union is its address (#594: s.a + n kept
# the address's low byte); element scaling, ->, rows of a 2-D member
for mdmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1" "O3|-O3"; do
    IFS='|' read -r mdname mdflags <<< "$mdmode"
    echo "Testing test_member_array_decay_xemu.c ($mdname)..."
    xemu_case "FAIL: test_member_array_decay_xemu.c $mdname (compilation/linking failed)" "src/test-resources/test_member_array_decay_xemu.c" "build/test/test_member_array_decay_${mdname}_xemu.prg" "$mdflags" -- "test_member_array_decay_$mdname" "build/test/test_member_array_decay_${mdname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: string/character literal encoding prefixes p"..." s"..." a"..." @"..."
for spmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r spname spflags <<< "$spmode"
    echo "Testing test_string_prefix_xemu.c ($spname)..."
    xemu_case "FAIL: test_string_prefix_xemu.c $spname (compilation/linking failed)" "src/test-resources/test_string_prefix_xemu.c" "build/test/test_string_prefix_${spname}_xemu.prg" "$spflags" -- "test_string_prefix_$spname" "build/test/test_string_prefix_${spname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: loop interchange keeps results (nests it swaps and nests it must not)
for limode in "plain|" "zp|-floop-interchange" "stack|-floop-interchange -fno-zpcall"; do
    IFS='|' read -r liname liflags <<< "$limode"
    echo "Testing test_interchange_xemu.c ($liname)..."
    xemu_case "FAIL: test_interchange_xemu.c $liname (compilation/linking failed)" "src/test-resources/test_interchange_xemu.c" "build/test/test_interchange_${liname}_xemu.prg" "$liflags" -- "test_interchange_$liname" "build/test/test_interchange_${liname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: printf/sprintf %f %e %g over the whole float range (BASIC 65 ROM digits)
for pfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r pfname pfflags <<< "$pfmode"
    echo "Testing test_printf_float_xemu.c ($pfname)..."
    xemu_case "FAIL: test_printf_float_xemu.c $pfname (compilation/linking failed)" "src/test-resources/test_printf_float_xemu.c" "build/test/test_printf_float_${pfname}_xemu.prg" "$pfflags" -- "test_printf_float_$pfname" "build/test/test_printf_float_${pfname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Test: automatic inlining (-O2) keeps results; -O0 for comparison
for inmode in "zp|-O2" "stack|-O2 -fno-zpcall" "O0|-O0"; do
    IFS='|' read -r inname inflags <<< "$inmode"
    echo "Testing test_inline_xemu.c ($inname)..."
    xemu_case "FAIL: test_inline_xemu.c $inname (compilation/linking failed)" "src/test-resources/test_inline_xemu.c" "build/test/test_inline_${inname}_xemu.prg" "$inflags" -- "test_inline_$inname" "build/test/test_inline_${inname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: loop unrolling keeps results (continue, break, nesting, char, zero trips)
for unmode in "plain|" "zp|-floop-unrolling" "stack|-floop-unrolling -fno-zpcall"; do
    IFS='|' read -r unname unflags <<< "$unmode"
    echo "Testing test_unroll_xemu.c ($unname)..."
    xemu_case "FAIL: test_unroll_xemu.c $unname (compilation/linking failed)" "src/test-resources/test_unroll_xemu.c" "build/test/test_unroll_${unname}_xemu.prg" "$unflags" -- "test_unroll_$unname" "build/test/test_unroll_${unname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: malloc / free / calloc / realloc on the default heap
for mlmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r mlname mlflags <<< "$mlmode"
    echo "Testing test_malloc_xemu.c ($mlname)..."
    xemu_case "FAIL: test_malloc_xemu.c $mlname (compilation/linking failed)" "src/test-resources/test_malloc_xemu.c" "build/test/test_malloc_${mlname}_xemu.prg" "$mlflags" -- "test_malloc_$mlname" "build/test/test_malloc_${mlname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: one-step build (cc45 file.c -o file.prg: cc45 runs ca45 and ln45 with
# the standard library of the calling convention)
for osmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r osname osflags <<< "$osmode"
    echo "Testing one-step cc45 -o .prg ($osname)..."
    if $CC $osflags src/test-resources/test_stdint_xemu.c -o "build/test/test_onestep_${osname}_xemu.prg" >/dev/null 2>&1; then
        run_xemu_test "test_onestep_$osname" "build/test/test_onestep_${osname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: one-step cc45 -o .prg $osname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done

# Test: <stdint.h> signed exact-width types in the default (unsigned) mode
for simode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r siname siflags <<< "$simode"
    echo "Testing test_stdint_xemu.c ($siname)..."
    xemu_case "FAIL: test_stdint_xemu.c $siname (compilation/linking failed)" "src/test-resources/test_stdint_xemu.c" "build/test/test_stdint_${siname}_xemu.prg" "$siflags" -- "test_stdint_$siname" "build/test/test_stdint_${siname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: int64_t (struct __int64): arithmetic, narrowing, parameters, comparisons
for i6mode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r i6name i6flags <<< "$i6mode"
    echo "Testing test_int64_xemu.c ($i6name)..."
    xemu_case "FAIL: test_int64_xemu.c $i6name (compilation/linking failed)" "src/test-resources/test_int64_xemu.c" "build/test/test_int64_${i6name}_xemu.prg" "$i6flags" -- "test_int64_$i6name" "build/test/test_int64_${i6name}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# Test: pointer/float compound assignment, float initializers, nested
# function static chain, variably modified parameters
for ammode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r amname amflags <<< "$ammode"
    echo "Testing test_arith_misc_xemu.c ($amname)..."
    xemu_case "FAIL: test_arith_misc_xemu.c $amname (compilation/linking failed)" "src/test-resources/test_arith_misc_xemu.c" "build/test/test_arith_misc_${amname}_xemu.prg" "$amflags" -- "test_arith_misc_$amname" "build/test/test_arith_misc_${amname}_xemu.prg" "C0C0" 7 "01 01 01 01 01 01 AA"
done

# Test: stack frames (recursion via SAC fallback, caller FP preserved, long return)
echo "Testing test_stackframe_xemu.c (stack frames)..."
xemu_case "FAIL: test_stackframe_xemu.c (compilation/linking failed)" "src/test-resources/test_stackframe_xemu.c" "build/test/test_stackframe_xemu.prg" -- "test_stackframe" "build/test/test_stackframe_xemu.prg" "C0B0" 7 "15 79 00 56 12 34 AA"

# Test: && / || as values (short-circuit result must be 0/1, not stale)
echo "Testing test_logical_value_xemu.c (logical operators as values)..."
xemu_case "FAIL: test_logical_value_xemu.c (compilation/linking failed)" "src/test-resources/test_logical_value_xemu.c" "build/test/test_logical_value_xemu.prg" -- "test_logical_value" "build/test/test_logical_value_xemu.prg" "C0A0" 9 "01 00 01 00 01 00 01 01 AA"

# Test: && / || as values whose last operand is a _Bool, copied (#932); both conventions
for abmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r abname abflags <<< "$abmode"
    echo "Testing test_andor_bool_xemu.c ($abname)..."
    xemu_case "FAIL: test_andor_bool_xemu.c $abname (compilation/linking failed)" "src/test-resources/test_andor_bool_xemu.c" "build/test/test_andor_bool_${abname}_xemu.prg" "$abflags" -- "test_andor_bool_$abname" "build/test/test_andor_bool_${abname}_xemu.prg" "C0C0" 21 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: range-based for over arrays (#809); both conventions
for rfmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r rfname rfflags <<< "$rfmode"
    echo "Testing test_range_for_xemu.c ($rfname)..."
    xemu_case "FAIL: test_range_for_xemu.c $rfname (compilation/linking failed)" "src/test-resources/test_range_for_xemu.c" "build/test/test_range_for_${rfname}_xemu.prg" "$rfflags" -- "test_range_for_$rfname" "build/test/test_range_for_${rfname}_xemu.prg" "C0C0" 18 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: struct constructors (#814); both conventions
for ctmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r ctname ctflags <<< "$ctmode"
    echo "Testing test_ctor_xemu.c ($ctname)..."
    xemu_case "FAIL: test_ctor_xemu.c $ctname (compilation/linking failed)" "src/test-resources/test_ctor_xemu.c" "build/test/test_ctor_${ctname}_xemu.prg" "$ctflags" -- "test_ctor_$ctname" "build/test/test_ctor_${ctname}_xemu.prg" "C0C0" 17 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: namespaces (#813); both conventions
for nsmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r nsname nsflags <<< "$nsmode"
    echo "Testing test_namespace_xemu.c ($nsname)..."
    xemu_case "FAIL: test_namespace_xemu.c $nsname (compilation/linking failed)" "src/test-resources/test_namespace_xemu.c" "build/test/test_namespace_${nsname}_xemu.prg" "$nsflags" -- "test_namespace_$nsname" "build/test/test_namespace_${nsname}_xemu.prg" "C0C0" 15 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: character encodings as types (#778); both conventions
for etmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r etname etflags <<< "$etmode"
    echo "Testing test_encoding_types_xemu.c ($etname)..."
    xemu_case "FAIL: test_encoding_types_xemu.c $etname (compilation/linking failed)" "src/test-resources/test_encoding_types_xemu.c" "build/test/test_encoding_types_${etname}_xemu.prg" "$etflags" -- "test_encoding_types_$etname" "build/test/test_encoding_types_${etname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: packed BCD integers (#771); both conventions
for bcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r bcname bcflags <<< "$bcmode"
    echo "Testing test_bcd_xemu.c ($bcname)..."
    xemu_case "FAIL: test_bcd_xemu.c $bcname (compilation/linking failed)" "src/test-resources/test_bcd_xemu.c" "build/test/test_bcd_${bcname}_xemu.prg" "$bcflags" -- "test_bcd_$bcname" "build/test/test_bcd_${bcname}_xemu.prg" "C0C0" 22 "01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# Test: dma_fill / dma_copy (the fill value goes in the list's source low byte)
echo "Testing test_dma_xemu.c (DMA fill and copy)..."
xemu_case "FAIL: test_dma_xemu.c (compilation/linking failed)" "src/test-resources/test_dma_xemu.c" "build/test/test_dma_xemu.prg" -- "test_dma" "build/test/test_dma_xemu.prg" "C0C0" 3 "01 01 AA"

# With signed_default an unsuffixed literal is a signed int: c ? 0 : -1 and
# c ? 0 : s are signed and sign-extended (#612); the default mode unchanged
for slmode in "zp|" "stack|-fno-zpcall" "sd|-fsigned-default"; do
    IFS='|' read -r slname slflags <<< "$slmode"
    echo "Testing test_signed_default_literal_xemu.c ($slname)..."
    xemu_case "FAIL: test_signed_default_literal_xemu.c $slname (compilation/linking failed)" "src/test-resources/test_signed_default_literal_xemu.c" "build/test/test_signed_default_literal_${slname}_xemu.prg" "$slflags" -- "test_signed_default_literal_$slname" "build/test/test_signed_default_literal_${slname}_xemu.prg" "C0C0" 14 "01 01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# An element of an array member of a global struct or union (g.s.arr[i]) at
# the global's offset, not a pointer computed on each pass (#658)
for ebmode in "zp|" "stack|-fno-zpcall" "O0|-O0"; do
    IFS='|' read -r ebname ebflags <<< "$ebmode"
    echo "Testing test_elem_base_xemu.c ($ebname)..."
    xemu_case "FAIL: test_elem_base_xemu.c $ebname (compilation/linking failed)" "src/test-resources/test_elem_base_xemu.c" "build/test/test_elem_base_${ebname}_xemu.prg" "$ebflags" "src/test-resources/test_elem_base_b.c" -- "test_elem_base_$ebname" "build/test/test_elem_base_${ebname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# A bit-field updated in place (++, --, compound, through a pointer; local
# and global) then read gives the new value: BFINS writes memory (#659)
for bumode in "zp|" "stack|-fno-zpcall" "O0|-O0"; do
    IFS='|' read -r buname buflags <<< "$bumode"
    echo "Testing test_bitfield_update_xemu.c ($buname)..."
    xemu_case "FAIL: test_bitfield_update_xemu.c $buname (compilation/linking failed)" "src/test-resources/test_bitfield_update_xemu.c" "build/test/test_bitfield_update_${buname}_xemu.prg" "$buflags" -- "test_bitfield_update_$buname" "build/test/test_bitfield_update_${buname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
done

# A member read again with nothing between that can change it is the value
# read before; what can change it makes it read again (#659)
for llmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nosac|-fno-staticalloc"; do
    IFS='|' read -r llname llflags <<< "$llmode"
    echo "Testing test_local_loads_xemu.c ($llname)..."
    xemu_case "FAIL: test_local_loads_xemu.c $llname (compilation/linking failed)" "src/test-resources/test_local_loads_xemu.c" "build/test/test_local_loads_${llname}_xemu.prg" "$llflags" "src/test-resources/test_local_loads_b.c" -- "test_local_loads_$llname" "build/test/test_local_loads_${llname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# A member of a local struct (an element of a local array, an address-taken
# local) at its fixed address in a static-allocation function; what others
# write through the address is what the direct read sees (#657)
for ldmode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nosac|-fno-staticalloc"; do
    IFS='|' read -r ldname ldflags <<< "$ldmode"
    echo "Testing test_local_direct_xemu.c ($ldname)..."
    xemu_case "FAIL: test_local_direct_xemu.c $ldname (compilation/linking failed)" "src/test-resources/test_local_direct_xemu.c" "build/test/test_local_direct_${ldname}_xemu.prg" "$ldflags" "src/test-resources/test_local_direct_b.c" -- "test_local_direct_$ldname" "build/test/test_local_direct_${ldname}_xemu.prg" "C0C0" 13 "01 01 01 01 01 01 01 01 01 01 01 01 AA"
done

# A nested function reading and writing its parent's char variables, whose
# vreg numbers are those of its own static link and temporaries (#660)
for numode in "zp|" "stack|-fno-zpcall" "O0|-O0"; do
    IFS='|' read -r nuname nuflags <<< "$numode"
    echo "Testing test_nested_uplevel_xemu.c ($nuname)..."
    xemu_case "FAIL: test_nested_uplevel_xemu.c $nuname (compilation/linking failed)" "src/test-resources/test_nested_uplevel_xemu.c" "build/test/test_nested_uplevel_${nuname}_xemu.prg" "$nuflags" -- "test_nested_uplevel_$nuname" "build/test/test_nested_uplevel_${nuname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# The address of a global's member as a value (&g.m, g.arr, &g.arr[k]
# passed on or assigned) is the constant g+offset; writes through it land
# in the member; beside a __zp struct, whose .zpsym range an extern's
# offset fell in and was taken for (#660)
for mamode in "zp|" "stack|-fno-zpcall" "O0|-O0" "nosac|-fno-staticalloc"; do
    IFS='|' read -r maname maflags <<< "$mamode"
    echo "Testing test_member_addr_xemu.c ($maname)..."
    xemu_case "FAIL: test_member_addr_xemu.c $maname (compilation/linking failed)" "src/test-resources/test_member_addr_xemu.c" "build/test/test_member_addr_${maname}_xemu.prg" "$maflags" "src/test-resources/test_member_addr_b.c" -- "test_member_addr_$maname" "build/test/test_member_addr_${maname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# for (;;) keeps its branch back; *p = *p + 1 adds to the loaded byte (#385)
for fe in "zp|" "stack|-fno-zpcall" "O0|-O0" "O0stack|-O0 -fno-zpcall"; do
    fename=${fe%%|*}; feflags=${fe#*|}
    xemu_case "FAIL: test_for_ever_xemu.c $fename (compilation/linking failed)" "src/test-resources/test_for_ever_xemu.c" "build/test/test_for_ever_${fename}_xemu.prg" "$feflags" -- "test_for_ever_$fename" "build/test/test_for_ever_${fename}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# a variable reached through a pointer keeps its frame slot: an array or an
# address-taken variable declared again in an inner scope, or by an inlined
# copy of the function's own body, lost it to the next one of its size (#664)
for ss in "zp|" "stack|-fno-zpcall" "O0|-O0" "nosac|-fno-staticalloc"; do
    IFS='|' read -r ssname ssflags <<< "$ss"
    echo "Testing test_shadow_slot_xemu.c ($ssname)..."
    xemu_case "FAIL: test_shadow_slot_xemu.c $ssname (compilation/linking failed)" "src/test-resources/test_shadow_slot_xemu.c" "build/test/test_shadow_slot_${ssname}_xemu.prg" "$ssflags" -- "test_shadow_slot_$ssname" "build/test/test_shadow_slot_${ssname}_xemu.prg" "C0C0" 6 "01 01 01 01 01 AA"
done

# a negative index: a signed char widened, the constant of tab[i + 5] added
# to Y when the index may be negative (#1173)
for si in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1"; do
    siname=${si%%|*}; siflags=${si#*|}
    xemu_case "FAIL: test_signed_index_xemu.c $siname (compilation/linking failed)" "src/test-resources/test_signed_index_xemu.c" "build/test/test_signed_index_${siname}_xemu.prg" "$siflags" -- "test_signed_index_$siname" "build/test/test_signed_index_${siname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# a cast to a struct or union pointer, indexed, steps by the pointee's size
# (it stepped by 2, #1328)
for cs in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1"; do
    csname=${cs%%|*}; csflags=${cs#*|}
    xemu_case "FAIL: test_cast_struct_index_xemu.c $csname (compilation/linking failed)" "src/test-resources/test_cast_struct_index_xemu.c" "build/test/test_cast_struct_index_${csname}_xemu.prg" "$csflags" -- "test_cast_struct_index_$csname" "build/test/test_cast_struct_index_${csname}_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
done

# __builtin_frame_address(0): the function's own frame on the stack, nested
# frames in order; outer levels 0 (#1332)
for fa in "zp|" "stack|-fno-zpcall" "O0|-O0" "O1|-O1"; do
    faname=${fa%%|*}; faflags=${fa#*|}
    xemu_case "FAIL: test_frame_address_xemu.c $faname (compilation/linking failed)" "src/test-resources/test_frame_address_xemu.c" "build/test/test_frame_address_${faname}_xemu.prg" "$faflags" -- "test_frame_address_$faname" "build/test/test_frame_address_${faname}_xemu.prg" "C0C0" 4 "01 01 01 AA"
done

# A ZP function's address reaches a __fastcall__ pointer as itself wherever it
# gets it (member, element, *pp, a pointer parameter, initializer lists, casts)
# and a plain pointer the s2z bridge, also inside a ZP routine's argument (#1341)
for fd in "zp|" "stack|-fno-zpcall" "stackO0|-fno-zpcall -O0" "stackO1|-fno-zpcall -O1"; do
    fdname=${fd%%|*}; fdflags=${fd#*|}
    xemu_case "FAIL: test_fastcall_dest_xemu.c $fdname (compilation/linking failed)" "src/test-resources/test_fastcall_dest_xemu.c" "build/test/test_fastcall_dest_${fdname}_xemu.prg" "$fdflags" -- "test_fastcall_dest_$fdname" "build/test/test_fastcall_dest_${fdname}_xemu.prg" "C0C0" 9 "01 01 01 01 01 01 01 01 AA"
done

# Operations at the width their known and demanded bits allow give the
# full-width results at the edges (carries, shift counts 0/15/16/31, signed
# values, masks; #1352's KnownBits pass)
for wn in "O2|-O2" "O0|-O0" "Os|-Os" "signed|-O2 -fsigned-default" "stack|-O2 -fno-zpcall"; do
    wnname=${wn%%|*}; wnflags=${wn#*|}
    xemu_case "FAIL: test_width_narrowing_xemu.c $wnname (compilation/linking failed)" "src/test-resources/test_width_narrowing_xemu.c" "build/test/test_width_narrowing_${wnname}_xemu.prg" "$wnflags" -- "test_width_narrowing_$wnname" "build/test/test_width_narrowing_${wnname}_xemu.prg" "C0C0" 10 "01 01 01 01 01 01 01 01 01 AA"
done

# Test: ca45 simulated instructions (assembled directly with ca45, no linker)
# Test: ca45 forgets register/base-page knowledge after Q, indexed/indirect and RMW instructions
echo "Testing test_ca45_tracking_xemu.s45 (ca45 machine-state tracking)..."
if ./bin/ca45 src/test-resources/test_ca45_tracking_xemu.s45 -o build/test/test_ca45_tracking_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_ca45_tracking" "build/test/test_ca45_tracking_xemu.prg" "C0C0" 6 "33 44 11 03 07 AA"
else
    echo "FAIL: test_ca45_tracking_xemu.s45 (assembly failed)"
    failed=$((failed + 1))
fi

echo "Testing test_ca45_simops_xemu.s45 (ca45 simulated instructions)..."
if ./bin/ca45 src/test-resources/test_ca45_simops_xemu.s45 -o build/test/test_ca45_simops_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_ca45_simops" "build/test/test_ca45_simops_xemu.prg" "C0C0" 39 \
        "04 00 FE FF 2C 01 FB FF 05 00 00 12 FB FF 06 FF 12 34 12 42 00 99 35 12 32 01 34 56 CD AB 5A 5A 77 66 05 5C 03 01 AA"
else
    echo "FAIL: test_ca45_simops_xemu.s45 (assembly failed)"
    failed=$((failed + 1))
fi

echo "Testing test_ca45_redundant_load_xemu.s45 (a reload kept for its flags, Issue #282)..."
if ./bin/ca45 src/test-resources/test_ca45_redundant_load_xemu.s45 -o build/test/test_ca45_redundant_load_xemu.prg >/dev/null 2>&1; then
    run_xemu_test "test_ca45_redundant_load" "build/test/test_ca45_redundant_load_xemu.prg" "C0C0" 5 "01 01 01 01 AA"
else
    echo "FAIL: test_ca45_redundant_load_xemu.s45 (assembly failed)"
    failed=$((failed + 1))
fi

echo "Testing test_ca45_seqextract_xemu.s45 (ca45 SeqExtract, .var by position, *+N targets)..."
T=src/test-resources/test_ca45_seqextract_xemu.s45
if ./bin/ca45 -PNoSeqExtract $T -o build/test/test_ca45_seqextract0_xemu.prg >/dev/null 2>&1 &&
   ./bin/ca45 $T -o build/test/test_ca45_seqextract_xemu.prg >/dev/null 2>&1; then
    if [ "$(stat -c %s build/test/test_ca45_seqextract_xemu.prg)" -lt "$(stat -c %s build/test/test_ca45_seqextract0_xemu.prg)" ]; then
        run_xemu_test "test_ca45_seqextract0" "build/test/test_ca45_seqextract0_xemu.prg" "C0C0" 8 "11 03 06 22 AA 02 01 01"
        run_xemu_test "test_ca45_seqextract" "build/test/test_ca45_seqextract_xemu.prg" "C0C0" 8 "11 03 06 22 AA 02 01 01"
    else
        echo "FAIL: test_ca45_seqextract_xemu.s45 (SeqExtract extracted nothing)"
        failed=$((failed + 1))
    fi
else
    echo "FAIL: test_ca45_seqextract_xemu.s45 (assembly failed)"
    failed=$((failed + 1))
fi

# Test: calls to the library's ZP assembly routines without a declaration
# (__builtin_alloca/setjmp/longjmp/abs/labs, implicit alloca/strlen) use the
# ZP convention in a stack-convention unit too: the stack build links with
# ln45 --no-thunks (each stack-mode GTE alloca/setjmp test needed a thunk)
for lcmode in "zp|" "stack|-fno-zpcall"; do
    IFS='|' read -r lcname lcflags <<< "$lcmode"
    echo "Testing test_libcall_conv_xemu.c ($lcname)..."
    compile_link_test "src/test-resources/test_libcall_conv_xemu.c" "build/test/test_libcall_conv_${lcname}_xemu.prg" \
        "$lcflags -fimplicit-function-declaration"
    if [ $? -eq 0 ]; then
        run_xemu_test "test_libcall_conv_$lcname" "build/test/test_libcall_conv_${lcname}_xemu.prg" "C0C0" 8 "01 01 01 01 01 01 01 AA"
    else
        echo "FAIL: test_libcall_conv_xemu.c $lcname (compilation/linking failed)"
        failed=$((failed + 1))
    fi
done
if $LD --no-thunks -basic -o build/test/test_libcall_conv_nothunks.prg $CRT0 build/test/test_libcall_conv_stack_xemu.o45 $STDLIB_STACK \
       > build/test/test_libcall_conv_nothunks.log 2>&1; then
    echo "SUCCESS: test_libcall_conv_nothunks"
    passed=$((passed + 1))
else
    echo "FAIL: test_libcall_conv_nothunks (ln45 --no-thunks):"
    grep -i "mismatch\|error" build/test/test_libcall_conv_nothunks.log | head -3
    failed=$((failed + 1))
fi

# Test: c45_stack.lib needs no calling-convention thunks: stack-convention
# programs using stdio, file I/O, strings, struct copies and wide integers
# link with ln45 --no-thunks (the library's asm functions are __fastcall__)
for nt in test_printf_float_xemu test_fileio_xemu test_long_strings_xemu test_int64_xemu test_builtins_xemu; do
    [ -f "src/test-resources/$nt.c" ] || continue
    echo "Testing ln45 --no-thunks with $nt.c (stack)..."
    if $CC -c -fno-zpcall "src/test-resources/$nt.c" -o "build/test/${nt}_nothunks.o45" >/dev/null 2>&1 &&
       $LD --no-thunks -basic -o "build/test/${nt}_nothunks.prg" $CRT0 "build/test/${nt}_nothunks.o45" $STDLIB_STACK \
           > "build/test/${nt}_nothunks.log" 2>&1; then
        echo "SUCCESS: ${nt}_nothunks"
        passed=$((passed + 1))
    else
        echo "FAIL: ${nt}_nothunks (ln45 --no-thunks):"
        grep -i "mismatch\|error" "build/test/${nt}_nothunks.log" | head -3
        failed=$((failed + 1))
    fi
done

xemu_drain
rm -rf "$XJ_DIR"

# dbg45's tests (started at the beginning)
wait "$DBG_PID" 2>/dev/null
for dbname in zp stack; do
    echo "Testing dbg45 ($dbname)..."
    cat "$DBG_DIR/$dbname.log"
    case "$(cat "$DBG_DIR/$dbname.rc" 2>/dev/null)" in
        0) echo "SUCCESS: dbg45 ($dbname)"; passed=$((passed + 1)) ;;
        2) ;;   # (SKIP printed)
        *) echo "FAIL: dbg45 ($dbname)"; failed=$((failed + 1)) ;;
    esac
done

if [ "${SPLIT:-0}" = 1 ]; then
    echo ""
    echo "SPLIT=1: $(grep -c '^SPLIT' "$SPLIT_LOG") programs built from one file per function," \
         "$(grep -c '^WHOLE' "$SPLIT_LOG") as one file ($SPLIT_LOG):"
    grep '^WHOLE' "$SPLIT_LOG" | sed 's/^WHOLE [^:]*: [^:]*: //; s/^WHOLE [^:]*: //' | sed 's/[0-9][0-9]*/N/g' | cut -c1-70 |
        sort | uniq -c | sort -rn | head -12
fi

echo ""
echo "======================================================"
echo "Xemu Test Results: $passed passed, $failed failed"
echo "======================================================"

if [ $failed -gt 0 ]; then
    exit 1
else
    exit 0
fi
