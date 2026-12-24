#!/bin/bash
# test_licence.sh — the runtime library exception (#1213): COPYING.RUNTIME is
# there, and every source of the library (lib/: the C and assembly sources and
# the headers, what is linked into the programs the suite builds) says in its
# first line that it is under it. A new library file starts with
#   /* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
# (; for .s45).
cd "$(dirname "$0")/../.." || exit 1
passed=0; failed=0
pass() { passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

ID='SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception'
for f in LICENSE COPYING.RUNTIME; do
    [ -s "$f" ] && pass || fail "$f is missing"
done
grep -qF "$ID" COPYING.RUNTIME && pass || fail "COPYING.RUNTIME does not give the SPDX line it covers"

n=0; missing=""
while IFS= read -r f; do
    n=$((n + 1))
    case $f in
        *.s45) want="; $ID" ;;
        *)     want="/* $ID */" ;;
    esac
    [ "$(head -1 "$f")" = "$want" ] || missing="$missing $f"
done < <(git ls-files 'lib/*.c' 'lib/*.h' 'lib/*.s45')
if [ -z "$missing" ]; then
    pass; echo "  $n library sources carry the runtime library exception's SPDX line"
else
    fail "no SPDX line for the runtime library exception in the first line of:$(echo $missing | tr ' ' '\n' | head -10 | sed 's/^/ /' | tr '\n' ' ')"
fi
[ "$n" -gt 400 ] && pass || fail "only $n library sources found (git ls-files)"

echo "Licence tests: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
