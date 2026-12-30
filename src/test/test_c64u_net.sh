#!/bin/bash
# test_c64u_net.sh — <net.h> and <http.h> on a C64 Ultimate (#1241;
# stdlib/net_u64.c, http_u64.c):
# test_c64u_net.c on mmemu's c64u with the Command Interface's network
# target on (its sockets are the host's), against a TCP echo server on
# 127.0.0.1 started here; test_c64u_http.c against an HTTP server. Skipped without mmemu-cli or python3.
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
    rm -f $T/port$conv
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
    for _ in $(seq 50); do [ -s $T/port$conv ] && break; sleep 0.2; done
    port=$(cat $T/port$conv)
    ./bin/cc45 --target=c64 $conv -DPORT=$port src/test-resources/test_c64u_net.c -o $T/e$conv.prg > $T/e$conv.log 2>&1 &&
        check "echo server $conv" "$(run x $T/e$conv.prg)" "$want" || check "build echo $conv" "$(tail -1 $T/e$conv.log)" ok
    kill $srv 2>/dev/null; wait $srv 2>/dev/null
done
# <http.h>: a server answering each connection by its path, until killed
rm -f $T/hport
python3 -I - > $T/hport <<'PY' &
import socket, sys
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", 0)); s.listen(4)
print(s.getsockname()[1], flush=True); sys.stdout.close()
s.settimeout(600)
answers = {
    b"/redirect": b"HTTP/1.1 302 Found\r\nLocation: /chunked\r\nContent-Length: 0\r\n\r\n",
    b"/chunked": b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7\r\nhello, \r\n8\r\nultimate\r\n0\r\n\r\n",
    b"/length": b"HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n0123456789",
    b"/close": b"HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nto the close",
}
while True:
    c, _ = s.accept(); req = b""
    while b"\r\n\r\n" not in req:
        b = c.recv(512)
        if not b: break
        req += b
    path = req.split(b" ")[1] if req.count(b" ") >= 2 else b""
    ok = b"Host: 127.0.0.1\r\n" in req and b"Connection: close\r\n" in req
    c.sendall(answers.get(path, b"HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\nno") if ok else b"HTTP/1.1 400 Bad\r\n\r\n")
    c.close()
PY
srv=$!
for _ in $(seq 50); do [ -s $T/hport ] && break; sleep 0.2; done
hport=$(cat $T/hport)
for conv in "" -fno-zpcall; do
    for p in "" "-DPORT=$hport"; do
        name="http_get ${p:+(a server) }$conv"
        if ./bin/cc45 --target=c64 $conv $p src/test-resources/test_c64u_http.c -o $T/h.prg > $T/h.log 2>&1; then
            check "$name" "$(run x $T/h.prg)" "$want"
        else
            check "$name: build" "$(grep -m1 error $T/h.log)" ok
        fi
    done
done
kill $srv 2>/dev/null; wait $srv 2>/dev/null
echo "C64 Ultimate <net.h> tests: $pass passed, $fail failed"
[ $fail -eq 0 ]
