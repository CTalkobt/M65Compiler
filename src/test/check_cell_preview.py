#!/usr/bin/env python3
# check_cell_preview.py SET.bin PREVIEW.png ENTRY:RRGGBB... — font45 preview --fcm / --ncm (#1291) against the glyph
# set convert wrote: the preview's first glyph cell (at --scale 1, 2 pixels in from the corner) pixel for pixel the
# set's first glyph read as the VIC-IV reads it (decoded here on its own: FCM a byte a pixel, NCM a nibble, low
# nibble left, a FONT_TALL cell's odd rows from its second character), each entry in the colour given, entry 0
# the cell's background. Exit 0 when they agree.
import struct, sys, zlib


def png_rgb(path):
    d = open(path, "rb").read()
    assert d[:8] == b"\x89PNG\r\n\x1a\n"
    p, idat, w, h = 8, b"", 0, 0
    while p < len(d):
        n, t = struct.unpack(">I4s", d[p:p + 8])
        body = d[p + 8:p + 8 + n]
        if t == b"IHDR":
            w, h, bits, ctype = struct.unpack(">IIBB", body[:10])
            assert bits == 8 and ctype == 2
        elif t == b"IDAT":
            idat += body
        p += 12 + n
    raw, stride, rows, prev = zlib.decompress(idat), w * 3, [], bytearray(w * 3)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 3] if i >= 3 else 0
            b, c = prev[i], prev[i - 3] if i >= 3 else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return w, h, rows


s = open(sys.argv[1], "rb").read()
_, _, rows = png_rgb(sys.argv[2])
colours = {int(e): int(c, 16) for e, c in (a.split(":") for a in sys.argv[3:])}
ncm, tall, prop = s[8] & 4, s[8] & 8, s[8] & 1
first, last, cols, nrows = s[5], s[6], s[10], s[11]
cw, ch, cb = (16 if ncm else 8), (16 if tall else 8), (128 if tall else 64)
start = (12 + (last - first + 1 if prop else 0) + 63) & ~63
bad = lit = 0
for gy in range(nrows * ch):
    for gx in range(cols * cw):
        cx, cy, x, y = gx // cw, gy // ch, gx % cw, gy % ch
        line = (y & 1) * 8 + (y >> 1) if tall else y                 # the character's row the VIC-IV reads
        off = start + (cx * nrows + cy) * cb + line * 8
        v = (s[off + x // 2] >> (4 * (x & 1))) & 15 if ncm else s[off + x]
        want = colours.get(v, 0x202c60) if v else 0x202c60
        lit += 1 if v else 0
        px = rows[2 + gy][(2 + gx) * 3:(2 + gx) * 3 + 3]
        if (px[0] << 16 | px[1] << 8 | px[2]) != want:
            bad += 1
print(f"check_cell_preview: {cols * cw}x{nrows * ch} pixels, {lit} lit, {bad} differ")
sys.exit(1 if bad or not lit else 0)
