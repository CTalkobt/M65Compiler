#!/bin/bash
# run_hw.sh — a hardware test program (src/test/hw/*.c that logs with
# net_log and ends with "--END--") run on a real MEGA65 from the PC:
# built with the PC's address (-DPC_IP), net_hw_peer.py started (unless
# something already has UDP 4567), the program sent with etherload -5 -r,
# the peer's output followed to --END-- (or HW_TIMEOUT seconds, 60) and
# printed. etherload is given ETHERLOAD_TIMEOUT seconds (30): a MEGA65 that
# does not answer fails the run instead of hanging it.
#
#   src/test/hw/run_hw.sh src/test/hw/select_hw.c [cc45 options...]
set -u
SRC=${1:?a test program to run}
shift
cd "$(dirname "$0")/../../.."
ETHERLOAD=${ETHERLOAD:-$HOME/.local/bin/etherload}
HW_TIMEOUT=${HW_TIMEOUT:-60}
ETHERLOAD_TIMEOUT=${ETHERLOAD_TIMEOUT:-30}
NAME=$(basename "$SRC" .c)
OUT=${OUT:-build/hw/$NAME}
mkdir -p "$OUT"
PC_IP=${PC_IP:-$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')}
[ -n "$PC_IP" ] || { echo "no PC address: set PC_IP"; exit 2; }
echo "PC: $PC_IP"
./bin/cc45 -O2 "-DPC_IP=\"$PC_IP\"" "$@" "$SRC" -o "$OUT/$NAME.prg" || { echo "build failed"; exit 2; }
PEER_PID=""
trap '[ -n "$PEER_PID" ] && kill "$PEER_PID" 2>/dev/null' EXIT
if ss -lun 2>/dev/null | grep -q ':4567 '; then
    echo "UDP 4567 already taken (a peer running?): its output is not followed here"
    : > "$OUT/peer.log"
else
    python3 -u src/test/hw/net_hw_peer.py > "$OUT/peer.log" 2>&1 &
    PEER_PID=$!
    for _ in $(seq 50); do grep -q "UDP 6666 ready" "$OUT/peer.log" && break; sleep 0.1; done
fi
timeout "$ETHERLOAD_TIMEOUT" "$ETHERLOAD" -5 -r "$OUT/$NAME.prg" ||
    { echo "etherload failed (or no answer in $ETHERLOAD_TIMEOUT s)"; exit 2; }
end=$((SECONDS + HW_TIMEOUT))
while [ $SECONDS -lt $end ] && ! grep -q -- "--END--" "$OUT/peer.log"; do sleep 1; done
grep -q -- "--END--" "$OUT/peer.log" || echo "(no --END-- within $HW_TIMEOUT s: timed out)"
echo "---- peer log ($OUT/peer.log) ----"
grep -v "ready" "$OUT/peer.log"
