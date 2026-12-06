#!/bin/bash
# demo.sh — sshcopyid's automatic run on a MEGA65 (make demo)
#
#   ./demo.sh [PC_IP]
#
# examples/c/sshterm's OpenSSH container (port 2222, user "tester", password
# "Secret1"; started here unless something listens on port 2222) has the
# demo's key line taken out of ~/.ssh/authorized_keys; sshcopyid_demo.prg,
# built with this PC's address, is sent with etherload -5 -r; it logs in with
# the password, copies the line in, and logs in with the key (its seed
# $20 ... $3F) on a second connection. Its results come as UDP datagrams to
# port 6666: "1. PASSWORD LOGIN YES", "2. COPIED YES", "3. KEY LOGIN YES",
# "--END--"; a firewall must let port 2222 (TCP) and 6666 (UDP) in.
set -euo pipefail
cd "$(dirname "$0")"
PC_IP="${1:-$(ip -4 route get 1.1.1.1 | sed -n 's/.* src \([0-9.]*\).*/\1/p')}"
ETHERLOAD="${ETHERLOAD:-etherload}"
[ -n "$PC_IP" ] || { echo "demo.sh: no address for this PC: give it, ./demo.sh a.b.c.d" >&2; exit 2; }
command -v "$ETHERLOAD" >/dev/null || { echo "demo.sh: etherload not found (mega65-tools; ETHERLOAD=path)" >&2; exit 2; }
command -v docker >/dev/null || { echo "demo.sh: docker not found" >&2; exit 2; }

if ! docker ps --format '{{.Names}}' | grep -qx cc45-sshd; then
    docker build -q -t cc45-sshd-test ../sshterm >/dev/null
    docker rm -f cc45-sshd >/dev/null 2>&1 || true
    docker run -d --name cc45-sshd -p 2222:22 cc45-sshd-test >/dev/null
    sleep 1
fi
# (the line the demo adds: not there before it runs)
docker exec -u tester cc45-sshd sh -c "sed -i '/sshcopyid-demo/d' /home/tester/.ssh/authorized_keys 2>/dev/null || true"

make -s demo-prg PC_IP="$PC_IP" >/dev/null
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT
python3 -u - "$LOG" <<'PY' &
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("0.0.0.0", 6666))
s.settimeout(120)
with open(sys.argv[1], "w") as f:
    try:
        while True:
            d = s.recv(512).decode("latin1")
            # (the demo's lines only: other devices broadcast on 6666)
            if not (d.startswith("--") or d[:1].isdigit() or "failed" in d.lower()):
                continue
            print(d, flush=True)
            f.write(d + "\n"); f.flush()
            if d == "--END--":
                break
    except socket.timeout:
        print("demo.sh: no --END-- within 120 s", flush=True)
PY
LISTENER=$!
sleep 1
"$ETHERLOAD" -5 -r sshcopyid_demo.prg >/dev/null
wait "$LISTENER" || true

ok=1
for want in "1. PASSWORD LOGIN YES" "2. COPIED YES" "3. KEY LOGIN YES" "--END--"; do
    grep -qxF -e "$want" "$LOG" || { echo "demo.sh: missing: $want"; ok=0; }
done
[ $ok = 1 ] && echo "demo.sh: PASS" || { echo "demo.sh: FAIL"; exit 1; }
