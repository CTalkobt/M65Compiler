#!/usr/bin/env python3
# check_hershey_fonts.py — the library's vector fonts against the Hershey fonts they were made from (#1290): for each
# third_party/hershey-fonts/<name>.jhf, lib/build/fonts/<name>.vfn has its 95 characters (codes 32-126), each the
# .jhf's strokes exactly: its points as moves and lines, x from the glyph's left edge, y up from one baseline for the
# font; its width the .jhf's right - left; every point within the font's top and bottom. (Strokes may reach past the
# width: italic and script glyphs overhang their spacing, as Hershey drew them.) Prints a line per font wrong and
# exits 1.
#   python3 src/test/check_hershey_fonts.py   (after make lib; test_font45.sh runs it)
import glob, os, sys

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def jhf_glyphs(path):
    """each record's (left, right, strokes): a stroke a list of (x, y), y down as the .jhf has it"""
    text = open(path, encoding="latin-1").read().split("\n")
    glyphs, i = [], 0
    while i < len(text):
        line = text[i]
        if not line.strip():
            i += 1
            continue
        count = int(line[5:8])
        rec = line[8:]
        while len(rec) < 2 * count and i + 1 < len(text):   # (a long record goes on in the next lines)
            i += 1
            rec += text[i]
        v = [ord(c) - ord("R") for c in rec[:2 * count]]
        strokes, cur = [], []
        for k in range(2, 2 * count, 2):
            if rec[k:k + 2] == " R":            # pen up
                if cur: strokes.append(cur)
                cur = []
            else:
                cur.append((v[k], v[k + 1]))
        if cur: strokes.append(cur)
        glyphs.append((v[0], v[1], strokes))
        i += 1
    return glyphs


def s7(b):
    b &= 0x7F
    return b - 128 if b & 0x40 else b


def drawing(ops):
    """the operations with a move to where the pen already is left out (font45 joins a stroke that starts where
    the one before it ended)"""
    out, pen = [], None
    for x, y, line in ops:
        if not line and (x, y) == pen and out:
            continue
        out.append((x, y, line))
        pen = (x, y)
    return out


def check(name):
    jhf = os.path.join(root, "third_party/hershey-fonts", name + ".jhf")
    vfn = os.path.join(root, "lib/build/fonts", name + ".vfn")
    if not os.path.exists(vfn):
        return ["no " + os.path.relpath(vfn, root)]
    d = open(vfn, "rb").read()
    if d[:3] != b"TCH" or d[3] != 0:
        return ["not a TCH version 0 file"]
    top, bottom = d[6], d[7]
    widths = d[9:9 + 95]
    offs = [d[9 + 95 + 2 * k] | d[9 + 95 + 2 * k + 1] << 8 for k in range(95)]
    ops = 9 + 95 + 190
    glyphs = jhf_glyphs(jhf)
    errs, base = [], None
    for code in range(32, 127):
        k = code - 32
        p, got = ops + offs[k], []
        while p + 1 < len(d):
            x, y = d[p], d[p + 1]
            p += 2
            got.append((s7(x), s7(y), bool(y & 0x80)))
            if x & 0x80:
                break
        else:
            errs.append(f"{code}: runs past the end")
            continue
        if any(not (-bottom <= py <= top) for _, py, _ in got):
            errs.append(f"{code} ({chr(code)!r}): a point outside top {top} / bottom {bottom}")
        if k >= len(glyphs):
            continue
        left, right, strokes = glyphs[k]
        if widths[k] != right - left:
            errs.append(f"{code} ({chr(code)!r}): width {widths[k]}, the .jhf's {right - left}")
        # the .jhf's strokes as moves and lines from the glyph's left edge, y up from one baseline for the font
        if strokes and base is None:
            base = got[0][1] + strokes[0][0][1]
        want = [(x - left, (base or 0) - y, j > 0) for st in strokes for j, (x, y) in enumerate(st)]
        if not strokes:
            want = [(0, 0, False)]            # (nothing to draw: the one operation $80 $00)
        if drawing(got) != drawing(want):
            errs.append(f"{code} ({chr(code)!r}): the strokes differ from the .jhf's ({len(got)} operations, {len(want)} wanted)")
    return errs


names = sorted(os.path.splitext(os.path.basename(f))[0] for f in glob.glob(os.path.join(root, "third_party/hershey-fonts/*.jhf")))
failed = 0
for name in names:
    errs = check(name)
    if errs:
        failed += 1
        print(f"{name}: " + "; ".join(errs[:4]) + (f" (and {len(errs) - 4} more)" if len(errs) > 4 else ""))
print(f"check_hershey_fonts: {len(names) - failed} of {len(names)} fonts right")
sys.exit(1 if failed or not names else 0)
