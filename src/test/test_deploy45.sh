#!/bin/bash
# deploy45 (#145): the commands it runs (stand-in etherload, m65 and
# mega65_ftp that record their arguments) and the Ultimate 64 requests it
# sends (a local HTTP server standing in for the U64's API)

D45=./bin/deploy45
T=build/test/deploy45
rm -rf $T; mkdir -p $T
passed=0
failed=0
pass() { echo "PASS: $1"; passed=$((passed + 1)); }
fail() { echo "FAIL: $1"; failed=$((failed + 1)); }
unset M65_HOST M65_DEVICE M65_SPEED U64_HOST U64_PASSWORD ETHERLOAD M65 MEGA65_FTP

# the stand-ins: their arguments into $T/args
for t in etherload m65 mega65_ftp; do
    printf '#!/bin/sh\necho "%s $*" > %s/args\n' "$t" "$PWD/$T" > $T/$t
    chmod +x $T/$t
done
printf '#!/bin/sh\nsleep 30\n' > $T/slow; chmod +x $T/slow
printf '\x01\x08\x0b\x08\x00\x00' > $T/c64.prg          # loads at $0801
printf '\x01\x20\x0b\x20\x00\x00' > $T/m65.prg          # loads at $2001 (cc45's)
head -c 819200 /dev/zero > $T/my_game.d81
head -c 174848 /dev/zero > $T/disk.d64

# expect "<description>" "<what the stand-in got>" deploy45 args...
expect() {
    local what="$1" want="$2"; shift 2
    rm -f $T/args
    if "$D45" "$@" > $T/out 2>&1 && [ "$(cat $T/args 2>/dev/null)" = "$want" ]; then pass "$what"
    else fail "$what: got '$(cat $T/args 2>/dev/null)' ($(head -c 200 $T/out)), wanted '$want'"; fi
}
expect "m65ether: a MEGA65 program, reset to MEGA65 mode, run" "etherload -5 -r $T/m65.prg" m65ether --tool $T/etherload $T/m65.prg
expect "m65ether: a \$0801 program in C64 mode, -i" "etherload -i fe80::1%eth0 -4 -r $T/c64.prg" m65ether --tool $T/etherload -i fe80::1%eth0 $T/c64.prg
expect "m65ether: --no-run, --c64 (forced)" "etherload -4 $T/m65.prg" m65ether --tool $T/etherload --no-run --c64 $T/m65.prg
M65_HOST=fe80::1%eth0 expect "m65ether: \$M65_HOST" "etherload -i fe80::1%eth0 -5 -r $T/m65.prg" m65ether --tool $T/etherload $T/m65.prg
ETHERLOAD=$T/etherload expect "m65ether: \$ETHERLOAD" "etherload -5 -r $T/m65.prg" m65ether $T/m65.prg
expect "m65serial: -l, -s, reset, run" "m65 -l /dev/ttyUSB1 -s 2000000 -F -r $T/m65.prg" m65serial --tool $T/m65 -l /dev/ttyUSB1 -s 2000000 $T/m65.prg
expect "m65serial: C64 mode, --no-reset" "m65 -4 -r $T/c64.prg" m65serial --tool $T/m65 --no-reset $T/c64.prg
M65_DEVICE=/dev/ttyUSB2 expect "m65serial: \$M65_DEVICE" "m65 -l /dev/ttyUSB2 -F -r $T/m65.prg" m65serial --tool $T/m65 $T/m65.prg
expect "m65mount: put and mount over serial, the card's 8.3 name" "mega65_ftp -l /dev/ttyUSB1 -c put $T/my_game.d81 MY_GAME.D81 -c mount MY_GAME.D81 -c exit" m65mount --tool $T/mega65_ftp -l /dev/ttyUSB1 $T/my_game.d81
expect "m65mount: over Ethernet (-i), --name" "mega65_ftp -e -i 10.0.0.65 -c put $T/my_game.d81 GAME.D81 -c mount GAME.D81 -c exit" m65mount --tool $T/mega65_ftp -i 10.0.0.65 --name GAME.D81 $T/my_game.d81
expect "m65mount: --ether, discovered" "mega65_ftp -e -c put $T/my_game.d81 MY_GAME.D81 -c mount MY_GAME.D81 -c exit" m65mount --tool $T/mega65_ftp --ether $T/my_game.d81
expect "m65mount: --on-card" "mega65_ftp -l /dev/ttyUSB1 -c mount MEGA65.D81 -c exit" m65mount --tool $T/mega65_ftp -l /dev/ttyUSB1 --on-card MEGA65.D81
expect "m65mount: --virtual (m65 -d)" "m65 -l /dev/ttyUSB1 -d $T/my_game.d81" m65mount --tool $T/m65 -l /dev/ttyUSB1 --virtual $T/my_game.d81

# refused, with a message
refuse() {
    local what="$1" msg="$2"; shift 2
    if "$D45" "$@" > $T/out 2>&1; then fail "$what: accepted"
    elif grep -q "$msg" $T/out; then pass "$what"
    else fail "$what: not '$msg': $(head -c 200 $T/out)"; fi
}
refuse "m65mount: a .d64" "mounts .d81" m65mount --tool $T/mega65_ftp $T/disk.d64
cp $T/my_game.d81 "$T/my game.d81"
refuse "m65mount: a name with a space" "no spaces" m65mount --tool $T/mega65_ftp -l /dev/x "$T/my game.d81"
refuse "m65mount --virtual over Ethernet" "serial monitor" m65mount --tool $T/m65 -i 1.2.3.4 --virtual $T/my_game.d81
refuse "m65ether: a missing file" "cannot read" m65ether --tool $T/etherload $T/none.prg
refuse "an unknown command" "unknown command" m65usb $T/m65.prg
refuse "u64: no host" "no host" u64 $T/m65.prg
refuse "m65ether: a tool that never finishes, --timeout" "did not finish in 1 s" m65ether --tool $T/slow --timeout 1 $T/m65.prg
refuse "m65serial: a tool not there" "cannot run" m65serial --tool $T/no-such-m65 $T/m65.prg
if "$D45" m65ether --tool $T/slow --timeout 1 $T/m65.prg > /dev/null 2>&1; [ $? -eq 124 ]; then pass "timeout: exit status 124"; else fail "timeout: exit status"; fi
# #895: a timeout stops what the tool started too (its process group)
printf '#!/bin/sh\nsleep 30 &\necho $! > %s/kid.pid\nwait\n' "$T" > $T/slowkid
chmod +x $T/slowkid
"$D45" m65ether --tool $T/slowkid --timeout 1 $T/m65.prg > /dev/null 2>&1
sleep 1
if [ -s $T/kid.pid ] && ! kill -0 "$(cat $T/kid.pid)" 2>/dev/null; then
    pass "timeout: the tool's children stopped too (#895)"
else
    fail "timeout: the tool's child is still running"
    kill "$(cat $T/kid.pid)" 2>/dev/null
fi
# #895: etherload's -i is IPv6 (and an interface); an IPv4 address refused
refuse "m65ether: an IPv4 -i (#895)" "IPv6 address" m65ether --tool $T/etherload -i 192.168.1.65 $T/m65.prg

# dry runs
out=$("$D45" m65ether -n -i fe80::2%eth0 --tool etherload $T/m65.prg)
[ "$out" = "etherload -i fe80::2%eth0 -5 -r $T/m65.prg" ] && pass "--dry-run prints the command" || fail "--dry-run: $out"
out=$("$D45" u64 -n -i u64.local --password pw $T/m65.prg)
[ "$out" = "POST http://u64.local/v1/runners:run_prg (6 bytes) X-Password" ] && pass "u64 --dry-run prints the request" || fail "u64 --dry-run: $out"
# #738: an http:// prefix and a trailing / are printed as the request uses the host, not doubled
out=$("$D45" u64 -n -i http://h:8080/ $T/m65.prg)
[ "$out" = "POST http://h:8080/v1/runners:run_prg (6 bytes)" ] && pass "u64 --dry-run: http:// host printed once (#738)" || fail "u64 --dry-run http:// host: $out"

# the Ultimate 64: a local server records method, path, X-Password, the body's size and first bytes
cat > $T/u64.py <<'PY'
import http.server, sys, json
log = open(sys.argv[1], 'a')
class H(http.server.BaseHTTPRequestHandler):
    def handle_any(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n) if n else b''
        log.write(f"{self.command} {self.path} pw={self.headers.get('X-Password')} len={len(body)} head={body[:2].hex()}\n"); log.flush()
        if self.headers.get('X-Password') == 'wrong':
            self.send_response(403); self.end_headers(); return
        if self.path == '/v1/info':
            b = json.dumps({"product": "Ultimate 64", "errors": []}).encode()
            self.send_response(200); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b); return
        self.send_response(200); self.send_header('Content-Length', '0'); self.end_headers()
    do_GET = do_POST = do_PUT = handle_any
    def log_message(self, *a): pass
s = http.server.HTTPServer(('127.0.0.1', 0), H)
open(sys.argv[2], 'w').write(str(s.server_address[1]))
s.serve_forever()
PY
python3 $T/u64.py $T/u64.log $T/u64.port &
SRV=$!
for i in $(seq 50); do [ -s $T/u64.port ] && break; sleep 0.1; done
H=127.0.0.1:$(cat $T/u64.port)
u64() {
    local what="$1" want="$2"; shift 2
    : > $T/u64.log
    if "$D45" u64 -i $H "$@" > $T/out 2>&1 && [ "$(cat $T/u64.log)" = "$want" ]; then pass "$what"
    else fail "$what: got '$(cat $T/u64.log)' ($(head -c 200 $T/out)), wanted '$want'"; fi
}
u64 "u64: a PRG run (POST runners:run_prg, the password)" "POST /v1/runners:run_prg pw=secret len=6 head=0120" --password secret $T/m65.prg
U64_PASSWORD=env u64 "u64: --no-run loads (runners:load_prg), \$U64_PASSWORD" "POST /v1/runners:load_prg pw=env len=6 head=0108" --no-run $T/c64.prg
u64 "u64: a d64 mounted on drive b" "POST /v1/drives/b:mount?type=d64&mode=readwrite pw=None len=174848 head=0000" --drive b $T/disk.d64
u64 "u64: --reset (PUT machine:reset)" "PUT /v1/machine:reset pw=None len=0 head=" --reset
u64 "u64: --info (GET v1/info)" "GET /v1/info pw=None len=0 head=" --info
grep -q '"product": "Ultimate 64"' $T/out && pass "u64 --info prints the answer" || fail "u64 --info output: $(cat $T/out)"
if "$D45" u64 -i $H --password wrong $T/m65.prg > $T/out 2>&1; then fail "u64: a wrong password accepted"
elif grep -q "wrong network password" $T/out; then pass "u64: a wrong password (403)"; else fail "u64 403: $(cat $T/out)"; fi
kill $SRV 2>/dev/null; wait $SRV 2>/dev/null
if "$D45" u64 -i $H --timeout 2 $T/m65.prg > $T/out 2>&1; then fail "u64: nothing listening, accepted"
elif grep -q "cannot connect" $T/out; then pass "u64: nothing listening"; else fail "u64 no server: $(cat $T/out)"; fi
refuse "u64: a file it cannot send" "not a PRG" u64 -i $H $T/u64.py

# #637: a U64 that takes the connection and never answers: a timeout, exit
# status 124; --timeout 0 waits for one that answers late
cat > $T/slow_u64.py <<'PY'
import socket, sys, time, threading
mode = sys.argv[2]
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(('127.0.0.1', 0)); s.listen(4)
open(sys.argv[1], 'w').write(str(s.getsockname()[1]))
while True:
    c, _ = s.accept()
    if mode == 'mute':
        threading.Thread(target=lambda c=c: (time.sleep(60), c.close()), daemon=True).start()
        continue
    c.settimeout(5)
    data = b''
    while b'\r\n\r\n' not in data:
        data += c.recv(4096)
    time.sleep(1.5)
    c.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
    c.close()
PY
for mode in mute late; do
    rm -f $T/$mode.port
    python3 $T/slow_u64.py $T/$mode.port $mode &
    eval "SRV_$mode=\$!"
    for i in $(seq 50); do [ -s $T/$mode.port ] && break; sleep 0.1; done
done
"$D45" u64 -i 127.0.0.1:$(cat $T/mute.port) --timeout 1 $T/m65.prg > $T/out 2>&1; rc=$?
[ $rc -eq 124 ] && grep -q "timed out" $T/out && pass "u64: a timeout exits 124 (#637)" || fail "u64 timeout: status $rc, $(cat $T/out)"
"$D45" u64 -i 127.0.0.1:$(cat $T/late.port) --timeout 0 $T/m65.prg > $T/out 2>&1; rc=$?
[ $rc -eq 0 ] && pass "u64 --timeout 0: never times out (#637)" || fail "u64 --timeout 0: status $rc, $(cat $T/out)"
kill $SRV_mute $SRV_late 2>/dev/null; wait $SRV_mute $SRV_late 2>/dev/null
refuse "--timeout: not a number" "takes seconds" u64 -n -i x --timeout soon $T/m65.prg

# #637: options anywhere (before the command too); -V anywhere
out=$("$D45" --dry-run m65ether -i fe80::2%eth0 --tool etherload $T/m65.prg 2>&1)
[ "$out" = "etherload -i fe80::2%eth0 -5 -r $T/m65.prg" ] && pass "options before the command (#637)" || fail "options before the command: $out"
out=$("$D45" -n -i u64.local u64 $T/m65.prg 2>&1)
[ "$out" = "POST http://u64.local/v1/runners:run_prg (6 bytes)" ] && pass "u64: options before the command (#637)" || fail "u64 options before the command: $out"
ok=1
for args in "-V" "m65ether -V" "--dry-run m65ether $T/m65.prg --version" "u64 -i x --version"; do
    "$D45" $args 2>&1 | grep -q '^deploy45 v' || ok=0
done
[ $ok = 1 ] && pass "-V / --version anywhere (#637)" || fail "-V anywhere"
refuse "no command" "no command" --dry-run -i 1.2.3.4

# #637: --dry-run checks the file can be read, for every command
for c in m65ether m65serial u64; do
    refuse "$c --dry-run: a missing file" "cannot read" $c -n -i 1.2.3.4 $T/none.prg
done
refuse "m65mount --dry-run: a missing image" "cannot read" m65mount -n -l /dev/x $T/none.d81

# u64 against a C64 Ultimate that refuses uploads (firmware 3.14 after many:
# U64Http.hpp): src/test/u64_mock.py --refuse-uploads (mmemu's c64u behind
# it). A PRG goes in by DMA (PUT machine:writemem, the bytes in the URL): run,
# it runs (its mark at $C0C0); --no-run, its bytes and BASIC's pointers are
# there. A SID cannot go in without an upload: the error says so.
MMEMU=${MMEMU:-$(command -v mmemu-cli || ls ~/.local/bin/mmemu-cli 2>/dev/null)}
if [ -n "$MMEMU" ] && [ -f lib/build/c64/c64.lib ]; then
    printf 'int main(void) { *(volatile unsigned char *)0xC0C0 = 0xA5; for (;;) {} }\n' > $T/mark.c
    ./bin/cc45 --target=c64 $T/mark.c -o $T/mark.prg >/dev/null 2>&1
    python3 src/test/u64_mock.py --mmemu "$MMEMU" --refuse-uploads > $T/mock.log 2>&1 &
    MOCK=$!
    for i in $(seq 100); do grep -q 'listening on' $T/mock.log && break; sleep 0.1; done
    MP=$(sed -n 's/^listening on //p' $T/mock.log)
    peek() {   # address length: the bytes in hex
        python3 -c "import urllib.request,sys; print(urllib.request.urlopen('http://127.0.0.1:$MP/v1/machine:readmem?address=$1&length=$2').read().hex())"
    }
    if [ -n "$MP" ] && [ -s $T/mark.prg ]; then
        if "$D45" u64 -i 127.0.0.1:$MP $T/mark.prg > $T/out 2>&1 && grep -q "by DMA" $T/out; then
            got=""
            for i in $(seq 50); do got=$(peek C0C0 1); [ "$got" = "a5" ] && break; sleep 0.2; done
            [ "$got" = "a5" ] && pass "u64: uploads refused: the PRG run by DMA" || fail "u64 by DMA: the program did not run (\$C0C0 $got)"
        else
            fail "u64 with uploads refused: $(head -c 300 $T/out)"
        fi
        if "$D45" u64 -i 127.0.0.1:$MP --no-run $T/mark.prg > $T/out 2>&1; then
            n=$(($(stat -c %s $T/mark.prg) - 2))
            want=$(tail -c +3 $T/mark.prg | head -c 16 | od -An -tx1 | tr -d ' \n')
            endlo=$(printf '%02x' $(( (0x0801 + n) & 255 ))); endhi=$(printf '%02x' $(( (0x0801 + n) >> 8 )))
            [ "$(peek 0801 16)" = "$want" ] && [ "$(peek 002D 6)" = "$endlo$endhi$endlo$endhi$endlo$endhi" ] &&
                pass "u64: uploads refused: --no-run loads by DMA (BASIC's pointers set)" ||
                fail "u64 --no-run by DMA: \$0801 $(peek 0801 16) (want $want), \$2D $(peek 002D 6)"
        else
            fail "u64 --no-run with uploads refused: $(head -c 300 $T/out)"
        fi
        printf 'PSID' > $T/x.sid
        if "$D45" u64 -i 127.0.0.1:$MP $T/x.sid > $T/out 2>&1; then fail "u64: a refused SID upload reported as played"
        elif grep -q "refuses uploads" $T/out && grep -q "power-cycle" $T/out; then pass "u64: a refused SID upload: the error says why"
        else fail "u64 refused SID: $(cat $T/out)"; fi
    else
        fail "u64 with uploads refused: the mock did not start ($(cat $T/mock.log))"
    fi
    kill $MOCK 2>/dev/null; wait $MOCK 2>/dev/null
else
    echo "SKIP: u64 with uploads refused (no mmemu-cli, or no lib/build/c64)"
fi

# u64 --poke / --wait-mem / --peek (#1423) against the mock, then
# run_c64_cases.py --c64u (the C64 hardware runner's path: load, $A55A at
# the exit status, RUN typed, the waits, the results read) on two cases
if [ -n "$MMEMU" ] && [ -f lib/build/c64/c64.lib ]; then
    python3 src/test/u64_mock.py --mmemu "$MMEMU" > $T/mock.log 2>&1 &
    MOCK=$!
    for i in $(seq 100); do grep -q 'listening on' $T/mock.log && break; sleep 0.1; done
    MP=$(sed -n 's/^listening on //p' $T/mock.log)
    if [ -n "$MP" ]; then
        H=127.0.0.1:$MP
        if "$D45" u64 -i $H --poke 03FC 'A5 5A' > $T/out 2>&1 && [ "$("$D45" u64 -i $H --peek '$03FC' 2)" = "A5 5A" ]; then
            pass "u64 --poke, --peek: the bytes written and read back"
        else
            fail "u64 --poke/--peek: $(head -c 300 $T/out)"
        fi
        "$D45" u64 -i $H --wait-mem 03FC A55A --timeout 5 > $T/out 2>&1 && w1=$? || w1=$?
        "$D45" u64 -i $H --wait-mem 03FC '!A55A' --timeout 2 > $T/out2 2>&1 && w2=$? || w2=$?
        [ $w1 = 0 ] && [ $w2 = 124 ] && grep -q "still A5 5A after 2 s" $T/out2 &&
            pass "u64 --wait-mem: met at once; !HEX times out (124) while the bytes stay" ||
            fail "u64 --wait-mem: $w1 $w2 $(cat $T/out $T/out2 | head -c 300)"
        mkdir -p $T/c64u
        printf 'test_a | src/test-resources/test_c64_zpvars.c | | C0C0 | 4 | 01 01 01 AA\ntest_b | src/test-resources/test_c64_zpvars.c | | C0C0 | 4 | 01 01 01 AB\n' > $T/c64u/cases.txt
        : > $T/c64u/empty.txt
        python3 src/test/run_c64_cases.py $T/c64u/empty.txt --c64u $H --out $T/c64u --extra $T/c64u/cases.txt > $T/out 2>&1
        grep -q "1 passed, 1 failed" $T/out && grep -q "FAIL (run): test_b: got 01 01 01 AA, want 01 01 01 AB" $T/out &&
            pass "run_c64_cases.py --c64u: a case run and checked on the (mock) Ultimate" ||
            fail "run_c64_cases.py --c64u: $(head -c 400 $T/out)"
    else
        fail "u64 memory: the mock did not start ($(cat $T/mock.log))"
    fi
    kill $MOCK 2>/dev/null; wait $MOCK 2>/dev/null
fi

# u64's PRG upload deleted from the Ultimate's /Temp afterwards (each POST
# body stays there, firmware 3.14; about 300 and uploads are refused): the
# mock's FTP server (--ftp) and /Temp; --keep-temp leaves it
if [ -n "$MMEMU" ] && [ -s $T/mark.prg ]; then
    python3 src/test/u64_mock.py --mmemu "$MMEMU" --ftp > $T/mock.log 2>&1 &
    MOCK=$!
    for i in $(seq 100); do grep -q 'listening on' $T/mock.log && break; sleep 0.1; done
    MP=$(sed -n 's/^listening on //p' $T/mock.log)
    FP=$(sed -n 's/^ftp on //p' $T/mock.log)
    temp() { python3 -c "import urllib.request; print(urllib.request.urlopen('http://127.0.0.1:$MP/mock/temp').read().decode().split())"; }
    if [ -n "$MP" ] && [ -n "$FP" ]; then
        if U64_FTP_PORT=$FP "$D45" u64 -i 127.0.0.1:$MP $T/mark.prg > $T/out 2>&1 && [ "$(temp)" = "[]" ]; then
            pass "u64: the PRG's upload deleted from /Temp (FTP)"
        else
            fail "u64 /Temp clean-up: $(temp) $(head -c 300 $T/out)"
        fi
        if U64_FTP_PORT=$FP "$D45" u64 -i 127.0.0.1:$MP --keep-temp $T/mark.prg > $T/out 2>&1 && [ "$(temp)" = "['temp0001']" ]; then
            pass "u64 --keep-temp: the upload left in /Temp"
        else
            fail "u64 --keep-temp: $(temp) $(head -c 300 $T/out)"
        fi
        if U64_FTP_PORT=1 "$D45" u64 -i 127.0.0.1:$MP $T/mark.prg > $T/out 2>&1; then
            pass "u64: no FTP server: the PRG runs all the same"
        else
            fail "u64 without FTP: $(head -c 300 $T/out)"
        fi
    else
        fail "u64 /Temp: the mock did not start ($(cat $T/mock.log))"
    fi
    kill $MOCK 2>/dev/null; wait $MOCK 2>/dev/null
fi

echo ""
echo "deploy45 tests: $passed passed, $failed failed"
[ $failed -eq 0 ]
