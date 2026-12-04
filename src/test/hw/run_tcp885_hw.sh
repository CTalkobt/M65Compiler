#!/bin/bash
# run_tcp885_hw.sh — tcp885_hw.c (#885: TCP keep-alive, simultaneous open,
# out-of-order data) on a real MEGA65, from the PC, unattended:
#   1. the PC's address on the MEGA65's network (or PC_IP=a.b.c.d)
#   2. tcp885_hw.c built with it (cc45 -O2)
#   3. net_hw_peer.py started (its log in $OUT/peer.log), unless one is
#      already running (then its output is not seen here: read it there)
#   4. the program sent and run with etherload -5 -r (resets the MEGA65)
#   5. the peer's output followed until the program's --END-- (or 120 s),
#      its LOG lines and the helper's events printed, the peer stopped
#
#   src/test/hw/run_tcp885_hw.sh [--reorder IFACE]
#
# --reorder IFACE: Linux's segments reordered on IFACE for the run (netem,
# with sudo: run the script from your own terminal), so part 3 gets data
# out of order; taken off again at the end.
set -u
cd "$(dirname "$0")/../../.."
ETHERLOAD=${ETHERLOAD:-$HOME/.local/bin/etherload}
OUT=${OUT:-build/hw/tcp885}
REORDER=""
[ "${1:-}" = "--reorder" ] && REORDER=${2:?--reorder needs the interface}
mkdir -p "$OUT"

PC_IP=${PC_IP:-$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')}
[ -n "$PC_IP" ] || { echo "no PC address: set PC_IP"; exit 2; }
echo "PC: $PC_IP"

./bin/cc45 -O2 "-DPC_IP=\"$PC_IP\"" src/test/hw/tcp885_hw.c -o "$OUT/t885.prg" || { echo "build failed"; exit 2; }

PEER_PID=""
cleanup() {
    [ -n "$PEER_PID" ] && kill "$PEER_PID" 2>/dev/null
    [ -n "$REORDER" ] && sudo tc qdisc del dev "$REORDER" root 2>/dev/null
}
trap cleanup EXIT

if ss -lun 2>/dev/null | grep -q ':4567 '; then
    echo "net_hw_peer.py (or something) already has UDP 4567: using it; its output is not followed here"
    : > "$OUT/peer.log"
else
    python3 -u src/test/hw/net_hw_peer.py > "$OUT/peer.log" 2>&1 &
    PEER_PID=$!
    for _ in $(seq 50); do grep -q "UDP 6666 ready" "$OUT/peer.log" && break; sleep 0.1; done
fi

if [ -n "$REORDER" ]; then
    sudo tc qdisc add dev "$REORDER" root netem delay 10ms reorder 25% 50% || { echo "netem failed"; exit 2; }
    echo "reordering on $REORDER"
fi

"$ETHERLOAD" -5 -r "$OUT/t885.prg" || { echo "etherload failed"; exit 2; }

end=$((SECONDS + 120))
while [ $SECONDS -lt $end ]; do
    grep -q -- "--END--" "$OUT/peer.log" && break
    sleep 1
done
grep -q -- "--END--" "$OUT/peer.log" || echo "(no --END-- within 120 s)"
echo "---- peer log ($OUT/peer.log) ----"
grep -v "ready" "$OUT/peer.log"
