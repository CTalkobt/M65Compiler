#!/usr/bin/env python3
"""The xemu suite's programs on a C64 (cc45 --target=c64, mmemu's C64).

Reads test_xemu.sh's case list (XEMU_CASE_LIST: each case's compile and run
arguments), builds each case a C64 can run -- one C file, the ZP convention,
no disk, no MEGA65 assembly beside it -- with cc45 --target=c64 and runs it
on mmemu (until BASIC's READY.), then compares the bytes the case expects at
its address in the memory dump, as test_xemu.sh does on xemu.

usage: run_c64_cases.py CASE_LIST [--jobs N] [--only NAME,...] [--out DIR]
       [--known-failures FILE] [--verbose]

Prints PASS / FAIL / SKIP counts and a line per failure (compile: the first
error cc45 printed; run: the bytes found). With --known-failures, a failure
the file names (one case name a line, # comments) is counted apart and does
not fail the run; a listed case that passes is reported so the list is kept
short. Exit status 1 when any other case fails.
"""
import argparse
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CC45 = os.path.join(ROOT, "bin", "cc45")
MMEMU = shutil.which("mmemu-cli") or os.path.expanduser("~/.local/bin/mmemu-cli")
# mmemu's wall-clock limit per case (C64_CASE_TIMEOUT seconds, default 400;
# the step count is the real bound, this catches a hang: CI raises it)
RUN_TIMEOUT = int(os.environ.get("C64_CASE_TIMEOUT", "400"))
# cc45 reads ~/.config/m65/cc45.conf (a user's own defaults, e.g. -O1): the
# cases are compiled with an empty HOME, so they test cc45's own defaults
# wherever they run (mmemu keeps the real HOME: its ROMs are found there)
CC45_HOME = os.path.join(ROOT, "build", "test", "c64", "home")
CC45_ENV = dict(os.environ, HOME=CC45_HOME)


def cases(path):
    """(name, src, flags, addr, count, expected) for each case a C64 can run, or (name, None, why)."""
    out = []
    seen = set()
    pending = {}   # a compile_link_test's arguments by the program it makes (its run_xemu_test follows)
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            parts = line.rstrip("\n").split("\x1f")
            kind, args = parts[0], parts[1:]
            if kind == "C":
                if len(args) >= 2:
                    pending[args[1]] = args
                continue
            if kind == "X":
                if "--" not in args:
                    continue
                k = args.index("--")
                cargs, rargs = args[1:k], args[k + 1:]
            elif kind == "R":
                rargs = args
                cargs = pending.pop(args[1], None) if len(args) > 1 else None
                if cargs is None:
                    continue   # (a program the script built itself: not a single C file)
            else:
                continue
            if len(rargs) < 5 or len(cargs) < 2:
                continue
            name, _prg, addr, count, expected = rargs[:5]
            src = cargs[0]
            # (two programs of one name, test_bool.c and test_bool_xemu.c:
            # the later one's name with its source's)
            if name in seen:
                name += "@" + os.path.basename(src)
            seen.add(name)
            flags = cargs[2] if len(cargs) > 2 else ""
            extra = cargs[3] if len(cargs) > 3 else ""
            why = None
            if len(rargs) > 5:
                why = "xemu options " + " ".join(rargs[5:])
            elif not src.endswith(".c"):
                why = "not one C file"
            elif extra.strip():
                why = "more files: " + extra
            if why:
                out.append((name, None, why))
                continue
            try:
                n = int(count)
            except ValueError:
                out.append((name, None, "count " + count))
                continue
            out.append((name, src, flags, addr, n, expected, ""))
    return out


def extra_cases(path):
    """The C64's own cases (src/test/c64_cases.txt): name | source | flags | address | count | expected
    [| machine: c64u and its monitor commands, ';' between them]."""
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#")[0].strip()
            if not line:
                continue
            f = [x.strip() for x in line.split("|")]
            name, src, flags, addr, count, expected = f[:6]
            out.append((name, src, flags, addr, int(count), expected, f[6] if len(f) > 6 else ""))
    return out


def run_case(c, outdir, cflags=""):
    name, src, flags, addr, count, expected, machine = c
    d = os.path.join(outdir, name)
    os.makedirs(d, exist_ok=True)
    prg = os.path.join(d, "t.prg")
    dump = os.path.join(d, "t.dump")
    for p in (prg, dump):
        if os.path.exists(p):
            os.remove(p)
    argv = [CC45, "--target=c64"] + flags.split() + cflags.split() + [os.path.join(ROOT, src), "-o", prg]
    try:
        r = subprocess.run(argv, cwd=ROOT, env=CC45_ENV, capture_output=True, text=True, timeout=180)
    except subprocess.TimeoutExpired:
        return name, "compile", "cc45 timed out"
    if r.returncode != 0 or not os.path.exists(prg):
        msg = ""
        for l in (r.stderr + r.stdout).splitlines():
            if "error" in l and "work in progress" not in l:
                msg = l.strip()
                break
        return name, "compile", msg or ("cc45 exit %d" % r.returncode)
    # (500M steps, about 80 s: the 6502's software multiplies and divisions
    # make the longest cases 5-6 times the MEGA65's instruction count; mmemu
    # stops when the program returns)
    try:
        if machine:
            # (a C64 Ultimate: its monitor commands first, e.g. "sids
            # ultisid2addr $D420"; then the program RUN from READY)
            m = [x.strip() for x in machine.split(";")]
            script = "".join(x + "\n" for x in m[1:])
            script += "ready\nload %s\ntype RUN\\n\nrun ready 500000000\nsave %s $0000 $FFFF\nquit\n" % (prg, dump)
            subprocess.run([MMEMU, "-m", m[0], "--speed", "max"], input=script, text=True,
                           capture_output=True, timeout=RUN_TIMEOUT)
        else:
            subprocess.run([MMEMU, "-m", "c64", "-i", prg, "--run", "--speed", "max", "--steps", "500000000",
                            "--dumpmem", dump], stdin=subprocess.DEVNULL, capture_output=True, timeout=RUN_TIMEOUT)
    except subprocess.TimeoutExpired:
        return name, "run", "mmemu timed out"
    if not os.path.exists(dump):
        return name, "run", "no memory dump"
    with open(dump, "rb") as f:
        mem = f.read()
    a = int(addr, 16)
    if a == 0x00FD:   # (the MEGA65's exit status, $FD/$FE; crt0_c64 keeps it at $03FC: the KERNAL's $FD)
        a = 0x03FC
    got = " ".join("%02X" % b for b in mem[a:a + count])
    want = " ".join(x.upper() for x in expected.split())
    if got == want:
        return name, "pass", ""
    status = mem[0x03FC] | mem[0x03FD] << 8 if len(mem) > 0x03FD else -1
    return name, "run", "got %s, want %s (exit status $%04X)" % (got, want, status)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("caselist")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--only", default="")
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "test", "c64"))
    ap.add_argument("--known-failures", default="")
    ap.add_argument("--extra", default="", help="the C64's own cases (c64_cases.txt)")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--cflags", default="", help="more cc45 options for every case (-fundocumented, #1241)")
    a = ap.parse_args()
    if not os.path.exists(MMEMU):
        print("SKIP: the C64 cases (mmemu-cli not installed)")
        return 0
    all_cases = cases(a.caselist)
    if a.extra:
        all_cases += extra_cases(a.extra)
    only = set(x for x in a.only.split(",") if x)
    if only:
        all_cases = [c for c in all_cases if c[0] in only]
    known = set()
    if a.known_failures and os.path.exists(a.known_failures):
        with open(a.known_failures) as f:
            known = set(l.split("#")[0].strip() for l in f if l.split("#")[0].strip())
    runnable = [c for c in all_cases if c[1] is not None]
    skipped = [c for c in all_cases if c[1] is None]
    res = []
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for r in ex.map(lambda c: run_case(c, a.out, a.cflags), runnable):
            res.append(r)
            if a.verbose:
                print("%s: %s %s" % (r[1].upper(), r[0], r[2]), flush=True)
    passed = [r for r in res if r[1] == "pass"]
    failed = [r for r in res if r[1] != "pass" and r[0] not in known]
    knownf = [r for r in res if r[1] != "pass" and r[0] in known]
    fixed = [r for r in passed if r[0] in known]
    for r in sorted(failed):
        print("FAIL (%s): %s: %s" % (r[1], r[0], r[2]))
    for r in sorted(fixed):
        print("NOTE: %s passes now: take it out of the known failures" % r[0])
    print("C64 cases: %d passed, %d failed, %d known failures, %d skipped (of %d)" %
          (len(passed), len(failed), len(knownf), len(skipped), len(all_cases)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
