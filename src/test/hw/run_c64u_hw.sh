#!/bin/bash
# run_c64u_hw.sh — the C64 cases on a real C64 Ultimate (#1423): test_c64.sh's
# cases (test_xemu.sh's that a C64 can run, and src/test/c64_cases.txt's),
# checked as test_c64.sh checks them on mmemu
#
#   src/test/hw/run_c64u_hw.sh [run_c64_cases.py options: --only NAME,... --verbose ...]
#
# Each case is compiled as test_c64.sh compiles it (cc45 --target=c64, no
# ~/.config/m65 options), then through deploy45 u64:
#   1. loaded, not run (the Ultimate resets the C64 first)
#   2. $A55A written at the exit status ($03FC: the KERNAL's reset clears
#      page 3), RUN typed through the keyboard buffer
#   3. waited for: crt0_c64's $FFFF at its start, then its exit status
#      (C64U_CASE_TIMEOUT seconds, default 300)
#   4. the results read and compared as test_c64.sh does
# One case at a time. A case whose machine column sets mmemu up (an REU,
# SIDs) is skipped: on the device those are its menu settings. The menu's
# other settings (turbo, REU, cartridge) change results too: run it with the
# Ultimate as a stock C64 (turbo off, no REU), as its firmware starts.
#
# A local hardware gate, not CI: one device. Reading the results halts the
# CPU for a moment (the Ultimate's DMA), which a case that times raster lines
# or CIA timers can notice.
#
# Environment: U64_HOST (the Ultimate's address), U64_PASSWORD (its network
# password), C64U_CASE_TIMEOUT.
set -u
cd "$(dirname "$0")/../../.." || exit 1
[ -n "${U64_HOST:-}" ] || { echo "run_c64u_hw.sh: set U64_HOST (and U64_PASSWORD)"; exit 2; }
make -s -C lib c64 >/dev/null || { echo "FAIL: the C64 libraries (lib/build/c64) did not build"; exit 1; }
mkdir -p build/hw/c64u
L=build/hw/c64u/cases.txt
XEMU_CASE_LIST=$L bash src/test/test_xemu.sh >/dev/null 2>&1
[ -s "$L" ] || { echo "FAIL: test_xemu.sh listed no cases"; exit 1; }
./bin/deploy45 u64 -i "$U64_HOST" --info >/dev/null || { echo "FAIL: no C64 Ultimate at $U64_HOST"; exit 1; }
python3 src/test/run_c64_cases.py "$L" --c64u "$U64_HOST" --out build/hw/c64u \
    --known-failures src/test/c64_known_failures.txt --extra src/test/c64_cases.txt "$@" \
    | tee build/hw/c64u/results.txt
exit "${PIPESTATUS[0]}"
