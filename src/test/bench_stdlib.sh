#!/bin/bash
# bench_stdlib.sh — the library's critical-path functions timed in xemu
# (make bench-stdlib, #982)
#
# Builds src/test-resources/bench_stdlib_critical.c (each benchmark timed with
# clock_us()), runs it in xemu-xmega65 and prints each one's time per call
# from the memory dump: its check at $C0C0 + i, the $AA sentinel at $C0CC,
# its microseconds at $C0D0 + 4i. Exit status 1 when a check failed or the
# program did not finish; 0 without xemu (nothing run). The times are
# xemu's; a MEGA65's come from running the program there.
cd "$(dirname "$0")/../.." || exit 1

CC="bin/cc45 -O2"
SRC=src/test-resources/bench_stdlib_critical.c
BUILD=build/bench
XEMU=${XEMU:-xemu-xmega65}
mkdir -p $BUILD

# name, iterations (calls timed): as the program's benchmarks
NAMES=("malloc + free (32 bytes)" "memcpy (256 bytes)" "memset (512 bytes)" "strlen (5 chars)"
       "strlen (123 chars)" "strcmp (equal, 9 chars)" "strcmp (differ at 1st)" "qsort (8 ints)"
       "qsort (32 ints, reversed)" "bsearch (64 ints, found)" "bsearch (64 ints, missing)" "rand")
CALLS=(1000 100 50 1000 100 1000 1000 100 10 1000 1000 10000)

echo "==================================================================="
echo "  Library benchmarks (xemu)"
echo "==================================================================="
$CC $SRC -o $BUILD/bench_stdlib.prg || { echo "FAIL: $SRC does not build"; exit 1; }
if ! command -v $XEMU &>/dev/null; then
    echo "($XEMU not found: not run)"
    exit 0
fi

rm -f $BUILD/bench_stdlib.mem
timeout 60 $XEMU -headless -besure -sleepless -prgmode 65 -prgexit \
    -dumpmem $BUILD/bench_stdlib.mem -prg $BUILD/bench_stdlib.prg >/dev/null 2>&1
if [ ! -s $BUILD/bench_stdlib.mem ]; then
    echo "FAIL: no memory dump (xemu did not finish)"
    exit 1
fi
byte() { od -An -tu1 -j "$1" -N 1 $BUILD/bench_stdlib.mem | tr -d ' '; }
long() { od -An -tu4 --endian=little -j "$1" -N 4 $BUILD/bench_stdlib.mem | tr -d ' '; }

status=$(( $(byte $((0xFD))) + 256 * $(byte $((0xFE))) ))
fail=0
if [ "$(byte $((0xC0CC)))" != 170 ] || [ $status != 0 ]; then
    echo "FAIL: the program did not finish (exit status $status)"
    exit 1
fi
printf "\n  %-28s %8s %12s %12s\n" "Benchmark" "calls" "total (us)" "per call (us)"
for i in "${!NAMES[@]}"; do
    us=$(long $((0xC0D0 + 4 * i)))
    ok=$(byte $((0xC0C0 + i)))
    mark=""
    [ "$ok" = 1 ] || { mark="  FAIL (wrong results)"; fail=1; }
    per=$(awk -v t="$us" -v n="${CALLS[$i]}" 'BEGIN { printf "%.1f", t / n }')
    printf "  %-28s %8d %12d %12s%s\n" "${NAMES[$i]}" "${CALLS[$i]}" "$us" "$per" "$mark"
done
echo ""
exit $fail
