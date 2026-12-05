#!/usr/bin/env python3
"""net_hw_peer.py — the PC's half of net_hw.c (<net.h> on a real MEGA65, #855)

Run it on a PC on the MEGA65's network before RUN on the MEGA65:

    python3 src/test/hw/net_hw_peer.py

UDP 4567: D5 10 and text is a line of a diagnostic's log (net_hw_dhcp.c),
written out; a D5 01 datagram (net_hw's broadcast) is answered with D5 02; a
D5 03 hi lo asks for a TCP connection to the sender's port hi*256+lo: 100
bytes sent, read back, and D5 04 1 (matched) or D5 04 0 sent to it by UDP;
D5 05 count size port (2 bytes each) is answered by a burst of count
datagrams of size bytes to the sender's port, D5 06 n-hi n-lo and then
(n + k) & 255 (net_irq_hw.c); any other datagram is echoed back as it is. TCP 4568: what comes is echoed
back until the MEGA65 closes. TCP 4570: read only after 5 s (a zero window,
tcp_persist_hw.c), then checked. D5 08 hi lo: a connection to the sender's
port hi*256+lo, 32000 bytes of (k * 13 + 7) & 255 sent, then closed
(tcp885_hw.c's out-of-order download, #885; the PC connects out, so no
firewall port is needed). D5 09: "mcast-hello" sent to 239.255.0.1:4602 (mcast_hw.c,
#887); D5 0A: getent hosts mega65.local run (mDNS through avahi) and logged. D5 07 hi lo:
a connection from our port 4572 to the sender's port hi*256+lo at once (the
MEGA65 connects to 4572 at the same time: a simultaneous open, #885), then
an echo. UDP 6666: <net.h>'s net_log lines (as netconsole's), written out.
Each event is logged; Ctrl-C ends it.
"""
import socket, threading, time, sys

UDP_PORT, TCP_PORT, LOG_PORT = 4567, 4568, 6666
ZW_PORT = 4570
SIM_PORT = 4572


def petscii(b):
    out = []
    for c in b:
        if 0xC1 <= c <= 0xDA:
            out.append(chr(c - 0x80))           # shifted letters: capitals
        elif 0x41 <= c <= 0x5A:
            out.append(chr(c + 0x20))           # unshifted: small
        elif 32 <= c < 127:
            out.append(chr(c))
        else:
            out.append("{%02X}" % c)
    return "".join(out)


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def listen_step(us, addr, port):
    data = bytes((k * 11 + 5) & 0xFF for k in range(100))
    ok = 0
    try:
        with socket.create_connection((addr[0], port), timeout=10) as c:
            log(f"connected to {addr[0]}:{port}; sending 100 bytes")
            c.sendall(data)
            got = b""
            while len(got) < 100:
                d = c.recv(100 - len(got))
                if not d:
                    break
                got += d
            ok = 1 if got == data else 0
            log(f"got {len(got)} bytes back: {'match' if ok else 'MISMATCH'}")
    except OSError as e:
        log(f"connect to {addr[0]}:{port} failed: {e}")
    time.sleep(0.2)
    us.sendto(bytes([0xD5, 0x04, ok]), addr)


def udp_loop():
    us = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    us.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    us.bind(("", UDP_PORT))
    log(f"UDP {UDP_PORT} ready")
    while True:
        d, addr = us.recvfrom(2048)
        if len(d) >= 2 and d[0] == 0xD5:
            if d[1] == 0x10:            # a line of a diagnostic's log (PETSCII)
                print("M65| " + petscii(d[2:]), flush=True)
                continue
            if d[1] == 0x01:
                log(f"hello from {addr[0]}:{addr[1]}")
                us.sendto(bytes([0xD5, 0x02]), addr)
            elif d[1] == 0x05 and len(d) >= 8:     # a burst (net_irq_hw.c)
                count, size, port = d[2] * 256 + d[3], d[4] * 256 + d[5], d[6] * 256 + d[7]
                log(f"a burst of {count} x {size} bytes to {addr[0]}:{port}")
                for n in range(count):
                    us.sendto(bytes([0xD5, 0x06, n >> 8, n & 255]) +
                              bytes((n + k) & 255 for k in range(4, size)), (addr[0], port))
            elif d[1] == 0x09:                     # a datagram to a group (mcast_hw.c)
                threading.Thread(target=to_group, daemon=True).start()
            elif d[1] == 0x0A:                     # resolve mega65.local (mcast_hw.c)
                threading.Thread(target=resolve_mdns, daemon=True).start()
            elif d[1] == 0x08 and len(d) >= 4:     # a download (tcp885_hw.c)
                port = d[2] * 256 + d[3]
                threading.Thread(target=download, args=(addr, port), daemon=True).start()
            elif d[1] == 0x07 and len(d) >= 4:     # a simultaneous open (tcp885_hw.c)
                port = d[2] * 256 + d[3]
                threading.Thread(target=simultaneous, args=(addr, port), daemon=True).start()
            elif d[1] == 0x03 and len(d) >= 4:
                port = d[2] * 256 + d[3]
                log(f"{addr[0]} asks for a connection to its port {port}")
                threading.Thread(target=listen_step, args=(us, addr, port), daemon=True).start()
            continue
        log(f"UDP echo of {len(d)} bytes to {addr[0]}:{addr[1]}")
        us.sendto(d, addr)


def tcp_client(c, addr):
    total = 0
    with c:
        while True:
            try:
                d = c.recv(4096)
            except OSError:
                break
            if not d:
                break
            total += len(d)
            c.sendall(d)
    log(f"TCP from {addr[0]}:{addr[1]} closed after {total} bytes echoed")


def zero_window_loop():
    """TCP 4570 (tcp_persist_hw.c, #885): a small receive buffer, nothing read
    for 5 s (the window goes to 0: the MEGA65 probes), then all of it read
    and checked against (k * 7 + 1) & 255."""
    ls = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024)
    ls.bind(("", ZW_PORT))
    ls.listen(1)
    log(f"TCP {ZW_PORT} ready (zero window)")
    while True:
        c, addr = ls.accept()
        log(f"zero-window connection from {addr[0]}:{addr[1]}; not reading for 5 s")
        time.sleep(5)
        got = b""
        while True:
            d = c.recv(4096)
            if not d:
                break
            got += d
        ok = all(b == (k * 7 + 1) & 255 for k, b in enumerate(got))
        log(f"zero-window: {len(got)} bytes, {'match' if ok else 'MISMATCH'}")
        c.close()


def simultaneous(addr, port):
    """D5 07 (tcp885_hw.c, #885): connect from 4572 to the MEGA65's port at
    once; it connects to 4572 too, the SYNs cross: both in SYN_RECEIVED, then
    established. Then an echo."""
    c = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    c.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    c.bind(("", SIM_PORT))
    c.settimeout(10)
    log(f"simultaneous open: {SIM_PORT} -> {addr[0]}:{port}")
    try:
        c.connect((addr[0], port))
    except OSError as e:
        log(f"simultaneous open: connect failed: {e}")
        c.close()
        return
    log("simultaneous open: established")
    tcp_client(c, (addr[0], port))


def to_group():
    """D5 09 (mcast_hw.c, #887): "mcast-hello" to 239.255.0.1:4602, TTL 1."""
    time.sleep(0.2)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    s.sendto(b"mcast-hello", ("239.255.0.1", 4602))
    s.close()
    log("sent mcast-hello to 239.255.0.1:4602")


def resolve_mdns():
    """D5 0A (mcast_hw.c, #887): getent hosts mega65.local (avahi: mDNS)."""
    import subprocess
    time.sleep(0.5)
    try:
        r = subprocess.run(["getent", "hosts", "mega65.local"], capture_output=True, text=True, timeout=8)
        log(f"getent hosts mega65.local: exit {r.returncode}: {r.stdout.strip() or '(nothing)'}")
    except Exception as e:
        log(f"getent hosts mega65.local: {e}")


def download(addr, port):
    """D5 08 (tcp885_hw.c, #885): 32000 bytes of (k * 13 + 7) & 255 to the
    MEGA65's port, then closed. With reordering on the PC's interface
    (netem), segments reach it out of order."""
    data = bytes((k * 13 + 7) & 255 for k in range(32000))
    time.sleep(0.2)
    try:
        with socket.create_connection((addr[0], port), timeout=10) as c:
            log(f"download to {addr[0]}:{port}")
            c.sendall(data)
            c.shutdown(socket.SHUT_WR)
            while c.recv(4096):
                pass
        log("download: sent")
    except OSError as e:
        log(f"download: {e}")


def tcp_loop():
    ts = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    ts.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ts.bind(("", TCP_PORT))
    ts.listen(4)
    log(f"TCP {TCP_PORT} ready (echo)")
    while True:
        c, addr = ts.accept()
        log(f"TCP connection from {addr[0]}:{addr[1]}")
        threading.Thread(target=tcp_client, args=(c, addr), daemon=True).start()


def log_loop():
    ls = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("", LOG_PORT))
    log(f"UDP {LOG_PORT} ready (net_log)")
    while True:
        d, addr = ls.recvfrom(2048)
        # (only text: other devices broadcast on 6666 too, e.g. Tuya's discovery)
        if not d or any(c < 0x20 and c not in (0x0A, 0x0D, 0x09) or c > 0x7E for c in d):
            continue
        print(f"LOG {addr[0]}| " + d.decode("ascii").rstrip("\n"), flush=True)


if __name__ == "__main__":
    threading.Thread(target=tcp_loop, daemon=True).start()
    threading.Thread(target=zero_window_loop, daemon=True).start()
    threading.Thread(target=log_loop, daemon=True).start()
    try:
        udp_loop()
    except KeyboardInterrupt:
        sys.exit(0)
