#!/bin/bash
# test_dbg45_u64.sh — dbg45 on a C64 Ultimate (#1308): the REST API by
# src/test/u64_mock.py (mmemu's c64u machine behind it), a C64 program built
# with cc45 --target=c64 -g (dbg45's monitor, lib/c64/dbgmon.s45, linked in):
# breakpoints by line and function, start, next, step, finish, continue, the
# call stack, variables, a pause of a program that runs on, the exit.
#
#   test_dbg45_u64.sh [-fno-zpcall] [--refuse-uploads]
#
# --refuse-uploads: the mock refuses every POST body, as a C64 Ultimate
# (firmware 3.14) does after many uploads: the program then goes in by DMA
# and every write (the breakpoints) as PUT machine:writemem with the bytes
# in the URL (U64Http.hpp's fallback).
#
# Needs mmemu-cli ($MMEMU, else on the PATH or ~/.local/bin); without it it
# prints SKIP and exits 0 (make test goes on).
cd "$(dirname "$0")/../.." || exit 1
flags=""
refuse=""
for a in "$@"; do
    case "$a" in
        --refuse-uploads) refuse="--refuse-uploads" ;;
        *) flags="$a" ;;
    esac
done
name=${flags:+stack}
name=${name:-zp}${refuse:+_refused}
T=build/test/dbg45_u64_$name
mkdir -p $T
passed=0
failed=0
pass() { passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }
MMEMU=${MMEMU:-$(command -v mmemu-cli || ls ~/.local/bin/mmemu-cli 2>/dev/null)}
if [ -z "$MMEMU" ]; then echo "SKIP: dbg45 --u64 (no mmemu-cli for the mock Ultimate)"; exit 0; fi

python3 src/test/u64_mock.py --mmemu "$MMEMU" --password lamb $refuse > $T/mock.log 2>&1 &
mock=$!
trap 'kill $mock 2>/dev/null; wait $mock 2>/dev/null' EXIT
for i in $(seq 100); do grep -q 'listening on' $T/mock.log && break; sleep 0.1; done
port=$(sed -n 's/^listening on //p' $T/mock.log)
[ -n "$port" ] || { echo "  FAIL: the mock Ultimate did not start: $(cat $T/mock.log)"; exit 1; }
U64="--u64 127.0.0.1:$port --u64-password lamb"

cp src/test-resources/test_debug_file_xemu.c $T/t.c
(cd $T && ../../../bin/cc45 --target=c64 -O2 $flags -g t.c -o t.prg >/dev/null 2>&1) || { echo "  FAIL: cc45 --target=c64 -g"; exit 1; }
# the monitor is in, and only with -g
./bin/nm45 $T/t.prg 2>/dev/null | grep -q '__dbgmon' || grep -q '"__dbgmon"' $T/t.dbg && pass || fail "no __dbgmon in t.dbg"
(cd $T && ../../../bin/cc45 --target=c64 -O2 $flags t.c -o plain.prg >/dev/null 2>&1)
[ "$(stat -c %s $T/plain.prg)" -lt "$(stat -c %s $T/t.prg)" ] && pass || fail "the monitor in a program without -g"

timeout 300 ./bin/dbg45 $U64 --timeout 60 --batch \
    -ex "break t.c:31" -ex start -ex next -ex step -ex continue -ex "info locals" -ex next \
    -ex "print a.next->x" -ex "break sum" -ex continue -ex bt -ex "print *p" -ex "info args" \
    -ex finish -ex "delete" -ex "break 21" -ex continue -ex "print calls" -ex "print s" \
    -ex "delete" -ex continue \
    $T/t.prg > $T/session.txt 2>&1
python3 - $T/session.txt <<'PY' && pass || fail "the session ($T/session.txt)"
import re, sys
out = open(sys.argv[1]).read()
want = [
    r'Breakpoint 1 at \$[0-9a-f]{4}: t\.c:31',
    r'main \(\) at t\.c:28', r'28\t    a\.x = add\(1, 2\);',
    r'29\t    a\.y = -5;',
    r'30\t    a\.next = &b;',
    r'Breakpoint 1, main \(\) at t\.c:31', r'31\t    b\.x = 4;',
    r'a = \{x = 3, y = -5, next = 0x[0-9a-f]{4}\}', r'b = \{x = 0, y = 0, next = 0x0000\}',
    r'32\t    b\.y = 6;',
    r'a\.next->x = 4',
    r'Breakpoint 2 at \$[0-9a-f]{4}: sum',
    r'Breakpoint 2, sum \(p=0x[0-9a-f]{4}\) at t\.c:20',
    r'#0  sum \(p=0x[0-9a-f]{4}\) at t\.c:20', r'#1  main \(\) at t\.c:35',
    r'\*p = \{x = (3, y = -5|4, y = 6), next = 0x[0-9a-f]{4}\}',
    r'p = 0x[0-9a-f]{4}',
    r'Run till exit from sum', r'main \(\) at t\.c:35',
    r'Breakpoint 3 at \$[0-9a-f]{4}: t\.c:21',
    r'Breakpoint 3, sum \(p=0x[0-9a-f]{4}\) at t\.c:21',
    r'calls = 1',
    r's = 0',
    r'\[program exited with status 11\]',
]
at = 0
for w in want:
    m = re.compile(w).search(out, at)
    if not m:
        print('  missing (in order): ' + w)
        sys.exit(1)
    at = m.end()
PY
[ -s $T/session.txt ] && ! grep -q "^error:" $T/session.txt && pass || fail "errors in the session: $(grep '^error:' $T/session.txt | head -3)"

# a program that runs on: --timeout pauses it, by the monitor's IRQ wedge
printf 'volatile unsigned int n;\nint main(void) {\n    for (;;) n++;\n}\n' > $T/loop.c
(cd $T && ../../../bin/cc45 --target=c64 -O2 $flags -g loop.c -o loop.prg >/dev/null 2>&1)
timeout 120 ./bin/dbg45 $U64 --timeout 3 --batch -ex run -ex "print n" -ex continue -ex "print n" $T/loop.prg > $T/loop.txt 2>&1
python3 - $T/loop.txt <<'PY' && pass || fail "the pause ($T/loop.txt)"
import re, sys
out = open(sys.argv[1]).read()
ns = [int(x) for x in re.findall(r'\bn = (\d+)', out)]
# (the program ran between the pauses: n changed; a 16-bit n may have wrapped)
if len(ns) != 2 or ns[0] == 0 or ns[0] == ns[1] or not re.search(r'loop\.c:3', out):
    print('  ' + out.replace('\n', '\n  ')); sys.exit(1)
PY

# a wrong password: refused, said so
timeout 60 ./bin/dbg45 --u64 127.0.0.1:$port --u64-password wrong --batch -ex run $T/t.prg > $T/pw.txt 2>&1
grep -q '403' $T/pw.txt && pass || fail "a wrong password: $(head -3 $T/pw.txt)"

echo "dbg45 --u64: $passed passed, $failed failed"
[ $failed -eq 0 ]
