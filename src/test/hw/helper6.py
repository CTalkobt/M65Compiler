#!/usr/bin/env python3
"""helper6.py: the PC's side of net6_hw.c (#889), alongside net_hw_peer.py
(which run_hw.sh starts: the log on UDP 6666). UDP 4567 (IPv6 only): E6... echoed; D6 01/02 <addr>:
ping -6 the address (3) and answer D6 <what> <replies>; D6 03: 12 bytes to
ff02::4d36 port 4602; D6 04 <addr>: connect to [addr]:4601, send 0..99, read
100, answer D6 04 <ok>. TCP 4568 (IPv6 only): echo.

    helper6.py [IFACE]      (default: the interface of the IPv6 default route)"""
import socket, struct, subprocess, sys, threading, time, ipaddress, re

def default_iface():
    r = subprocess.run(["ip", "-6", "route", "show", "default"], capture_output=True, text=True)
    m = re.search(r"\bdev (\S+)", r.stdout)
    if not m:
        sys.exit("helper6.py: no IPv6 default route: give the interface")
    return m.group(1)

IFACE = sys.argv[1] if len(sys.argv) > 1 else default_iface()
IDX = socket.if_nametoindex(IFACE)

def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)

def tcp_echo():
    s = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
    s.bind(("::", 4568)); s.listen(2)
    log("TCP6 4568 ready")
    while True:
        c, a = s.accept()
        log("tcp6 echo from", a[0])
        def run(c=c):
            n = 0
            try:
                c.settimeout(20)
                while True:
                    d = c.recv(4096)
                    if not d: break
                    c.sendall(d); n += len(d)
            except Exception as e:
                log("tcp6 echo:", e)
            log("tcp6 echo closed after", n, "bytes"); c.close()
        threading.Thread(target=run, daemon=True).start()

def ping(addr, what, u, peer):
    a = ipaddress.IPv6Address(addr)
    tgt = f"{a}%{IFACE}" if a.is_link_local else str(a)
    r = subprocess.run(["ping", "-6", "-c", "3", "-W", "2", tgt], capture_output=True, text=True)
    m = re.search(r"(\d+) received", r.stdout)
    n = int(m.group(1)) if m else 0
    log(f"ping -6 {tgt}: {n}/3")
    r2 = subprocess.run(["ping", "-6", "-c", "2", "-W", "2", f"ff02::1%{IFACE}"], capture_output=True, text=True)
    log("ping ff02::1 (all nodes) replies from:", sorted(set(re.findall(r"from ([0-9a-f:]+)", r2.stdout))))
    u.sendto(bytes([0xD6, what, n]), peer)

def connect_back(addr, u, peer):
    ok = 0
    try:
        time.sleep(0.5)
        c = socket.create_connection((addr, 4601), timeout=10)
        c.sendall(bytes(range(100)))
        got = b""
        while len(got) < 100:
            d = c.recv(200)
            if not d: break
            got += d
        ok = int(got == bytes(range(100)))
        log("connect to [%s]:4601: echo %s" % (addr, "ok" if ok else repr(got[:16])))
        c.close()
    except Exception as e:
        log("connect to [%s]:4601: %s" % (addr, e))
    u.sendto(bytes([0xD6, 4, ok]), peer)

def udp():
    u = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
    u.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
    u.bind(("::", 4567))
    log("UDP6 4567 ready")
    while True:
        d, peer = u.recvfrom(2000)
        if d[:1] == b"\xe6":
            u.sendto(d, peer); log("udp6 echo", len(d), "bytes to", peer[0])
        elif d[:1] == b"\xd6" and len(d) >= 2:
            w = d[1]
            if w in (1, 2) and len(d) >= 18:
                threading.Thread(target=ping, args=(socket.inet_ntop(socket.AF_INET6, d[2:18]), w, u, peer), daemon=True).start()
            elif w == 3:
                m = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
                m.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_MULTICAST_IF, IDX)
                m.sendto(b"GROUP6HELLO!", ("ff02::4d36", 4602, 0, IDX)); m.close()
                log("sent 12 bytes to ff02::4d36 port 4602")
            elif w == 4 and len(d) >= 18:
                threading.Thread(target=connect_back, args=(socket.inet_ntop(socket.AF_INET6, d[2:18]), u, peer), daemon=True).start()

for f in (tcp_echo, udp):
    threading.Thread(target=f, daemon=True).start()
while True:
    time.sleep(1)
