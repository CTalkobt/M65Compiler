# recv.py — run_xemu_hw.sh's receiver (#782): one datagram from fetch_hw.prg
import socket, sys
# recv.py OUT TIMEOUT: one datagram on UDP 4590 written to OUT
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("", 4590))
s.settimeout(float(sys.argv[2]))
try:
    d, a = s.recvfrom(2048)
    open(sys.argv[1], "wb").write(d)
    print("got", len(d), "bytes from", a[0])
except socket.timeout:
    print("timeout")
    sys.exit(1)
