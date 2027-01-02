#!/usr/bin/env python3
"""run_bench.py — the 6502 C compiler benchmarks (c-bench-64, after gglabs'
bench8) built with cc45 and run in xemu, beside the published results of
cc65, llvm-mos, Oscar64, sdcc, vbcc and Calypsi (#129).

The suite's sources are not in this repository (they have no licence):
they are downloaded, at a pinned commit, into build/bench/. cc45's harness
(main45.c, out45.c here) replaces the suite's main.c, cia_timer.c and out.c.

  python3 src/bench/run_bench.py                 # all, at 1 MHz, -O2 -ffunction-sections
  python3 src/bench/run_bench.py --speed 40 pi crc8
  python3 src/bench/run_bench.py --cflags "-O3" --json out.json
  python3 src/bench/run_bench.py --target c64    # cc45 --target=c64 on mmemu's C64
  python3 src/bench/run_bench.py --target c64 --cflags "-O2 -fundocumented"
  python3 src/bench/run_bench.py --compiler cc65 --cc65 ~/cc65   # the others, same harness (#1426)

See doc/architecture/benchmarks.md.
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import urllib.request
import zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HERE = os.path.dirname(os.path.abspath(__file__))

SUITE_COMMIT = "17f7ca21ac5b3f6602c12fbddc4250302761dd1e"
SUITE_SHA256 = "7bab1925c935a8d387a2f4cb6e84a2bfad3315f9ddc2083289367c0c0be4c916"
SUITE_URL = "https://codeload.github.com/thred/c-bench-64/tar.gz/" + SUITE_COMMIT

# name in the results: the source file
BENCHMARKS = {
    "aes256": "aes256.c", "crc8": "crc8.c", "crc16": "crc16.c", "crc32": "crc32.c",
    "dhrystone": "dhrystone.c", "fact": "fact.c", "pi": "pi.c", "pow": "pow.c",
    "puff2": "puff2.c", "sieve": "sieve.c", "sieve_bit": "sieve_bit.c",
}
# the ones that read the KERNAL at $E000 (the C64's in the published runs)
KERNAL_READERS = {"aes256", "crc8", "crc16", "crc32"}
COMPILERS = ["cc65", "llvm", "o64", "sdcc", "vbcc", "calypsi"]
CIA_HZ = 1000000.0   # CIA 2 timer A counts phi2: 1 MHz on the MEGA65
C64_HZ = 985248.0    # and on a PAL C64 (mmemu's), its clock

# --compiler: the other compilers on the same harness and C64 (#1426). Their
# default options are the suite's performance builds; -D as in its Makefiles.
# Each program is kept below $C000 (the results at $C0C0, the text at $C100).
OTHERS = {
    "cc65": {"cflags": "-Oisr --static-locals",
             "defs": ["CC65", "__FLOAT_MISSING", "__MATHH_MISSING", "__LDIV_MISSING"]},
    "llvm-mos": {"cflags": "-O2 -flto -fnonreentrant", "defs": ["LLVM", "__MATHH_MISSING"]},
    "oscar64": {"cflags": "-O3", "defs": ["OSCAR64"]},
    "kickc": {"cflags": "", "defs": ["KICKC"]},
}
# their columns in c-bench-64's published results
PUBLISHED = {"cc65": "cc65", "llvm-mos": "llvm", "oscar64": "o64"}
# what they cannot build: no float (cc65, KickC)
UNSUPPORTED = {"cc65": {"pow"}, "kickc": {"pow"}}

# KickC's workarounds, in its private copy of the suite (build_other): each
# (file, the suite's text, what KickC gets), the new text an #ifdef KICKC
# with the suite's own under #else; the suite's code is standard C that KickC
# 0.8.6 rejects, the reason beside each. Only those that get a benchmark built:
# the others stop at what would need their code rewritten (doc/architecture/benchmarks.md)
def kickc_ifdef(fix, orig, why):
    return "#ifdef KICKC /* workaround: %s */\n%s\n#else\n%s\n#endif" % (why, fix, orig)


KICKC_FIXES = [
    # the suite's KICKC branch uses the '>x' high-byte operator KickC has dropped
    ("crc16.c", "#ifdef KICKC\n        > crc = > crc ^ extract;\n#else",
     "#ifdef KICKC /* workaround: KickC 0.8.6 has BYTE1(), not '>x' */\n"
     "        BYTE1(crc) = BYTE1(crc) ^ extract;\n#else"),
]
for _n in ("sieve.c", "sieve_bit.c"):
    # KickC has no code for an unsigned int made a long argument, however it is
    # written: out45.c's print_uint (KickC's only) prints it
    KICKC_FIXES.append((_n, '#include "out.h"\n',
                        '#include "out.h"\n#ifdef KICKC /* workaround: out45.c\'s, for KickC */\n'
                        'void print_uint(unsigned int n, int padLength);\n#endif\n'))
    KICKC_FIXES.append((_n, "    print_int(prime_count, 0);",
                        kickc_ifdef("    print_uint(prime_count, 0);", "    print_int(prime_count, 0);",
                                    "no unsigned int to long argument")))

RESULT_ADDR = 0xC0C0
LOG_ADDR = 0xC100


def fail(msg):
    sys.stderr.write("run_bench: " + msg + "\n")
    sys.exit(1)


def fetch_suite(work):
    """The suite at the pinned commit, unpacked under work/; its directory."""
    top = os.path.join(work, "c-bench-64-" + SUITE_COMMIT)
    if os.path.isdir(os.path.join(top, "benchmarks", "src")):
        return top
    os.makedirs(work, exist_ok=True)
    tgz = os.path.join(work, "c-bench-64-" + SUITE_COMMIT[:12] + ".tar.gz")
    if not os.path.exists(tgz):
        print("Downloading c-bench-64 " + SUITE_COMMIT[:12] + " ...", flush=True)
        try:
            with urllib.request.urlopen(SUITE_URL, timeout=120) as r, open(tgz + ".part", "wb") as f:
                shutil.copyfileobj(r, f)
        except Exception as e:
            fail("could not download %s: %s" % (SUITE_URL, e))
        os.replace(tgz + ".part", tgz)
    h = hashlib.sha256(open(tgz, "rb").read()).hexdigest()
    if h != SUITE_SHA256:
        os.remove(tgz)
        fail("%s: sha256 %s, expected %s (removed; run again)" % (tgz, h, SUITE_SHA256))
    with tarfile.open(tgz) as t:
        for m in t.getmembers():
            p = os.path.normpath(m.name)
            if p.startswith("..") or os.path.isabs(p) or not (m.isfile() or m.isdir()):
                fail("unexpected member in the archive: " + m.name)
        t.extractall(work)
    return top


def find_rom(arg):
    cands = [arg] if arg else []
    cands += [os.environ.get("MEGA65_ROM", ""), "/rom/MEGA65.ROM",
              os.path.expanduser("~/.local/share/xemu-lgb/mega65/MEGA65.ROM")]
    for c in cands:
        if c and os.path.isfile(c):
            return c
    return None


# --- the expected results of the KERNAL readers, from the bytes at $E000 ---

def crc8(d):
    crc = 0
    for b in d:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1D) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def crc16(d):
    crc = 0
    for b in d:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def crc32_cksum(d):
    crc = 0
    for b in d:
        crc ^= b << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc ^ 0xFFFFFFFF


AES_KEY = "603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"
AES_IV = "000102030405060708090a0b0c0d0e0f"


def aes_expected(d):
    """aes256.c: the 8 KB encrypted (AES-256-CBC), then its CRC-32/CKSUM; None without openssl"""
    if not shutil.which("openssl"):
        return None
    r = subprocess.run(["openssl", "enc", "-aes-256-cbc", "-nopad", "-K", AES_KEY, "-iv", AES_IV],
                       input=d, capture_output=True)
    if r.returncode != 0 or len(r.stdout) != len(d):
        return None
    return crc32_cksum(r.stdout)


def kernal_expected(name, kernal, ram):
    """(the text benchmark_check prints before the value, the value as it prints it);
    aes256 copies $E000 with memcpy, which is a DMA copy: the RAM there, not the ROM"""
    if name == "crc8":
        return "CRC8=", "%02X" % crc8(kernal)
    if name == "crc16":
        return "CRC16=", "%04X" % crc16(kernal)
    if name == "crc32":
        return "CRC32=", "%08X" % crc32_cksum(kernal)
    v = aes_expected(ram)
    return "CRC32=", (None if v is None else "%08X" % v)


def printed_value(log, prefix):
    i = log.find(prefix)
    if i < 0:
        return None
    j = i + len(prefix)
    k = j
    while k < len(log) and log[k] in "0123456789ABCDEF":
        k += 1
    return log[j:k]


def screencodes(b):
    """KickC's strings are screen codes (its default encoding), lower case first"""
    out = []
    for c in b:
        if 0x01 <= c <= 0x1A:
            out.append(chr(c + 0x60))
        elif 0x41 <= c <= 0x5A:
            out.append(chr(c))
        elif c == 0x1B:
            out.append("[")
        elif c == 0x1D:
            out.append("]")
        elif 0x20 <= c <= 0x3F:
            out.append(chr(c))
        else:
            out.append("?")
    return "".join(out)


def petscii(b):
    """the text the benchmark printed (cc45's strings are PETSCII) as ASCII"""
    out = []
    for c in b:
        if 0xC1 <= c <= 0xDA:
            out.append(chr(c - 0x80))          # upper case
        elif 0x41 <= c <= 0x5A:
            out.append(chr(c + 0x20))          # lower case
        elif c == 0x0D:
            out.append("\n")
        elif 0x20 <= c < 0x7F:
            out.append(chr(c))
        else:
            out.append("?")
    return "".join(out)


def run(cmd, cwd=None, timeout=None):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=timeout)


def tool(path, *rel):
    """path (a directory: path/rel; a file: itself), or rel's last part on PATH"""
    if path:
        p = os.path.join(os.path.expanduser(path), *rel) if os.path.isdir(os.path.expanduser(path)) else path
        return p if os.path.isfile(p) else None
    return shutil.which(rel[-1])


def find_tool(args):
    """the other compiler's program (kickc: its directory), or fail"""
    c = args.compiler
    if c == "cc65":
        t = tool(args.cc65, "bin", "cl65")
    elif c == "llvm-mos":
        t = tool(args.llvm_mos, "bin", "mos-c64-clang")
    elif c == "oscar64":
        t = tool(args.oscar64, "bin", "oscar64")
    else:
        t = tool(args.kickc, "jar", "kickc-0.8.6.jar")
        if not t and args.kickc and os.path.isdir(os.path.join(os.path.expanduser(args.kickc), "jar")):
            jars = [j for j in os.listdir(os.path.join(os.path.expanduser(args.kickc), "jar")) if j.startswith("kickc-")]
            t = os.path.join(os.path.expanduser(args.kickc), "jar", jars[0]) if jars else None
        if t and not shutil.which("java"):
            fail("KickC needs java")
    if not t:
        opt = {"cc65": "--cc65 DIR (CC65_HOME)", "llvm-mos": "--llvm-mos DIR (LLVM_MOS)",
               "oscar64": "--oscar64 DIR (OSCAR64)", "kickc": "--kickc DIR (KICKC_HOME)"}[c]
        fail("%s not found: %s" % (c, opt))
    return t


def build_other(name, src_dir, out_dir, args):
    """build() for --compiler: the benchmark, main45.c and out45.c in one command"""
    c = args.compiler
    srcs = [os.path.join(src_dir, BENCHMARKS[name]), os.path.join(HERE, "main45.c"), os.path.join(HERE, "out45.c")]
    prg = os.path.join(out_dir, name + ".prg")
    defs = OTHERS[c]["defs"] + ["BENCH_C64"]
    flags = args.cflags.split()
    if c == "cc65":
        cmd = [args.tool, "-t", "c64"] + flags + ["-D" + d for d in defs] + ["-I", src_dir,
               "-Wl", "-D,__HIMEM__=0xC000", "-m", prg[:-4] + ".map", "-o", prg] + srcs
    elif c == "llvm-mos":
        # (the SDK's link.ld, its RAM and soft stack ending at $C000, not $D000)
        sdk_ld = os.path.join(os.path.dirname(os.path.dirname(args.tool)), "mos-platform", "c64", "lib", "link.ld")
        ld = open(sdk_ld).read()
        ld2 = ld.replace("LENGTH = 0xC7FF", "LENGTH = 0xB7FF").replace("__stack = 0xD000;", "__stack = 0xC000;")
        if ld2.count("0xC000") < 1 or "0xB7FF" not in ld2:
            return None, ["llvm-mos: unexpected " + sdk_ld]
        with open(os.path.join(out_dir, "link.ld"), "w") as f:
            f.write(ld2)
        cmd = [args.tool] + flags + ["-D" + d for d in defs] + ["-I", src_dir, "-T", os.path.join(out_dir, "link.ld"),
               "-Wl,-Map=" + prg[:-4] + ".map", "-o", prg] + srcs
    elif c == "oscar64":
        cmd = [args.tool, "-tf=prg", "-tm=c64", "-psci"] + flags + ["-d" + d for d in defs] + \
              ["-i=" + src_dir, "-o=" + prg] + srcs
    else:
        # (KickC compiles a header's .c beside it by itself: out.h would bring
        # the suite's out.c, cia_timer.h its cia_timer.c; so a copy without them)
        ksrc = os.path.join(out_dir, "src")
        os.makedirs(ksrc, exist_ok=True)
        for f in os.listdir(src_dir):
            if f.endswith((".c", ".h")) and f not in ("out.c", "cia_timer.c", "main.c"):
                shutil.copy(os.path.join(src_dir, f), ksrc)
        for f, old, new in KICKC_FIXES:
            p = os.path.join(ksrc, f)
            text = open(p, encoding="latin-1").read()
            if text.count(old) != 1:
                return None, ["kickc workaround: %r not found once in %s" % (old.splitlines()[0], f)]
            with open(p, "w", encoding="latin-1") as fh:
                fh.write(text.replace(old, new))
        src_dir = ksrc
        srcs[0] = os.path.join(ksrc, BENCHMARKS[name])
        home = os.path.dirname(os.path.dirname(args.tool))
        cmd = ["java", "-jar", args.tool, "-F", os.path.join(home, "fragment"), "-I", os.path.join(home, "include"),
               "-L", os.path.join(home, "lib"), "-P", os.path.join(home, "target"), "-p", "c64", "-a"] + flags + \
              ["-D" + d for d in defs] + ["-I", src_dir, "-odir", out_dir, "-o", name + ".prg"] + srcs
    r = run(cmd, cwd=out_dir)
    if r.returncode != 0 or not os.path.exists(prg):
        lines = [l for l in (r.stdout + r.stderr).strip().splitlines() if "error" in l.lower()]
        return None, (lines or (r.stdout + r.stderr).strip().splitlines()[-1:] or [c + " failed"])[:1]
    return prg, None


def build(name, src_dir, out_dir, args):
    """The program for one benchmark: (prg path, None) or (None, error text)"""
    if args.compiler != "cc45":
        if name in UNSUPPORTED.get(args.compiler, ()):
            return None, ["not supported by " + args.compiler]
        return build_other(name, src_dir, out_dir, args)
    cc45 = os.path.join(ROOT, "bin", "cc45")
    ln45 = os.path.join(ROOT, "bin", "ln45")
    stack = "-fno-zpcall" in args.cflags.split()
    if args.target == "c64":
        lib = os.path.join(ROOT, "lib", "build", "c64", "c64_stack.lib" if stack else "c64.lib")
        tflags = ["--target=c64"]
    else:
        lib = os.path.join(ROOT, "lib", "build", "c45_stack.lib" if stack else "c45.lib")
        tflags = []
    flags = tflags + args.cflags.split() + ["-fsigned-default", "-I", src_dir, "-DBENCH_SPEED=%d" % args.speed]
    objs = []
    for src in [os.path.join(src_dir, BENCHMARKS[name]), os.path.join(HERE, "main45.c"), os.path.join(HERE, "out45.c")]:
        obj = os.path.join(out_dir, "%s-%s.o45" % (name, os.path.splitext(os.path.basename(src))[0]))
        r = run([cc45] + flags + ["-c", src, "-o", obj])
        if r.returncode != 0:
            return None, (r.stdout + r.stderr).strip().splitlines()[-1:] or ["cc45 failed"]
        objs.append(obj)
    prg = os.path.join(out_dir, name + ".prg")
    # (a section per function: the unreached ones dropped, as the other
    # compilers' whole-program builds do)
    gc = ["--gc-inputs"] if "-ffunction-sections" in args.cflags.split() else []
    r = run([ln45] + tflags + gc + ["-basic", "-o", prg] + objs + [lib])
    if r.returncode != 0:
        return None, (r.stdout + r.stderr).strip().splitlines()[-1:] or ["ln45 failed"]
    return prg, None


def execute(prg, out_dir, args):
    """(check byte, ticks, printed text, the RAM at $E000) or an error string;
    on xemu's MEGA65, or (--target c64) mmemu's C64, which stops at READY."""
    mem = prg[:-4] + ".mem"
    if os.path.exists(mem):
        os.remove(mem)
    if args.target == "c64":
        cmd = [args.mmemu, "-m", "c64", "-i", prg, "--run", "--speed", "max",
               "--steps", str(args.steps), "--dumpmem", mem]
    else:
        cmd = [args.xemu, "-headless", "-besure", "-sleepless", "-prgmode", "65", "-prgexit",
               "-dumpmem", mem, "-prg", prg]
    try:
        subprocess.run(cmd, cwd=out_dir, stdin=subprocess.DEVNULL, capture_output=True, timeout=args.timeout)
    except subprocess.TimeoutExpired:
        return "timed out after %d s" % args.timeout
    if not os.path.exists(mem):
        return "no memory dump"
    d = open(mem, "rb").read()
    res = d[RESULT_ADDR:RESULT_ADDR + 6]
    if len(res) < 6 or res[5] != 0xAA:
        return "did not finish (no result)"
    text = d[LOG_ADDR:LOG_ADDR + 0xC00].split(b"\0")[0]
    log = screencodes(text) if args.compiler == "kickc" else petscii(text)
    return res[0], struct.unpack("<I", res[1:5])[0], log, d[0xE000:0x10000]


def reference(suite):
    """{compiler: {config key: (optimization, {bench: (size, time, status)})}}"""
    out = {}
    for c in COMPILERS:
        p = os.path.join(suite, "report", "public", c + ".json")
        if not os.path.exists(p):
            continue
        d = json.load(open(p))
        for cfg in d.get("configs", []):
            res = d.get("results", {}).get(cfg["key"], {})
            out.setdefault(c, {})[cfg["key"]] = (cfg.get("optimization"),
                {k: (v.get("size"), v.get("time"), v.get("status")) for k, v in res.items()})
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("benchmarks", nargs="*", help="some of: " + " ".join(BENCHMARKS))
    ap.add_argument("--speed", type=int, choices=(1, 3, 40), default=1,
                    help="CPU speed in MHz while the benchmark runs (1: as the published results; default)")
    ap.add_argument("--cflags",
                    help="the compiler's options (cc45's default -O2 -ffunction-sections: with it ln45 "
                         "--gc-inputs drops the functions nothing reaches, as the others' whole-program "
                         "builds do; the others': the suite's performance builds)")
    ap.add_argument("--target", choices=("mega65", "c64"),
                    help="mega65 (default: xemu) or c64 (cc45 --target=c64 on mmemu's PAL C64)")
    ap.add_argument("--compiler", choices=["cc45"] + list(OTHERS), default="cc45",
                    help="another compiler on the same harness, on mmemu's C64 (#1426)")
    ap.add_argument("--cc65", default=os.environ.get("CC65_HOME"), help="cc65's directory (its bin/cl65)")
    ap.add_argument("--llvm-mos", default=os.environ.get("LLVM_MOS"),
                    help="the llvm-mos SDK's directory (its bin/mos-c64-clang)")
    ap.add_argument("--oscar64", default=os.environ.get("OSCAR64"), help="Oscar64's directory (its bin/oscar64)")
    ap.add_argument("--kickc", default=os.environ.get("KICKC_HOME"), help="KickC's directory (its jar/)")
    ap.add_argument("--xemu", default=os.environ.get("XEMU", "xemu-xmega65"), help="the xemu binary")
    ap.add_argument("--mmemu", default=os.environ.get("MMEMU", shutil.which("mmemu-cli") or "mmemu-cli"),
                    help="--target c64: the mmemu-cli binary")
    ap.add_argument("--steps", type=int, default=2000000000,
                    help="--target c64: at most this many instructions (default 2e9)")
    ap.add_argument("--rom", help="the MEGA65 ROM xemu uses (for the KERNAL readers' expected values)")
    ap.add_argument("--timeout", type=int, default=900, help="seconds per run in xemu (default 900)")
    ap.add_argument("--work", default=os.path.join(ROOT, "build", "bench"), help="download and build directory")
    ap.add_argument("--json", help="write the results here as JSON")
    ap.add_argument("--fetch-only", action="store_true", help="download the suite and stop")
    args = ap.parse_args()

    for b in args.benchmarks:
        if b not in BENCHMARKS:
            fail("unknown benchmark '%s' (%s)" % (b, " ".join(BENCHMARKS)))
    names = args.benchmarks or list(BENCHMARKS)
    if args.compiler != "cc45":
        if args.target == "mega65":
            fail("--compiler %s: on the C64 only" % args.compiler)
        args.target = "c64"
    args.target = args.target or "mega65"
    if args.cflags is None:
        args.cflags = OTHERS[args.compiler]["cflags"] if args.compiler != "cc45" else "-O2 -ffunction-sections"
    args.work = os.path.abspath(args.work)   # xemu runs in out_dir: a relative path would not be found
    suite = fetch_suite(args.work)
    if args.fetch_only:
        print(suite)
        return 0
    if args.target == "c64":
        if args.speed != 1:
            fail("--speed: a C64 runs at 1 MHz")
        if not shutil.which(args.mmemu):
            fail("%s not found (--mmemu, MMEMU)" % args.mmemu)
    elif not shutil.which(args.xemu):
        fail("%s not found (--xemu, XEMU)" % args.xemu)
    if args.compiler != "cc45":
        args.tool = find_tool(args)
    else:
        for t in ("cc45", "ln45"):
            if not os.path.exists(os.path.join(ROOT, "bin", t)):
                fail("bin/%s missing: run make" % t)
    src_dir = os.path.join(suite, "benchmarks", "src")
    out_dir = os.path.join(args.work, ("out-c64" + ("" if args.compiler == "cc45" else "-" + args.compiler))
                           if args.target == "c64" else "out-%dmhz" % args.speed)
    os.makedirs(out_dir, exist_ok=True)

    rom = find_rom(args.rom)
    kernal = None
    if rom:
        data = open(rom, "rb").read()
        if len(data) >= 0x20000:
            kernal = data[0x1E000:0x20000]   # $3E000: the C65 KERNAL, at $E000 in C65 mode
    ref = reference(suite)

    results = {}
    for name in names:
        print("%-10s " % name, end="", flush=True)
        prg, err = build(name, src_dir, out_dir, args)
        if err:
            unsup = err[0].startswith("not supported")
            results[name] = {"status": "unsupported" if unsup else "build failed", "error": err[0]}
            print(err[0] if unsup else "build failed: " + err[0])
            continue
        size = os.path.getsize(prg)
        r = execute(prg, out_dir, args)
        if isinstance(r, str):
            results[name] = {"status": "run failed", "error": r, "size": size}
            print("%5d bytes  %s" % (size, r))
            continue
        check, ticks, log, ram = r
        # benchmark_check()'s result; dhrystone's always 1: its asserts print [OK] / [FAIL]
        # (in either case: llvm-mos's strings are lower-case ASCII)
        if "[FAIL]" in log.upper():
            status = "fail"
        elif check == 0 or (name == "dhrystone" and "[OK]" in log.upper()):
            status = "pass"
        else:
            status = "fail"
        note = ""
        if name in KERNAL_READERS and args.target == "c64":
            # (the C64's KERNAL, as in the published runs: benchmark_check knows its values)
            note = "the C64 KERNAL"
        elif name in KERNAL_READERS:
            # the published values are of the C64's KERNAL; here the result is
            # checked against the same computation on the bytes at $E000
            if kernal is None:
                status, note = "unchecked", "no MEGA65 ROM (--rom): the C64 KERNAL's value expected"
            else:
                prefix, want = kernal_expected(name, kernal, ram)
                got = printed_value(log, prefix)
                src = "the RAM at $E000" if name == "aes256" else "the C65 KERNAL"
                if want is None:
                    status, note = "unchecked", "openssl needed for the expected value"
                elif got == want:
                    status, note = "pass", "%s%s of %s" % (prefix, want, src)
                else:
                    status, note = "fail", "%s%s, expected %s (of %s)" % (prefix, got, want, src)
        secs = ticks / (C64_HZ if args.target == "c64" else CIA_HZ)
        results[name] = {"status": status, "size": size, "ticks": ticks, "time": round(secs, 3),
                         "output": log.strip(), "note": note}
        print("%5d bytes  %9.3f s  %s%s" % (size, secs, status, ("  (" + note + ")") if note else ""))

    # the comparison: cc45 beside each compiler's performance build
    print()
    me = args.compiler
    if args.compiler != "cc45":
        print("On mmemu's PAL C64, %s %s on cc45's harness; c-bench-64's published results on VICE's "
              "(their own harness: its times read about 20%% fast, the TOD clock at 60 Hz on PAL)." % (me, args.cflags))
    elif args.target == "c64":
        print("On mmemu's PAL C64, cc45 --target=c64 %s; the others on VICE's (c-bench-64's results)." % args.cflags)
    else:
        print("At %d MHz, cc45 %s; the others at the C64's 1 MHz (c-bench-64's results)." % (args.speed, args.cflags))
    cols = [(c, k) for c in COMPILERS for k, (opt, _) in ref.get(c, {}).items() if opt == "performance"]
    if args.compiler != "cc45":
        pub = PUBLISHED.get(args.compiler)
        cols = [(c, k) for c, k in cols if c == pub]
    head = "%-10s %16s" % ("benchmark", me) + "".join("%16s" % k for _, k in cols)
    print(head)
    print("%-10s %16s" % ("", "bytes / s") + "".join("%16s" % "bytes / s" for _ in cols))
    for name in names:
        r = results[name]
        mine = "%d / %.1f" % (r["size"], r["time"]) if "time" in r else r["status"]
        if r.get("status") == "fail":
            mine += "!"
        row = "%-10s %16s" % (name, mine)
        for c, k in cols:
            s, t, st = ref[c][k][1].get(name, (None, None, None))
            cell = "-" if s is None else ("%d / %s" % (s, "-" if t is None else ("%.1f" % t)))
            if st and st not in ("pass", "unknown"):
                cell += "!"
            row += "%16s" % cell
        print(row)
    print("(!: the result was wrong)")

    if args.json:
        with open(args.json, "w") as f:
            json.dump({"compiler": args.compiler, "target": args.target, "speed": args.speed, "cflags": args.cflags, "suite": SUITE_COMMIT,
                       "results": results}, f, indent=1)
    return 1 if any(r["status"] in ("fail", "build failed", "run failed") for r in results.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
