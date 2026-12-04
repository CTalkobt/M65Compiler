#!/usr/bin/env python3
"""gen_vt100_test.py — recorded terminal sessions for test_vt100_rec_xemu.c (#913)

  gen_vt100_test.py record   each program run in an 80x25 tmux pane (TERM=xterm)
                             in the OpenSSH test container (cc45-sshd, see
                             src/test/hw/ssh_hw.c; apk add vim nano tmux), keys
                             typed into it: what it sent (tmux pipe-pane) kept
                             in src/test-resources/vt100_rec/<name>.bin, the
                             screen tmux shows for it (capture-pane -e) in
                             <name>.ref
  gen_vt100_test.py gen      src/test-resources/vt100_rec.h from them: each
                             stream, the screen codes <vt100.h> shows for the
                             screen tmux has, and a sum of the colours of the
                             cells that are not spaces

tmux is the reference terminal. The programs work on files of their own in
the container, so the recordings hold nothing from the machine that made them.
"""
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
RES = os.path.join(HERE, "..", "test-resources")
REC = os.path.join(RES, "vt100_rec")
COLS, ROWS = 80, 25

# name: (shell command, [(seconds before, keys)], seconds after the last key)
SESSIONS = {
    "ls": ("ls --color=always -l /etc /usr/bin | head -40", [], 1.0),
    "vi": ("seq 1 200 | sed 's/^/line /' > /tmp/v.txt; vi /tmp/v.txt",
           [(1.0, b"50G"), (0.5, b"ddkk"), (0.5, b"Oinserted\x1b"), (0.5, b"\x02")], 1.0),
    "vim": ("seq 1 200 | sed 's/^/vim line /' > /tmp/m.txt; vim -u NONE -N -i NONE /tmp/m.txt",
            [(1.5, b"30G"), (0.5, b"dd"), (0.5, b"Onew line\x1b"), (0.5, b"\x05\x05\x05"), (0.5, b"\x19"),
             (0.5, b"3J"), (0.5, b":set number\r")], 1.0),
    "nano": ("seq 1 100 | sed 's/^/nano /' > /tmp/n.txt; nano /tmp/n.txt",
             [(1.5, b"\x1b[B" * 30), (0.5, b"\x0b"), (0.5, b"typed "), (0.5, b"\x1b[A" * 28)], 1.0),
    "less": ("seq 1 300 | less", [(1.0, b" "), (0.5, b" "), (0.5, b"b"), (0.5, b"k")], 1.0),
}


def sh(cmd):
    return subprocess.run(["docker", "exec", "cc45-sshd", "sh", "-c", cmd], check=True, capture_output=True).stdout


def sh_quote(s):
    return "'" + s.replace("'", "'\\''") + "'"


def record(name, cmd, keys, tail):
    sh("tmux kill-server 2>/dev/null; rm -f /tmp/raw; true")
    # the program starts after pipe-pane has started
    inner = "sleep 0.5; %s; sleep 600" % cmd
    sh("tmux new-session -d -s t -x %d -y %d %s" %
       (COLS, ROWS, sh_quote("env TERM=xterm LANG=C sh -c " + sh_quote(inner))))
    sh("tmux pipe-pane -t t -o 'cat > /tmp/raw'")
    for delay, k in keys:
        time.sleep(delay)
        sh("tmux send-keys -t t -H " + " ".join("%02x" % b for b in k))
    time.sleep(tail + 0.5)
    ref = sh("tmux capture-pane -t t -p -e -N")
    sh("tmux pipe-pane -t t; sleep 0.2")
    raw = sh("cat /tmp/raw")
    sh("tmux kill-server; true")
    os.makedirs(REC, exist_ok=True)
    open(os.path.join(REC, name + ".bin"), "wb").write(raw)
    open(os.path.join(REC, name + ".ref"), "wb").write(ref)
    print("%s: %d bytes" % (name, len(raw)))


# what <vt100.h> shows: ASCII $40-$7E (lower-case set), the line drawing
ASCII = [0x00] + list(range(0x41, 0x5B)) + [0x1B, 0x1C, 0x1D, 0x1E, 0x64, 0x27] + list(range(0x01, 0x1B)) + \
    [0x28, 0x5D, 0x29, 0x2D]
LINES = {"┘": 0x7D, "┐": 0x6E, "┌": 0x70, "└": 0x6D, "┼": 0x5B, "─": 0x40, "├": 0x6B, "┤": 0x73, "┴": 0x71,
         "┬": 0x72, "│": 0x5D, "▒": 0x66}
DEC = dict(zip("jklmnqtuvwxa", "┘┐┌└┼─├┤┴┬│▒"))
# ANSI colours as the screen's (vt100.c's ansi[]); the default 15
ANSI = [11, 2, 5, 8, 6, 4, 3, 15, 12, 10, 13, 7, 14, 4, 3, 1]


def code(ch):
    if ch in LINES:
        return LINES[ch]
    o = ord(ch) if len(ch) == 1 else 0x3F
    if o < 0x20 or o > 0x7E:
        return 0x3F
    return o if o < 0x40 else ASCII[o - 0x40]


def sgr(ps, st):
    fg, at, rev = st
    j = 0
    while j < len(ps):
        p = ps[j]
        if p == 0:
            fg, at, rev = 15, 0, False
        elif p == 1:
            at |= 0x40
        elif p == 4:
            at |= 0x80
        elif p == 5:
            at |= 0x10
        elif p == 7:
            rev = True
        elif p == 22:
            at &= ~0x40
        elif p == 24:
            at &= ~0x80
        elif p == 25:
            at &= ~0x10
        elif p == 27:
            rev = False
        elif 30 <= p <= 37:
            fg = ANSI[p - 30]
        elif p == 39:
            fg = 15
        elif 90 <= p <= 97:
            fg = ANSI[p - 90 + 8]
        elif p in (38, 48):
            if j + 1 < len(ps) and ps[j + 1] == 5:
                if p == 38 and j + 2 < len(ps) and ps[j + 2] < 16:
                    fg = ANSI[ps[j + 2]]
                j += 2
            elif j + 1 < len(ps) and ps[j + 1] == 2:
                j += 4
        j += 1
    return fg, at, rev


def parse_ref(text):
    """capture-pane -e's lines as rows of (character, colour byte, reverse)"""
    rows = []
    st = (15, 0, False)
    for line in text.split("\n")[:ROWS]:
        cells = []
        dec = False
        i = 0
        while i < len(line):
            m = re.match(r"\x1b\[([0-9;:]*)m", line[i:])
            if m:
                st = sgr([int(p) if p else 0 for p in m.group(1).replace(":", ";").split(";")], st)
                i += m.end()
                continue
            m = re.match(r"\x1b\(([0B])", line[i:])
            if m:
                dec = m.group(1) == "0"
                i += m.end()
                continue
            ch = line[i]
            if dec and ch in DEC:
                ch = DEC[ch]
            cells.append((ch, st[0] | st[1], st[2]))
            i += 1
        cells = cells[:COLS] + [(" ", 15, False)] * (COLS - len(cells))
        rows.append(cells)
    while len(rows) < ROWS:
        rows.append([(" ", 15, False)] * COLS)
    return rows


def gen():
    out = ["/* vt100_rec.h — generated by src/test/gen_vt100_test.py gen: do not edit */"]
    for name in SESSIONS:
        data = open(os.path.join(REC, name + ".bin"), "rb").read()
        ref = open(os.path.join(REC, name + ".ref"), "rb").read().decode("utf-8", "replace")
        codes = []
        csum = 0
        for y, row in enumerate(parse_ref(ref)):
            for x, (ch, col, rev) in enumerate(row):
                v = code(ch) | (0x80 if rev else 0)
                codes.append(v)
                if v != 0x20:
                    csum = (csum * 31 + col + y * COLS + x) & 0xFFFF
        out.append("static const unsigned char rec_%s[%d] = {" % (name, len(data)))
        for i in range(0, len(data), 20):
            out.append("    " + ", ".join("0x%02X" % b for b in data[i:i + 20]) + ",")
        out.append("};")
        out.append("static const unsigned char scr_%s[%d] = {" % (name, len(codes)))
        for i in range(0, len(codes), 20):
            out.append("    " + ", ".join("0x%02X" % b for b in codes[i:i + 20]) + ",")
        out.append("};")
        out.append("#define SUM_%s 0x%04X" % (name.upper(), csum))
        print("%s: %d bytes" % (name, len(data)))
    with open(os.path.join(RES, "vt100_rec.h"), "w") as f:
        f.write("\n".join(out) + "\n")


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "record":
        for n, (c, k, t) in SESSIONS.items():
            record(n, c, k, t)
    elif len(sys.argv) > 1 and sys.argv[1] == "gen":
        gen()
    else:
        print(__doc__)
