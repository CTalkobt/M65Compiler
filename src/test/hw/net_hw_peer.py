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
tcp_persist_hw.c), then checked. UDP 6666: <net.h>'s net_log lines (as
netconsole's), written out. Each event is logged; Ctrl-C ends it.
"""
import socket, threading, time, sys

UDP_PORT, TCP_PORT, LOG_PORT = 4567, 4568, 6666
ZW_PORT = 4570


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
