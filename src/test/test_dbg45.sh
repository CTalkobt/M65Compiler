#!/bin/bash
# test_dbg45.sh — dbg45, the debugger (#202 stage 3), against xemu: a
# command-line session on test_debug_file_xemu.c (breakpoints by line and
# function, start, next, step, finish, continue, backtrace, frames,
# variables, the exit), the Debug Adapter Protocol (dap_client.py: a
# session, and a pause of a program that runs on).
#
#   test_dbg45.sh [-fno-zpcall]
#
# It needs an xemu whose monitor has the breakpoint list ('k'; CTalkobt/xemu,
# branch cc45-dev): $DBG45_XEMU, else xemu-xmega65. Without
# one it prints SKIP and exits 2.
cd "$(dirname "$0")/../.." || exit 1
flags="$1"
name=${flags:+stack}
name=${name:-zp}
T=build/test/dbg45_$name
mkdir -p $T
XEMU=${DBG45_XEMU:-xemu-xmega65}
passed=0
failed=0
pass() { passed=$((passed + 1)); }
fail() { echo "  FAIL: $1"; failed=$((failed + 1)); }

# an xemu with the breakpoint list?
printf 'int main(void) { return 0; }\n' > $T/probe.c
./bin/cc45 -O2 -g $T/probe.c -o $T/probe.prg >/dev/null 2>&1
if ! timeout 60 ./bin/dbg45 --xemu "$XEMU" --headless --fast --timeout 20 --batch -ex run $T/probe.prg 2>&1 |
     grep -q "exited with status 0"; then
    echo "SKIP: dbg45 ($XEMU has no monitor breakpoint list: set DBG45_XEMU to an xemu built from CTalkobt/xemu's cc45-dev)"
    exit 2
fi

cp src/test-resources/test_debug_file_xemu.c $T/t.c
(cd $T && ../../../bin/cc45 -O2 $flags -g t.c -o t.prg >/dev/null 2>&1) || { echo "  FAIL: cc45 -g"; exit 1; }

# a command-line session and what it must print (in order; cc45 may call
# sum(&a) or sum(&b) first: sum(&a) + sum(&b))
timeout 180 ./bin/dbg45 --xemu "$XEMU" --headless --timeout 30 --batch \
    -ex "break t.c:31" -ex start -ex next -ex step -ex continue -ex "info locals" -ex next \
    -ex "print a.next->x" -ex "break sum" -ex continue -ex bt -ex "print *p" -ex "print p->y" -ex "info args" \
    -ex up -ex "print b" -ex down -ex finish -ex list -ex "delete" -ex "break 21" -ex continue -ex "print calls" \
    -ex "print s" -ex "delete" -ex continue \
    $T/t.prg > $T/session.txt 2>&1
python3 - $T/session.txt <<'EOF' || fail "the command-line session ($T/session.txt)"
import re, sys
out = open(sys.argv[1]).read()
want = [
    r'Breakpoint 1 at \$[0-9a-f]{4}: t\.c:31',
    # (the first statement: an inlined call, add's lines in the line's place)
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
    r'p->y = (-5|6)',
    r'p = 0x[0-9a-f]{4}',
    r'#1  main \(\) at t\.c:35',
    r'b = \{x = 4, y = 6, next = 0x0000\}',
    r'#0  sum',
    r'Run till exit from sum', r'main \(\) at t\.c:35',
    # list: up to the file's last line, 38 (#712)
    r'  31\t    b\.x = 4;', r'=>35\t    total = sum', r'  38\t}\n\(dbg45\) delete',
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
EOF
[ -s $T/session.txt ] && ! grep -q "^error:" $T/session.txt && pass || fail "errors in the session: $(grep '^error:' $T/session.txt | head -3)"

# compiled BASIC (basic45 --compile -g, #1201; once: no calling convention):
# breakpoints at source lines (an #include'd file's) and procs, next over a
# GOSUB, step into it, the GOSUB stack as the call stack, finish, BASIC's
# variables (floats, integers, strings, arrays; any case)
if [ -z "$flags" ]; then
    mkdir -p $T/bas
    printf 'proc show(v)\n  print "value"; v\n  total = total + v\nendproc\n' > $T/bas/inc.bas
    printf '#include "inc.bas"\n  score%% = 5\n  player$ = "ann"\n  dim grid(3, 4)\n  rate = 1.5\n  for i = 1 to 3\n    call show(i)\n  next\n  grid(1, 2) = rate\n  print player$; score%%; total\n  end\n' > $T/bas/prog.bas
    if (cd $T/bas && ../../../../bin/basic45 --compile -O2 -g prog.bas -o prog.prg >/dev/null 2>&1); then
        timeout 180 ./bin/dbg45 --xemu "$XEMU" --headless --timeout 30 --batch \
            -ex "break prog.bas:7" -ex run -ex "print i" -ex "print score%" -ex 'print player$' -ex "print rate" \
            -ex next -ex step -ex step -ex step -ex bt -ex "print v" -ex finish -ex delete -ex "break show" -ex continue \
            -ex "print v" -ex next -ex delete -ex "break prog.bas:10" -ex continue -ex "print total" \
            -ex "print grid(1, 2)" -ex "print grid()" -ex 'print PLAYER$' -ex continue \
            $T/bas/prog.prg > $T/bas/session.txt 2>&1
        python3 - $T/bas/session.txt <<'EOF' && pass || fail "the compiled BASIC session ($T/bas/session.txt)"
import re, sys
out = open(sys.argv[1]).read()
want = [
    r'Breakpoint 1 at \$[0-9a-f]{4}: prog\.bas:7',
    r'Breakpoint 1, main \(\) at prog\.bas:7', r'7\t    call show\(i\)',
    r'i = 1', r'score% = 5', r'player\$ = "ann"', r'rate = 1\.5\n',
    r'\(dbg45\) next\n8\t  next',                         # (over the GOSUB)
    r'\(dbg45\) step\n6\t  for i = 1 to 3',             # (a FOR's step code: its line)
    r'\(dbg45\) step\n7\t    call show\(i\)',
    r'\(dbg45\) step\nshow \(\) at .*inc\.bas:2\n2\t  print "value"; v',
    r'#0  show \(\) at .*inc\.bas:2\n#1  main \(\) at prog\.bas:7',
    r'v = 2',
    r'Run till exit from show \(\) at .*inc\.bas:2\nmain \(\) at prog\.bas:[78]',
    r'Breakpoint 2 at \$[0-9a-f]{4}: show',
    r'Breakpoint 2, show \(\) at .*inc\.bas:2', r'v = 3',
    r'\(dbg45\) next\n3\t  total = total \+ v',
    r'Breakpoint 3, main \(\) at prog\.bas:10',
    r'total = 6\n', r'grid\(1, 2\) = 1\.5\n', r'grid\(\) = dim\(3, 4\) \{0, 0, 0, 0, 0, 0, 0, 0, 0, 1\.5, 0',
    r'PLAYER\$ = "ann"',
    r'\[program exited with status 0\]',
]
at = 0
for w in want:
    m = re.compile(w).search(out, at)
    if not m:
        print('  missing (in order): ' + w)
        sys.exit(1)
    at = m.end()
EOF
        ! grep -q "^error:" $T/bas/session.txt && pass || fail "errors in the compiled BASIC session: $(grep '^error:' $T/bas/session.txt | head -3)"
    else
        fail "basic45 --compile -g"
    fi
fi

# the Debug Adapter Protocol: a session, and a pause
timeout 180 python3 src/test/dap_client.py ./bin/dbg45 $T/t.prg $T/t.c "$XEMU" && pass || fail "dbg45 --dap session"
printf 'volatile unsigned int n;\nint main(void) {\n    for (;;) n++;\n}\n' > $T/loop.c
(cd $T && ../../../bin/cc45 -O2 $flags -g loop.c -o loop.prg >/dev/null 2>&1)
timeout 60 python3 src/test/dap_client.py ./bin/dbg45 $T/loop.prg $T/loop.c "$XEMU" pause && pass || fail "dbg45 --dap pause"
# the command line's --timeout pauses a program that runs on
timeout 60 ./bin/dbg45 --xemu "$XEMU" --headless --fast --timeout 2 --batch -ex run -ex bt $T/loop.prg 2>&1 |
    grep -q "#0  main () at loop.c:3" && pass || fail "dbg45 --timeout"

# numbers a command takes: $hex, 0x or decimal; a bad one is an error
# message (#632: `break *$2124` ended dbg45 with an uncaught exception)
bp() { timeout 20 ./bin/dbg45 --batch -ex "$1" $T/probe.prg 2>&1 | tail -1; }
for a in '*$2124' '*0x2124' '*8484'; do
    [ "$(bp "break $a")" = "Breakpoint 1 at \$2124: $a" ] && pass || fail "dbg45 break $a: $(bp "break $a")"
done
for a in 'break *$zz' 'break *' 'break *$12345' 'break probe.c:abc' 'break 99999999999999999999' 'x $zz'; do
    out=$(bp "$a")
    case "$out" in error:*) pass ;; *) fail "dbg45 '$a' is not an error message: $out" ;; esac
done

echo "dbg45 tests ($name): $passed passed, $failed failed"
[ $failed -eq 0 ]
