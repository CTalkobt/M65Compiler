#!/bin/bash
# test_c64.sh — the xemu suite's programs (test_xemu.sh's cases, listed with
# XEMU_CASE_LIST) built with cc45 --target=c64 and run on mmemu's C64
# (src/test/run_c64_cases.py). A case in src/test/c64_known_failures.txt may
# fail (each with its reason): the step fails on any other failure, and says
# which known ones now pass. src/test/c64_cases.txt adds the C64's own
# cases (its libraries' hardware). Skipped when mmemu-cli is not installed.
cd "$(dirname "$0")/../.." || exit 1
if ! command -v mmemu-cli >/dev/null 2>&1 && [ ! -x "$HOME/.local/bin/mmemu-cli" ]; then
    echo "SKIP: the C64 cases (mmemu-cli not installed)"
    exit 0
fi
make -s -C lib c64 >/dev/null || { echo "FAIL: the C64 libraries (lib/build/c64) did not build"; exit 1; }
mkdir -p build/test/c64
L=build/test/c64/cases.txt
XEMU_CASE_LIST=$L bash src/test/test_xemu.sh >/dev/null 2>&1
[ -s "$L" ] || { echo "FAIL: test_xemu.sh listed no cases"; exit 1; }
# the stable undocumented instructions on mmemu's C64, against undoc6502.py's model (#1334)
if python3 -I src/test/undoc6502.py --mmemu "$(command -v mmemu-cli || echo "$HOME/.local/bin/mmemu-cli")" > build/test/c64/undoc.log 2>&1; then
    echo "PASS: the 6502's undocumented instructions ($(tail -1 build/test/c64/undoc.log))"
else
    echo "FAIL: the 6502's undocumented instructions (build/test/c64/undoc.log)"; exit 1
fi
exec python3 src/test/run_c64_cases.py "$L" --jobs "$(nproc 2>/dev/null || echo 4)" \
    --known-failures src/test/c64_known_failures.txt --extra src/test/c64_cases.txt
