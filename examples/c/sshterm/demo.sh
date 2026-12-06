#!/usr/bin/env bash
# sshterm's demo: the terminal checked on a MEGA65 against OpenSSH, unattended.
#
#   ./demo.sh [PC_IP]          (or: make demo)
#
# 1. OpenSSH in a container on this PC, port 2222 (Dockerfile; started
#    unless something already listens on 2222; docker needed).
# 2. sshterm_demo.prg built with this PC's address (the first argument, else
#    the source address of the default route).
# 3. Sent to the MEGA65 with mega65-tools' etherload (-5 -r: it resets the
#    MEGA65 first; ETHERLOAD names it if not on PATH).
# 4. The results it sends to UDP port 6666 shown (the screen rows too) until
#    "--END--"; a firewall must let port 2222 (TCP) and 6666 (UDP) in.
# Exit status 0 when every check passed: the window size 25 80 and 30 100,
# the shell's exit status 0. The ls and vi screens are shown for the eye.
set -euo pipefail
cd "$(dirname "$0")"
PC_IP="${1:-$(ip -4 route get 1.1.1.1 | sed -n 's/.* src \([0-9.]*\).*/\1/p')}"
ETHERLOAD="${ETHERLOAD:-etherload}"
[ -n "$PC_IP" ] || { echo "demo.sh: no address for this PC: give it, ./demo.sh a.b.c.d" >&2; exit 2; }
command -v "$ETHERLOAD" >/dev/null || { echo "demo.sh: etherload not found (mega65-tools; ETHERLOAD=path)" >&2; exit 2; }

if ! (exec 3<>/dev/tcp/127.0.0.1/2222) 2>/dev/null; then
    command -v docker >/dev/null || { echo "demo.sh: docker not found (or start an sshd on port 2222)" >&2; exit 2; }
    docker build -q -t cc45-sshd-test . >/dev/null
    docker rm -f cc45-sshd >/dev/null 2>&1 || true
    docker run -d --name cc45-sshd -p 2222:22 cc45-sshd-test >/dev/null
    sleep 1
fi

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
            if d.startswith("--- ") or d.startswith("|") or d[:1].isdigit() or d.split(" ")[0] in ("SHELL", "EXIT", "--END--") or "FAILED" in d:
                print(d, flush=True)
                f.write(d + "\n"); f.flush()
                if d == "--END--":
                    break
    except socket.timeout:
        print("demo.sh: no --END-- within 120 s", flush=True)
PY
LISTENER=$!
sleep 1
"$ETHERLOAD" -5 -r sshterm_demo.prg >/dev/null
wait "$LISTENER" || true

ok=1
for want in "0. KEY LOGIN 0" "1. STTY SIZE 25 80 YES" "2. STTY SIZE 30 100 YES" "EXIT 0" "--END--"; do
    grep -qxF -e "$want" "$LOG" || { echo "demo.sh: missing: $want"; ok=0; }
done
[ $ok = 1 ] && echo "demo.sh: PASS" || { echo "demo.sh: FAIL"; exit 1; }
