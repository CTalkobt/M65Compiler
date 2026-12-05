# recv.py — run_xemu_hw.sh's receiver (#782): the datagram a test's
# hw_save.s45 sends at its exit (UDP 4590), the one with its sequence number
#     python3 recv.py OUT SEQ TIMEOUT
# OUT gets the payload after the sequence number; exit 1 when none came in
# TIMEOUT seconds (other datagrams, such as the previous test's second copy,
# are passed over). Prints "ready" once listening.
import socket, sys, time

out, seq, timeout = sys.argv[1], int(sys.argv[2]), float(sys.argv[3])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("", 4590))
print("ready", flush=True)
end = time.time() + timeout
while True:
    left = end - time.time()
    if left <= 0:
        print("timeout", flush=True)
        sys.exit(1)
    s.settimeout(left)
    try:
        d, a = s.recvfrom(2048)
    except socket.timeout:
        continue
    if len(d) >= 4 and d[0] | (d[1] << 8) == seq:
        open(out, "wb").write(d[2:])
        print("got %d bytes from %s" % (len(d), a[0]), flush=True)
        sys.exit(0)
