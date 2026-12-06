#!/usr/bin/env bash
# chat's demo: UDP both ways between a MEGA65 and this PC, unattended.
#
#   ./demo.sh [PC_IP]          (or: make demo)
#
# chat_demo.prg is built with this PC's address (the first argument, else
# the source address of the default route) and sent to the MEGA65 with
# mega65-tools' etherload (-5 -r: it resets the MEGA65 first; ETHERLOAD
# names it if not on PATH). This PC answers on UDP port 6000 (a firewall
# must let it in): it waits for "hello from the MEGA65", sends a line with
# capitals and small letters, which must come back as "echo: " and the same
# line (ASCII to PETSCII to ASCII), then "bye". Exit status 0 when it did.
set -euo pipefail
cd "$(dirname "$0")"
PC_IP="${1:-$(ip -4 route get 1.1.1.1 | sed -n 's/.* src \([0-9.]*\).*/\1/p')}"
ETHERLOAD="${ETHERLOAD:-etherload}"
[ -n "$PC_IP" ] || { echo "demo.sh: no address for this PC: give it, ./demo.sh a.b.c.d" >&2; exit 2; }
command -v "$ETHERLOAD" >/dev/null || { echo "demo.sh: etherload not found (mega65-tools; ETHERLOAD=path)" >&2; exit 2; }

make -s demo-prg PC_IP="$PC_IP" >/dev/null
python3 -u - <<'PY' &
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", 6000))
s.settimeout(60)
def get():
    d, a = s.recvfrom(512)
    print("MEGA65 %s: %r" % (a[0], d), flush=True)
    return d, a
try:
    d, peer = get()
    while not d.startswith(b"hello from the MEGA65"):
        d, peer = get()
    ok = True
    for line in (b"Hello, MEGA65! 123 abc XYZ", b"bye"):
        s.sendto(line + b"\n", peer)
        d, _ = get()
        while d.startswith(b"hello"):
            d, _ = get()
        if d != b"echo: " + line + b"\n":
            print("demo.sh: expected %r" % (b"echo: " + line + b"\n"), flush=True)
            ok = False
    sys.exit(0 if ok else 1)
except socket.timeout:
    print("demo.sh: no answer within 60 s", flush=True)
    sys.exit(1)
PY
PEER=$!
sleep 1
"$ETHERLOAD" -5 -r chat_demo.prg >/dev/null
if wait "$PEER"; then echo "demo.sh: PASS"; else echo "demo.sh: FAIL"; exit 1; fi
