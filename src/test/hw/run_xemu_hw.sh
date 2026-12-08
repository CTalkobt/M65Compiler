#!/bin/bash
# run_xemu_hw.sh — test_xemu.sh's runtime tests on a real MEGA65 (#782),
# checked as test_xemu.sh checks them in xemu
#
#   src/test/hw/run_xemu_hw.sh [NAME_REGEX]
#
# The tests: test_xemu.sh's, from its list mode (XEMU_CASE_LIST: every
# xemu_case as the script expands it, loops included, and each run_xemu_test
# whose program compile_link_test built), whose names match NAME_REGEX (all
# without one); a run_xemu_test of a program the script builds its own way is
# skipped (SKIP). Each is compiled and linked as test_xemu.sh does it, with one object more:
# src/test/hw/xemu_hw/hw_save.s45 (assembled with the test's results
# address and length, its number and hdr.py's headers), crt0's ___exit_hook,
# which at the test's exit sends the PC the exit status, $BFF0-$BFFF / $CFF0-$CFFF and the
# results as one UDP datagram (port 4590), straight through the Ethernet
# controller. Then, one test at a time:
#   1. etherload -5 -r: the MEGA65 reset, the test run (as xemu boots it);
#      tried up to 3 times, each given ETHERLOAD_TIMEOUT seconds (30)
#   2. the datagram waited for, up to HW_TIMEOUT seconds (60); the next test
#      as soon as it comes; none: "timed out" (a hang, a crash, or a test
#      that turned the Ethernet controller off)
#   3. the bytes checked as test_xemu.sh's xemu_check checks xemu's dump:
#      the results, and $BFF0-$BFFF and $CFF0-$CFFF for a status of 0
# A case that gives xemu more arguments (a disk in drive 8, keys typed) is
# skipped (SKIP). Each result is printed and kept in build/hw/xemu_hw/results.txt;
# the exit status is 1 when one failed.
#
# Environment: PC_IP (else the address of the route out), PC_MAC (else that
# interface's), HW_SRC_IP (the datagram's source: the PC's network, host
# .253), HW_TIMEOUT, ETHERLOAD_TIMEOUT, ETHERLOAD (~/.local/bin/etherload), XEMU_TIMEOUT_OK
# (as test_xemu.sh's).
set -u
cd "$(dirname "$0")/../../.."
FILTER="${1:-.}"
ETHERLOAD=${ETHERLOAD:-$HOME/.local/bin/etherload}
HW_TIMEOUT=${HW_TIMEOUT:-60}
ETHERLOAD_TIMEOUT=${ETHERLOAD_TIMEOUT:-30}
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

route=$(ip -4 route get 1.1.1.1 2>/dev/null)
PC_IP=${PC_IP:-$(sed -n 's/.* src \([0-9.]*\).*/\1/p' <<< "$route")}
dev=$(sed -n 's/.* dev \([^ ]*\).*/\1/p' <<< "$route")
PC_MAC=${PC_MAC:-$(cat "/sys/class/net/$dev/address" 2>/dev/null)}
HW_SRC_IP=${HW_SRC_IP:-${PC_IP%.*}.253}
[ -n "$PC_IP" ] && [ -n "$PC_MAC" ] || { echo "no PC address or MAC: set PC_IP, PC_MAC"; exit 2; }
echo "PC $PC_IP ($PC_MAC); the datagrams from $HW_SRC_IP"

passed=0
failed=0
skipped=0
seq=0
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
    hw_run "${rargs[0]}" "${rargs[2]}" "${rargs[3]}" "${rargs[4]}" "${rargs[*]:5}" \
           "${cargs[0]}" "${cargs[2]:-}" "${cargs[3]:-}"
}

# one test on the MEGA65: hw_run name addr bytes expected "xemu args" src flags extra
hw_run() {
    local name="$1" addr="$2" n="$3" expected="$4" xargs="$5" src="$6" flags="$7" extra="$8"
    [[ "$name" =~ $FILTER ]] || return 0
    if [ -n "$xargs" ]; then report SKIP "$name" "xemu arguments: $xargs"; return 0; fi
    if [ "$n" -gt 256 ]; then report SKIP "$name" "$n bytes"; return 0; fi
    local d="$OUT/$name"
    mkdir -p "$d"
    seq=$(( (seq + 1) & 0xFFFF ))
    python3 -I "$HWDIR/hdr.py" "$d/hdr.inc" "$PC_MAC" "$PC_IP" "$HW_SRC_IP" $((38 + n)) ||
        { report FAIL "$name" "hdr.py failed"; return 0; }
    $AS -c -I"$d" "-DADDR=\$$addr" "-DLEN=$n" "-DSEQ=$seq" "$HWDIR/hw_save.s45" -o "$d/hw_save.o45" > "$d/hw_save.log" 2>&1 ||
        { report FAIL "$name" "hw_save.s45 did not assemble"; return 0; }
    hw_build "$src" "$d/prog.prg" "$flags" "$extra" "$d/hw_save.o45" ||
        { report FAIL "$name" "compilation/linking failed"; return 0; }
    local t0=$SECONDS try rp
    rm -f "$d/saved.bin"
    # (the receiver kept past etherload's tries; the test's HW_TIMEOUT counted from the load, below)
    python3 -I "$HWDIR/recv.py" "$d/saved.bin" "$seq" $((HW_TIMEOUT + 3 * (ETHERLOAD_TIMEOUT + 2))) > "$d/recv.log" 2>&1 &
    rp=$!
    for _ in $(seq 20); do grep -q ready "$d/recv.log" 2>/dev/null && break; sleep 0.1; done
    local sent=0
    for try in 1 2 3; do
        if timeout "$ETHERLOAD_TIMEOUT" "$ETHERLOAD" --quiet -5 -r "$d/prog.prg"; then sent=1; break; fi
        sleep 2
    done
    if [ $sent = 0 ]; then
        kill $rp 2>/dev/null; wait $rp 2>/dev/null
        report FAIL "$name" "etherload failed 3 times"
        return 0
    fi
    local end=$((SECONDS + HW_TIMEOUT))
    while kill -0 $rp 2>/dev/null && [ $SECONDS -lt $end ]; do sleep 0.2; done
    kill $rp 2>/dev/null
    wait $rp 2>/dev/null
    if [ ! -s "$d/saved.bin" ]; then
        if [[ " ${XEMU_TIMEOUT_OK:-} " == *" $name "* ]]; then report PASS "$name" "no datagram: allowed"; else
            report FAIL "$name" "timed out: no result in $HW_TIMEOUT s"; fi
        return 0
    fi
    # (as xemu_check: the results; a status of 0 with $BFF0-$BFFF and $CFF0-$CFFF clear is a program that never ran)
    local verdict
    verdict=$(python3 -I - "$d/saved.bin" "$addr" "$n" "$expected" "$name" "${XEMU_TIMEOUT_OK:-}" <<'EOF'
import sys
d = open(sys.argv[1], "rb").read()
addr, n, expected, name, tok = int(sys.argv[2], 16), int(sys.argv[3]), sys.argv[4].upper().split(), sys.argv[5], sys.argv[6].split()
if d[0:2] != b"SV":
    print("FAIL" if name not in tok else "PASS", "timed out: never returned to READY." if name not in tok else "")
    sys.exit()
status, stack, res = d[2:4], d[4:36], d[36:36 + n]
mem = bytearray(65536)
mem[0xFD:0xFF] = status
mem[0xBFF0:0xC000] = stack[:16]
mem[0xCFF0:0xD000] = stack[16:]
if addr not in (0xFD, 0xFE):
    mem[addr:addr + n] = res
actual = ["%02X" % b for b in mem[addr:addr + n]]
if expected == ["00", "00"] and addr == 0xFD and not any(stack):
    print("FAIL exit status 0 but the program never ran: $BFF0-$BFFF and $CFF0-$CFFF clear")
elif actual == expected:
    print("PASS")
else:
    print("FAIL expected [%s], got [%s]" % (" ".join(expected), " ".join(actual)))
EOF
)
    report "${verdict%% *}" "$name" "$( [ "${verdict#* }" != "$verdict" ] && echo "${verdict#* }")$( [ "${verdict%% *}" = PASS ] && echo "$((SECONDS - t0)) s")"
}

# The cases: test_xemu.sh in its list mode (XEMU_CASE_LIST: each xemu_case's,
# compile_link_test's and run_xemu_test's arguments, expanded, none run; it
# builds what the cases need, about 2 minutes). HW_REUSE_LIST=1: the last list.
LIST="$OUT/cases.lst"
if [ "${HW_REUSE_LIST:-0}" != 1 ] || [ ! -s "$LIST" ]; then
    echo "Listing test_xemu.sh's cases..."
    XEMU_CASE_LIST="$PWD/$LIST" bash src/test/test_xemu.sh > "$OUT/list.log" 2>&1
fi
declare -A csrc cflags cextra    # a program's compile_link_test arguments, by its path
mapfile -t lines < "$LIST"
for line in "${lines[@]}"; do
    IFS=$'\x1f' read -r -a f <<< "$line"
    case "${f[0]}" in
        X) xemu_case "${f[@]:1}" ;;
        C) csrc["${f[2]}"]="${f[1]}"; cflags["${f[2]}"]="${f[3]:-}"; cextra["${f[2]}"]="${f[4]:-}" ;;
        R) # run_xemu_test name prg addr bytes expected [xemu args]: its program's build, if listed
            if [ -n "${csrc[${f[2]}]:-}" ]; then
                hw_run "${f[1]}" "${f[3]}" "${f[4]}" "${f[5]}" "${f[*]:6}" \
                       "${csrc[${f[2]}]}" "${cflags[${f[2]}]}" "${cextra[${f[2]}]}"
            elif [[ "${f[1]}" =~ $FILTER ]]; then
                report SKIP "${f[1]}" "a program test_xemu.sh builds its own way"
            fi ;;
    esac
done
echo "Hardware: $passed passed, $failed failed, $skipped skipped (results: $RESULTS)"
[ $failed -eq 0 ]
