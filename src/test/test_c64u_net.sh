#!/bin/bash
# test_c64u_net.sh — <net.h> on a C64 Ultimate (#1241; stdlib/net_u64.c):
# test_c64u_net.c on mmemu's c64u with the Command Interface's network
# target on (its sockets are the host's), against a TCP echo server on
# 127.0.0.1 started here. Skipped without mmemu-cli or python3.
cd "$(dirname "$0")/../.." || exit 1
MMEMU=$(command -v mmemu-cli || echo "$HOME/.local/bin/mmemu-cli")
if [ ! -x "$MMEMU" ] || ! command -v python3 >/dev/null 2>&1; then
    echo "SKIP: <net.h> on a C64 Ultimate (mmemu-cli or python3 not installed)"
    exit 0
fi
make -s -C lib c64 >/dev/null || { echo "FAIL: the C64 libraries did not build"; exit 1; }
T=build/test/c64u_net
mkdir -p $T
pass=0; fail=0
run() {   # name prg: the result bytes at $C0C0
    printf 'uci on\nuci network on\nready\nload %s\ntype RUN\\n\nrun ready 100000000\nm $c0c0 8\nquit\n' "$2" |
        timeout 180 "$MMEMU" -m c64u 2>&1 | grep -o 'C0C0: .*' | sed 's/^C0C0: //; s/ *$//'
}
check() {   # name got want
    if [ "$2" = "$3" ]; then echo "PASS: $1"; pass=$((pass + 1)); else echo "FAIL: $1: got '$2', want '$3'"; fail=$((fail + 1)); fi
}
want="01 01 01 01 01 01 01 AA"
for conv in "" -fno-zpcall; do
    ./bin/cc45 --target=c64 $conv src/test-resources/test_c64u_net.c -o $T/n$conv.prg > $T/n$conv.log 2>&1 ||
        { check "build $conv" "$(tail -1 $T/n$conv.log)" ok; continue; }
    check "no server $conv" "$(run x $T/n$conv.prg)" "$want"
    # the echo server: one connection, 15 bytes back, then closed
    python3 -I - > $T/port$conv <<'PY' &
import socket, sys
s = socket.socket(); s.bind(("127.0.0.1", 0)); s.listen(1)
print(s.getsockname()[1], flush=True); sys.stdout.close()
s.settimeout(150)
c, _ = s.accept(); d = b""
while len(d) < 15:
    b = c.recv(15 - len(d))
    if not b: break
    d += b
c.sendall(d); c.close(); s.close()
PY
    srv=$!
    for _ in 1 2 3 4 5 6 7 8 9 10; do [ -s $T/port$conv ] && break; sleep 0.2; done
    port=$(cat $T/port$conv)
    ./bin/cc45 --target=c64 $conv -DPORT=$port src/test-resources/test_c64u_net.c -o $T/e$conv.prg > $T/e$conv.log 2>&1 &&
        check "echo server $conv" "$(run x $T/e$conv.prg)" "$want" || check "build echo $conv" "$(tail -1 $T/e$conv.log)" ok
    kill $srv 2>/dev/null; wait $srv 2>/dev/null
done
echo "C64 Ultimate <net.h> tests: $pass passed, $fail failed"
[ $fail -eq 0 ]
