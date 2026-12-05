#!/bin/bash
# run_xemu_hw.sh — test_xemu.sh's runtime tests on a real MEGA65 (#782),
# checked as test_xemu.sh checks them in xemu
#
#   src/test/hw/run_xemu_hw.sh [NAME_REGEX]
#
# The tests: test_xemu.sh's self-contained xemu_case lines (those without
# shell variables), whose names match NAME_REGEX (all without one). Each is
# compiled and linked as test_xemu.sh does it, with one object more:
# src/test/hw/xemu_hw/hw_save.s45 (assembled with the test's results address
# and length), crt0's ___exit_hook, which at the test's exit saves the
# exit status, $BFF0-$BFFF and the results at $1C7E (etherload's receiver
# overwrites part of the RAM under $C000 where the results are). Then, one
# test at a time:
#   1. etherload -5 -r: the MEGA65 reset, the test run (as xemu boots it)
#   2. HW_WAIT seconds (5) for it to end
#   3. etherload -r fetch_hw.prg (no reset): it sends what was saved to the
#      PC (UDP 4590) and clears the mark
#   4. the bytes checked as test_xemu.sh's xemu_check checks xemu's dump:
#      the results, the exit status (a test that never got to its exit:
#      "never returned to READY."), and $BFF0-$BFFF for a status of 0
# A case that gives xemu more arguments (a disk in drive 8, keys typed) is
# skipped (SKIP). Each result is printed and kept in build/hw/xemu_hw/results.txt;
# the exit status is 1 when one failed.
#
# Environment: PC_IP (else the address of the route out), HW_WAIT, ETHERLOAD
# (~/.local/bin/etherload), XEMU_TIMEOUT_OK (as test_xemu.sh's).
set -u
cd "$(dirname "$0")/../../.."
FILTER="${1:-.}"
ETHERLOAD=${ETHERLOAD:-$HOME/.local/bin/etherload}
HW_WAIT=${HW_WAIT:-5}
OUT=build/hw/xemu_hw
mkdir -p "$OUT"
RESULTS="$OUT/results.txt"
: > "$RESULTS"

CC="./bin/cc45 -O2"
AS="./bin/ca45"
LD="./bin/ln45"
CRT0="lib/build/crt0.o45"
STDLIB="lib/build/c45.lib"
STDLIB_STACK="lib/build/c45_stack.lib"
HWDIR=src/test/hw/xemu_hw

PC_IP=${PC_IP:-$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')}
[ -n "$PC_IP" ] || { echo "no PC address: set PC_IP"; exit 2; }
$CC "-DPC_IP=\"$PC_IP\"" "$HWDIR/fetch_hw.c" -o "$OUT/fetch.prg" > "$OUT/fetch.log" 2>&1 ||
    { echo "fetch_hw.c did not build"; cat "$OUT/fetch.log"; exit 2; }

passed=0
failed=0
skipped=0
report() {   # report PASS|FAIL|SKIP name text
    echo "$1: $2${3:+ ($3)}" | tee -a "$RESULTS"
    case "$1" in PASS) passed=$((passed + 1)) ;; FAIL) failed=$((failed + 1)) ;; *) skipped=$((skipped + 1)) ;; esac
}

# compile_link_test's (test_xemu.sh), with hw_save.o45 linked in too
hw_build() {   # hw_build src prg flags extra hwsave_o45
    local src="$1" prg="$2" flags="${3:-}" extra="${4:-}" hs="$5"
    local o="${prg%.prg}.o45" extra_o="" s b eo
    $CC -c $flags "$src" -o "$o" 2>/dev/null || return 1
    for s in $extra; do
        b=$(basename "$s"); b="${b%.s45}"; b="${b%.c}"
        eo="${prg%.prg}_$b.o45"
        if [[ "$s" == *.c ]]; then $CC -c $flags "$s" -o "$eo" 2>/dev/null || return 1
        else $AS -c "$s" -o "$eo" > /dev/null 2>&1 || return 1; fi
        extra_o="$extra_o $eo"
    done
    if [[ "$flags" == *"-fno-zpcall"* ]]; then
        $LD -basic -o "$prg" $CRT0 "$o" $extra_o "$hs" $STDLIB_STACK > /dev/null 2>&1
    else
        $LD -basic -o "$prg" $CRT0 "$o" $extra_o "$hs" $STDLIB > /dev/null 2>&1
    fi
}

# xemu_case's arguments (test_xemu.sh): "message" <compile args> -- name prg addr bytes expected [xemu args]
xemu_case() {
    shift
    local cargs=() rargs=()
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do cargs+=("$1"); shift; done
    shift
    rargs=("$@")
    local name="${rargs[0]}" addr="${rargs[2]}" n="${rargs[3]}" expected="${rargs[4]}"
    [[ "$name" =~ $FILTER ]] || return 0
    if [ ${#rargs[@]} -gt 5 ]; then report SKIP "$name" "xemu arguments: ${rargs[*]:5}"; return 0; fi
    if [ "$n" -gt 256 ]; then report SKIP "$name" "$n bytes"; return 0; fi
    local d="$OUT/$name"
    mkdir -p "$d"
    $AS -c "-DADDR=\$$addr" "-DLEN=$n" "$HWDIR/hw_save.s45" -o "$d/hw_save.o45" > "$d/hw_save.log" 2>&1 ||
        { report FAIL "$name" "hw_save.s45 did not assemble"; return 0; }
    hw_build "${cargs[0]}" "$d/prog.prg" "${cargs[2]:-}" "${cargs[3]:-}" "$d/hw_save.o45" ||
        { report FAIL "$name" "compilation/linking failed"; return 0; }
    local t0=$SECONDS
    "$ETHERLOAD" --quiet -5 -r "$d/prog.prg" || { report FAIL "$name" "etherload failed"; return 0; }
    sleep "$HW_WAIT"
    rm -f "$d/saved.bin"
    python3 -I "$HWDIR/recv.py" "$d/saved.bin" 25 > "$d/recv.log" 2>&1 &
    local rp=$!
    sleep 0.5
    "$ETHERLOAD" --quiet -r "$OUT/fetch.prg" || { kill $rp 2>/dev/null; report FAIL "$name" "etherload of fetch_hw.prg failed"; return 0; }
    wait $rp
    if [ ! -s "$d/saved.bin" ]; then report FAIL "$name" "nothing came back from fetch_hw.prg"; return 0; fi
    # (as xemu_check: the results; a status of 0 with $BFF0-$BFFF clear is a program that never ran)
    local verdict
    verdict=$(python3 -I - "$d/saved.bin" "$addr" "$n" "$expected" "$name" "${XEMU_TIMEOUT_OK:-}" <<'EOF'
import sys
d = open(sys.argv[1], "rb").read()
addr, n, expected, name, tok = int(sys.argv[2], 16), int(sys.argv[3]), sys.argv[4].upper().split(), sys.argv[5], sys.argv[6].split()
if d[0:2] != b"SV":
    print("FAIL" if name not in tok else "PASS", "timed out: never returned to READY." if name not in tok else "")
    sys.exit()
status, stack, res = d[2:4], d[4:20], d[20:20 + n]
mem = bytearray(65536)
mem[0xFD:0xFF] = status
mem[0xBFF0:0xC000] = stack
if addr not in (0xFD, 0xFE):
    mem[addr:addr + n] = res
actual = ["%02X" % b for b in mem[addr:addr + n]]
if expected == ["00", "00"] and addr == 0xFD and not any(stack):
    print("FAIL exit status 0 but the program never ran: $BFF0-$BFFF clear")
elif actual == expected:
    print("PASS")
else:
    print("FAIL expected [%s], got [%s]" % (" ".join(expected), " ".join(actual)))
EOF
)
    report "${verdict%% *}" "$name" "$( [ "${verdict#* }" != "$verdict" ] && echo "${verdict#* }")$( [ "${verdict%% *}" = PASS ] && echo "$((SECONDS - t0)) s")"
}

mapfile -t cases < <(grep -E '^xemu_case "' src/test/test_xemu.sh | grep -v '\$')
for line in "${cases[@]}"; do eval "$line"; done
echo "Hardware: $passed passed, $failed failed, $skipped skipped (results: $RESULTS)"
[ $failed -eq 0 ]
