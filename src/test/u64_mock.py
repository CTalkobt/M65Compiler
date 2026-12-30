#!/usr/bin/env python3
# u64_mock.py — a C64 Ultimate's REST API for tests (#1308): the calls dbg45's
# --u64 target makes, answered by mmemu's C64 (mmemu-cli on a pipe), which
# runs on in steps between requests as the real machine runs on:
#   POST v1/runners:load_prg   the machine reset and the PRG loaded at READY.
#   POST v1/runners:run_prg    the same, then RUN typed (the keyboard buffer)
#   PUT  v1/machine:reset      the machine reset
#   GET  v1/machine:readmem?address=XXXX&length=N   the bytes (DMA: the CPU runs on)
#   POST v1/machine:writemem?address=XXXX           the body's bytes
#   PUT  v1/machine:writemem?address=XXXX&data=HEX  the bytes in the URL
#   GET  v1/info
#   u64_mock.py [--port N] [--machine c64u] [--mmemu PATH] [--refuse-uploads]
# --refuse-uploads: as a C64 Ultimate (firmware 3.14) after many uploads,
# every POST's body refused: writemem HTTP 400 "Could not read data from
# attachment", runners:* HTTP 200 with "Cannot open file" in its errors
# --ftp: also the Ultimate's FTP server (USER/PASS/PASV/NLST/DELE/QUIT),
# with its /Temp: each POST body leaves a tempNNNN file there (firmware
# 3.14); it prints "ftp on PORT" (U64_FTP_PORT for deploy45 / dbg45). GET
# /mock/temp answers the names in /Temp, one a line.
# It prints "listening on PORT" when it is ready.
import argparse, http.server, os, re, socket, socketserver, subprocess, sys, tempfile, threading, time
from urllib.parse import urlparse, parse_qs

MARK = '@@U64MOCK@@'

class Machine:
    def __init__(self, mmemu, machine):
        self.machine = machine
        self.p = subprocess.Popen([mmemu, '-m', machine, '--speed', 'max'], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.lock = threading.Lock()
        self.cmd('ready 5000000')
        self.alive = True
        threading.Thread(target=self.tick, daemon=True).start()

    def cmd(self, line):
        """a command's output (up to the marker)"""
        self.p.stdin.write(line + '\n')
        self.p.stdin.write(f'script eval print("{MARK}")\n')
        self.p.stdin.flush()
        out = []
        for l in self.p.stdout:
            if MARK in l:
                break
            out.append(l)
        return ''.join(out)

    def tick(self):
        # the machine runs on: 5000 instructions at a time (a few ms of C64 time)
        while self.alive:
            with self.lock:
                self.cmd('run 5000')
            time.sleep(0.002)

    def read(self, addr, n):
        out = bytearray()
        with self.lock:
            text = self.cmd(f'm ${addr:04X} {n}')
        for l in text.splitlines():
            m = re.match(r'^(?:>\s*)*([0-9A-Fa-f]{4}):((?:\s[0-9A-Fa-f]{2})+)', l)
            if m:
                out += bytes(int(x, 16) for x in m.group(2).split())
        return bytes(out[:n])

    def write(self, addr, data):
        with self.lock:
            for i, b in enumerate(data):
                self.cmd(f'f ${addr + i:04X} {b} 1')

    def reset(self):
        with self.lock:
            self.cmd(f'create {self.machine}')
            self.cmd('ready 5000000')

    def load(self, prg):
        fd, path = tempfile.mkstemp(suffix='.prg')
        os.write(fd, prg)
        os.close(fd)
        with self.lock:
            self.cmd(f'create {self.machine}')
            self.cmd('ready 5000000')
            self.cmd(f'load "{path}"')
        os.unlink(path)

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def reply(self, status, body=b'', ctype='application/octet-stream'):
        self.send_response(status)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Connection', 'close')
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def body(self):
        n = int(self.headers.get('Content-Length') or 0)
        return self.rfile.read(n) if n else b''

    def route(self, method):
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        path = u.path.lstrip('/')
        M = self.server.machine
        if self.server.password and self.headers.get('X-Password') != self.server.password:
            return self.reply(403, b'{"errors":["forbidden"]}', 'application/json')
        data = self.body() if method in ('POST', 'PUT') else b''
        if method == 'GET' and path == 'mock/temp':
            with self.server.temp_lock:
                return self.reply(200, ''.join(n + '\n' for n in sorted(self.server.temp)).encode(), 'text/plain')
        if self.server.refuse and method == 'POST':
            if path == 'v1/machine:writemem':
                return self.reply(400, b'{"errors":["Could not read data from attachment"]}', 'application/json')
            if path.startswith('v1/runners:'):
                return self.reply(200, b'{"errors":["Cannot open file"]}', 'application/json')
        if method == 'POST' and data:   # the body kept as a file in /Temp, never deleted
            with self.server.temp_lock:
                self.server.temp.add(f'temp{self.server.temp_next:04X}')
                self.server.temp_next += 1
        if method == 'GET' and path == 'v1/info':
            return self.reply(200, b'{"product":"C64 Ultimate (mock)","firmware_version":"mock"}', 'application/json')
        if method == 'GET' and path == 'v1/machine:readmem':
            a, n = int(q['address'], 16), int(q.get('length', '256'))
            return self.reply(200, M.read(a, n))
        if path == 'v1/machine:writemem' and method in ('POST', 'PUT'):
            a = int(q['address'], 16)
            if method == 'PUT':
                data = bytes.fromhex(q.get('data', ''))
            M.write(a, data)
            return self.reply(200, b'{"errors":[]}', 'application/json')
        if method == 'PUT' and path == 'v1/machine:reset':
            M.reset()
            return self.reply(200, b'{"errors":[]}', 'application/json')
        if method == 'POST' and path in ('v1/runners:load_prg', 'v1/runners:run_prg'):
            M.load(data)
            if path.endswith('run_prg'):
                M.write(0x0277, b'RUN\r')
                M.write(0x00C6, b'\x04')
            return self.reply(200, b'{"errors":[]}', 'application/json')
        return self.reply(404, b'{"errors":["not in the mock"]}', 'application/json')

    def do_GET(self): self.route('GET')
    def do_PUT(self): self.route('PUT')
    def do_POST(self): self.route('POST')

class Ftp(socketserver.StreamRequestHandler):
    # the Ultimate's FTP server, as much of it as deploy45 uses
    def handle(self):
        srv = self.server.http
        def say(line):
            self.wfile.write((line + '\r\n').encode())
        say('220 C64 Ultimate FTP (mock)')
        data = None
        for raw in self.rfile:
            line = raw.decode(errors='replace').strip()
            cmd, _, arg = line.partition(' ')
            cmd = cmd.upper()
            if cmd == 'USER':
                say('331 User name okay, need password.')
            elif cmd == 'PASS':
                say('230 User logged in.' if not srv.password or arg == srv.password else '530 Not logged in.')
            elif cmd == 'PASV':
                data = socket.socket()
                data.bind(('127.0.0.1', 0))
                data.listen(1)
                p = data.getsockname()[1]
                say(f'227 Entering Passive Mode (127,0,0,1,{p >> 8},{p & 255})')
            elif cmd == 'NLST' and data:
                say('150 Opening data connection.')
                c, _ = data.accept()
                with srv.temp_lock:
                    names = sorted(srv.temp) if arg.rstrip('/') == '/Temp' else []
                c.sendall(''.join(n + '\r\n' for n in names).encode())
                c.close()
                data.close()
                data = None
                say('226 Transfer complete.')
            elif cmd == 'DELE':
                name = arg[len('/Temp/'):] if arg.startswith('/Temp/') else None
                with srv.temp_lock:
                    ok = name in srv.temp
                    srv.temp.discard(name)
                say('250 Deleted.' if ok else '550 No such file.')
            elif cmd == 'QUIT':
                say('221 Bye.')
                return
            else:
                say('502 Not implemented.')

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--port', type=int, default=0)
    ap.add_argument('--machine', default='c64u')
    ap.add_argument('--password', default='')
    ap.add_argument('--mmemu', default=os.environ.get('MMEMU', 'mmemu-cli'))
    ap.add_argument('--refuse-uploads', action='store_true')
    ap.add_argument('--ftp', action='store_true')
    a = ap.parse_args()
    srv = http.server.ThreadingHTTPServer(('127.0.0.1', a.port), Handler)
    srv.machine = Machine(a.mmemu, a.machine)
    srv.password = a.password
    srv.refuse = a.refuse_uploads
    srv.temp, srv.temp_next, srv.temp_lock = set(), 0, threading.Lock()
    if a.ftp:
        ftp = socketserver.ThreadingTCPServer(('127.0.0.1', 0), Ftp)
        ftp.daemon_threads = True
        ftp.http = srv
        threading.Thread(target=ftp.serve_forever, daemon=True).start()
        print(f'ftp on {ftp.server_address[1]}', flush=True)
    print(f'listening on {srv.server_address[1]}', flush=True)
    try:
        srv.serve_forever()
    finally:
        srv.machine.alive = False

if __name__ == '__main__':
    main()
