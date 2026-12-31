#!/usr/bin/env python3
"""undoc6502.py: the NMOS 6502's stable undocumented instructions, each in
each mode ca45 assembles (--cpu 6510x), run on a C64 and checked (#1334).

It writes a C64 program (ca45 --target=c64, .cpu 6510x) that runs every
case: A, X, Y, the flags and the operand set, one instruction, then A, X,
Y, the flags and the operand's byte stored at $C010 + 5 * case ($C000 = $AA
at the end, $C001/$C002 the count). The expected values are a model of the
NMOS 6502 (decimal mode off) written here.

  undoc6502.py --mmemu                 # on mmemu's C64 (the default)
  undoc6502.py --c64u HOST [--password P]
                                       # on a C64 Ultimate (or an Ultimate 64)
                                       # through its REST API: run_prg, then
                                       # readmem
  undoc6502.py --prg FILE              # only write the program

Exit status 0 when every case gives the model's result. A line per failure:
the case, its inputs, what it gave and what the model gives.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

ZT = 0xFB          # the operand of the zero-page modes
PTR = 0xFC         # (zp,x) and (zp),y: the pointer here
AT = 0xC800        # the operand of the absolute modes
RES = 0xC010
C, Z, I, D, B, U, V, N = 1, 2, 4, 8, 16, 32, 64, 128

MODES = {
    "lax": ["zp", "zp,y", "abs", "abs,y", "(zp,x)", "(zp),y"],
    "sax": ["zp", "zp,y", "abs", "(zp,x)"],
    "nop": ["#", "zp", "zp,x", "abs", "abs,x"],
    "anc": ["#"], "alr": ["#"], "arr": ["#"], "sbx": ["#"],
}
for m in ("slo", "rla", "sre", "rra", "dcp", "isc"):
    MODES[m] = ["zp", "zp,x", "abs", "abs,x", "abs,y", "(zp,x)", "(zp),y"]

# (A, X, Y, operand, carry, V) — the zero-page and immediate forms run them all,
# the other modes the first three (the address is what they test)
VECTORS = [
    (0x00, 0x00, 0x00, 0x00, 0, 0), (0xFF, 0xFF, 0x11, 0xFF, 1, 1), (0x80, 0x7F, 0x22, 0x01, 0, 1),
    (0x7F, 0x80, 0x33, 0x80, 1, 0), (0x5A, 0xC3, 0x44, 0xA5, 1, 0), (0x01, 0x03, 0x55, 0x7F, 0, 0),
    (0xC0, 0xF0, 0x66, 0x40, 1, 1), (0x3C, 0x0F, 0x77, 0xFE, 0, 1), (0x99, 0x66, 0x88, 0x33, 1, 0),
]


def nz(p, v):
    p &= ~(N | Z)
    if v & 0x80:
        p |= N
    if v == 0:
        p |= Z
    return p


def adc(a, m, p):
    c = p & C
    r = a + m + c
    p &= ~(C | V)
    if r > 0xFF:
        p |= C
    if ~(a ^ m) & (a ^ r) & 0x80:
        p |= V
    return r & 0xFF, nz(p, r & 0xFF)


def sbc(a, m, p):
    return adc(a, m ^ 0xFF, p)


def model(op, a, x, y, m, p):
    """(A, X, Y, P, operand byte after) on an NMOS 6502, decimal mode off"""
    if op == "lax":
        return m, m, y, nz(p, m), m
    if op == "sax":
        return a, x, y, p, a & x
    if op == "nop":
        return a, x, y, p, m
    if op == "slo":
        p = (p & ~C) | (C if m & 0x80 else 0)
        m = (m << 1) & 0xFF
        a |= m
        return a, x, y, nz(p, a), m
    if op == "rla":
        c = p & C
        p = (p & ~C) | (C if m & 0x80 else 0)
        m = ((m << 1) | c) & 0xFF
        a &= m
        return a, x, y, nz(p, a), m
    if op == "sre":
        p = (p & ~C) | (m & 1)
        m >>= 1
        a ^= m
        return a, x, y, nz(p, a), m
    if op == "rra":
        c = p & C
        p = (p & ~C) | (m & 1)
        m = (m >> 1) | (c << 7)
        a, p = adc(a, m, p)
        return a, x, y, p, m
    if op == "dcp":
        m = (m - 1) & 0xFF
        p = (p & ~C) | (C if a >= m else 0)
        return a, x, y, nz(p, (a - m) & 0xFF), m
    if op == "isc":
        m = (m + 1) & 0xFF
        a, p = sbc(a, m, p)
        return a, x, y, p, m
    if op == "anc":
        a &= m
        p = nz(p, a)
        p = (p & ~C) | (C if a & 0x80 else 0)
        return a, x, y, p, m
    if op == "alr":
        a &= m
        p = (p & ~C) | (a & 1)
        a >>= 1
        return a, x, y, nz(p, a), m
    if op == "arr":
        a &= m
        a = (a >> 1) | ((p & C) << 7)
        p = nz(p, a)
        p &= ~(C | V)
        if a & 0x40:
            p |= C
        if ((a >> 6) ^ (a >> 5)) & 1:
            p |= V
        return a, x, y, p, m
    if op == "sbx":
        t = a & x
        p = (p & ~C) | (C if t >= m else 0)
        x = (t - m) & 0xFF
        return a, x, y, nz(p, x), m
    raise ValueError(op)


def cases():
    out = []
    for op, modes in MODES.items():
        for mode in modes:
            full = mode in ("zp", "#")
            for v in (VECTORS if full else VECTORS[:3]):
                out.append((op, mode) + v)
    return out


def operand(mode, x, y):
    """(the instruction's operand text, where the operand byte is: an address or None)"""
    if mode == "#":
        return None, None
    if mode == "zp":
        return "$%02X" % ZT, ZT
    if mode == "zp,x":
        return "$%02X,x" % ((ZT - x) & 0xFF), ZT
    if mode == "zp,y":
        return "$%02X,y" % ((ZT - y) & 0xFF), ZT
    if mode == "abs":
        return "$%04X" % AT, AT
    if mode == "abs,x":
        return "$%04X,x" % (AT - x), AT
    if mode == "abs,y":
        return "$%04X,y" % (AT - y), AT
    if mode == "(zp,x)":
        return "($%02X,x)" % ((PTR - x) & 0xFF), AT
    if mode == "(zp),y":
        return "($%02X),y" % PTR, AT
    raise ValueError(mode)


def program(cs):
    L = ["    .cpu 6510x", "    * = $0801", "    .basicUpstart start", "start:", "    sei",
         "    lda #0", "    sta $C000"]
    for i, (op, mode, a, x, y, m, c, v) in enumerate(cs):
        text, at = operand(mode, x, y)
        r = RES + 5 * i
        L.append("; %d: %s %s  A=%02X X=%02X Y=%02X M=%02X C=%d V=%d" % (i, op, mode, a, x, y, m, c, v))
        if mode == "(zp,x)":
            L += ["    lda #<$%04X" % AT, "    sta $%02X" % PTR, "    lda #>$%04X" % AT, "    sta $%02X" % (PTR + 1)]
        if mode == "(zp),y":
            t = AT - y
            L += ["    lda #<$%04X" % t, "    sta $%02X" % PTR, "    lda #>$%04X" % t, "    sta $%02X" % (PTR + 1)]
        if at is not None:
            L += ["    lda #$%02X" % m, "    sta $%04X" % at]
        p = I | U | (C if c else 0) | (V if v else 0)
        L += ["    ldx #$%02X" % x, "    ldy #$%02X" % y, "    lda #$%02X" % p, "    pha",
              "    lda #$%02X" % a, "    plp"]
        L.append("    %s #$%02X" % (op, m) if mode == "#" else "    %s %s" % (op, text))
        L += ["    php", "    sta $%04X" % r, "    stx $%04X" % (r + 1), "    sty $%04X" % (r + 2),
              "    pla", "    sta $%04X" % (r + 3)]
        L += ["    lda $%04X" % at if at is not None else "    lda #$%02X" % m, "    sta $%04X" % (r + 4)]
    L += ["    lda #<%d" % len(cs), "    sta $C001", "    lda #>%d" % len(cs), "    sta $C002",
          "    lda #$AA", "    sta $C000", "    cli", "    rts"]
    return "\n".join(L) + "\n"


def build(cs, prg):
    src = prg[:-4] + ".s"
    open(src, "w").write(program(cs))
    r = subprocess.run([os.path.join(ROOT, "bin", "ca45"), "--target=c64", src, "-o", prg],
                       capture_output=True, text=True)
    if r.returncode != 0 or not os.path.exists(prg):
        sys.exit("ca45 failed:\n" + r.stdout + r.stderr)


def run_mmemu(prg, mmemu):
    dump = prg[:-4] + ".mem"
    if os.path.exists(dump):
        os.remove(dump)
    subprocess.run([mmemu, "-m", "c64", "-i", prg, "--run", "--speed", "max", "--steps", "20000000",
                    "--dumpmem", dump], stdin=subprocess.DEVNULL, capture_output=True, timeout=120)
    if not os.path.exists(dump):
        sys.exit("mmemu gave no memory dump")
    return open(dump, "rb").read()[0xC000:0xD000]


def run_c64u(prg, host, password):
    hdr = {"X-Password": password} if password else {}
    req = urllib.request.Request("http://%s/v1/runners:run_prg" % host, data=open(prg, "rb").read(),
                                 method="POST", headers=dict(hdr, **{"Content-Type": "application/octet-stream"}))
    urllib.request.urlopen(req, timeout=30).read()
    mem = b""
    for _ in range(20):
        time.sleep(1)
        req = urllib.request.Request("http://%s/v1/machine:readmem?address=C000&length=4096" % host, headers=hdr)
        mem = urllib.request.urlopen(req, timeout=30).read()
        if mem[:1] == b"\xAA":
            break
    return mem


def flags(p):
    return "".join(ch if p & bit else "." for ch, bit in zip("NV-BDIZC", (N, V, U, B, D, I, Z, C)))


def check(cs, mem):
    if mem[:1] != b"\xAA":
        print("the program did not finish ($C000 = %s)" % (mem[:1].hex() or "nothing"))
        return 1
    if mem[1] | mem[2] << 8 != len(cs):
        print("the program ran %d cases, not %d" % (mem[1] | mem[2] << 8, len(cs)))
        return 1
    bad = 0
    for i, (op, mode, a, x, y, m, c, v) in enumerate(cs):
        p = I | U | (C if c else 0) | (V if v else 0)
        want = model(op, a, x, y, m, p)
        want = want[:3] + (want[3] | B | U,) + want[4:]   # (php pushes B and bit 5 set)
        got = tuple(mem[RES - 0xC000 + 5 * i:RES - 0xC000 + 5 * i + 5])
        if got != want:
            bad += 1
            print("FAIL %s %-6s A=%02X X=%02X Y=%02X M=%02X C=%d V=%d: got A=%02X X=%02X Y=%02X P=%s M=%02X,"
                  " want A=%02X X=%02X Y=%02X P=%s M=%02X" % ((op, mode, a, x, y, m, c, v) + got[:3] +
                  (flags(got[3]), got[4]) + want[:3] + (flags(want[3]), want[4])))
    ops = len(MODES)
    forms = sum(len(v) for v in MODES.values())
    print("%d of %d cases as the model (%d instructions, %d opcodes)" % (len(cs) - bad, len(cs), ops, forms))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mmemu", nargs="?", const=shutil.which("mmemu-cli") or "mmemu-cli",
                    help="run on mmemu's C64 (the default)")
    ap.add_argument("--c64u", metavar="HOST", help="run on a C64 Ultimate through its REST API")
    ap.add_argument("--password", default=os.environ.get("C64U_PASSWORD", ""),
                    help="the Ultimate's network password (or C64U_PASSWORD)")
    ap.add_argument("--prg", help="write the program here (and with neither --mmemu nor --c64u, stop)")
    args = ap.parse_args()
    cs = cases()
    d = tempfile.mkdtemp(prefix="undoc6502-")
    prg = args.prg or os.path.join(d, "undoc.prg")
    build(cs, prg)
    if args.prg and not args.mmemu and not args.c64u:
        print("%s: %d cases" % (prg, len(cs)))
        return 0
    if args.c64u:
        mem = run_c64u(prg, args.c64u, args.password)
    else:
        mem = run_mmemu(prg, args.mmemu or shutil.which("mmemu-cli") or "mmemu-cli")
    return check(cs, mem)


if __name__ == "__main__":
    sys.exit(main())
