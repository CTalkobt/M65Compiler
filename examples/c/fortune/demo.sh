#!/usr/bin/env bash
# fortune's demo: the TCP server checked on a MEGA65 from this PC, unattended.
#
#   ./demo.sh [PC_IP]          (or: make demo)
#
# fortune_demo.prg is built with this PC's address (the first argument, else
# the source address of the default route) and sent to the MEGA65 with
# mega65-tools' etherload (-5 -r: it resets the MEGA65 first; ETHERLOAD
# names it if not on PATH). It tells this PC its address on UDP port 6666 (a
# firewall must let it in); then three connections to its port 23 at once,
# as telnet makes them (with telnet's option negotiation): each greeted with
# a fortune, a line echoed, a fourth refused ("Busy"), "quit" answered
# "Bye!" and the connection closed. Exit status 0 when all of it held.
set -euo pipefail
cd "$(dirname "$0")"
PC_IP="${1:-$(ip -4 route get 1.1.1.1 | sed -n 's/.* src \([0-9.]*\).*/\1/p')}"
ETHERLOAD="${ETHERLOAD:-etherload}"
[ -n "$PC_IP" ] || { echo "demo.sh: no address for this PC: give it, ./demo.sh a.b.c.d" >&2; exit 2; }
command -v "$ETHERLOAD" >/dev/null || { echo "demo.sh: etherload not found (mega65-tools; ETHERLOAD=path)" >&2; exit 2; }

make -s demo-prg PC_IP="$PC_IP" >/dev/null
python3 -u - <<'PY' &
import socket, sys, time
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
u.bind(("0.0.0.0", 6666))
u.settimeout(60)
try:
    while True:
        d, a = u.recvfrom(64)
        if d.startswith(b"FORTUNE "):
            break
except socket.timeout:
    print("demo.sh: the MEGA65 did not say where it is within 60 s"); sys.exit(1)
ip = d[8:].decode()
print("MEGA65 at", ip, flush=True)

def read_until(c, want, t=10):
    c.settimeout(t)
    got = b""
    end = time.time() + t
    while want not in got and time.time() < end:
        try:
            d = c.recv(512)
        except socket.timeout:
            break
        if not d:
            break
        got += d
    return got

ok = True
def check(cond, what):
    global ok
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    ok = ok and cond

cs = []
for i in range(3):
    c = socket.create_connection((ip, 23), timeout=10)
    c.sendall(bytes([255, 253, 1, 255, 251, 24]))     # IAC DO ECHO, IAC WILL TERMINAL-TYPE
    g = read_until(c, b'"quit" ends.\r\n')
    g += read_until(c, b"never", 1)                  # telnet's answers, after it
    check(b"Your fortune:" in g and b'"quit" ends.\r\n' in g, "connection %d greeted" % (i + 1))
    if i == 0:
        print("  " + g.split(b"\xff")[0].decode("latin1").replace("\r\n", "\n  ").strip(), flush=True)
        check(bytes([255, 252, 1]) in g and bytes([255, 254, 24]) in g, "telnet's options refused (WONT ECHO, DONT TERMINAL-TYPE)")
    cs.append(c)
c4 = socket.create_connection((ip, 23), timeout=10)
check(b"Busy" in read_until(c4, b"\r\n"), "a fourth connection refused")
c4.close()
for i, c in enumerate(cs):
    line = b"Line %d from the PC, \xff\xff a 255" % (i + 1)
    c.sendall(line + b"\r\n")
    g = read_until(c, b"a 255\r\n")
    check(g == line.replace(b"\xff\xff", b"\xff\xff") + b"\r\n", "connection %d: a line echoed" % (i + 1))
for i, c in enumerate(cs):
    c.sendall(b"QUIT\r\n")
    g = read_until(c, b"Bye!\r\n")
    c.settimeout(5)
    try:
        rest = c.recv(64)
    except socket.timeout:
        rest = b"(still open)"
    check(g.endswith(b"Bye!\r\n") and rest == b"", "connection %d: quit, closed" % (i + 1))
    c.close()
sys.exit(0 if ok else 1)
PY
PEER=$!
sleep 1
"$ETHERLOAD" -5 -r fortune_demo.prg >/dev/null
if wait "$PEER"; then echo "demo.sh: PASS"; else echo "demo.sh: FAIL"; exit 1; fi
