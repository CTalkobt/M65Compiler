#!/bin/bash
# run_net6_hw.sh — net6_hw.c (#889, <net.h>'s IPv6) on a real MEGA65, both
# parts: helper6.py started (UDP 4567 and TCP 4568 over IPv6), each part
# built with the PC's IPv4 address (the log) and its global IPv6 address,
# then run by run_hw.sh (etherload -5 -r, the log followed). net_hw_peer.py
# (the log, UDP 6666) is started here, appending to the part's peer.log:
# run_hw.sh takes helper6.py's [::]:4567 for a peer and starts none.
#
#   src/test/hw/run_net6_hw.sh [IFACE]
#
# The network needs IPv6 with router advertisements (SLAAC). Environment:
# PC_IP6 (else the interface's stable global address), HW_TIMEOUT (120), and
# run_hw.sh's.
set -u
cd "$(dirname "$0")/../../.."
IFACE=${1:-$(ip -6 route show default | sed -n 's/.* dev \([^ ]*\).*/\1/p' | head -1)}
[ -n "$IFACE" ] || { echo "no IPv6 default route: give the interface"; exit 2; }
PC_IP6=${PC_IP6:-$(ip -6 addr show dev "$IFACE" scope global -deprecated -temporary |
    sed -n 's/.*inet6 \([0-9a-f:]*\)\/.*/\1/p' | head -1)}
[ -n "$PC_IP6" ] || { echo "no global IPv6 address on $IFACE: set PC_IP6"; exit 2; }
echo "IPv6: $IFACE $PC_IP6"
mkdir -p build/hw/net6_hw
python3 -u src/test/hw/helper6.py "$IFACE" > build/hw/net6_hw/helper6.log 2>&1 &
HELPER=$!
PEER=""
trap 'kill $HELPER $PEER 2>/dev/null' EXIT
sleep 1
st=0
for part in 1 2; do
    echo "==== part $part"
    out=build/hw/net6_hw/part$part
    mkdir -p "$out"
    : > "$out/peer.log"
    python3 -u src/test/hw/net_hw_peer.py >> "$out/peer.log" 2>&1 &
    PEER=$!
    for _ in $(seq 50); do grep -q "UDP 6666 ready" "$out/peer.log" && break; sleep 0.1; done
    OUT=$out HW_TIMEOUT=${HW_TIMEOUT:-120} \
        src/test/hw/run_hw.sh src/test/hw/net6_hw.c -DPART=$part "-DPC_IP6=\"$PC_IP6\"" || st=1
    grep -q "| 0 FAILED" "$out/peer.log" || st=1
    kill $PEER 2>/dev/null
    wait $PEER 2>/dev/null
    PEER=""
done
echo "---- helper6.py (build/hw/net6_hw/helper6.log) ----"
cat build/hw/net6_hw/helper6.log
exit $st
