#!/usr/bin/env python3
# hershey_sheet.py — the sample sheet of the library's vector fonts (#1290): each lib/build/fonts/*.vfn's sample
# line, drawn by font45 preview (a pixel a unit, text scale 1), one under the other, for font45.md.
#   python3 tools/fonts/hershey_sheet.py [out.png]   (after make lib; default doc/examples/images/hershey-fonts.png)
import glob, os, subprocess, sys, tempfile
from PIL import Image, ImageChops

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "doc/examples/images/hershey-fonts.png")
fonts = sorted(glob.glob(os.path.join(root, "lib/build/fonts/*.vfn")))
if not fonts:
    sys.exit("hershey_sheet.py: no lib/build/fonts/*.vfn (make lib)")
LABEL = os.path.join(root, "lib/build/fonts/futural.vfn")   # (the names in one readable font)


def sample(tmp, font, text):
    """font45 preview's sample line of font: the strip under the grid, as high as a one-cell grid's row
    (--range 32-32 with a one-space text is two of them)"""
    png = os.path.join(tmp, "s.png")
    f45 = [os.path.join(root, "bin/font45"), "preview", font, "--scale", "1"]
    subprocess.run(f45 + ["--range", "32-32", "--text", " ", "-o", png], check=True, stdout=subprocess.DEVNULL)
    strip = Image.open(png).height // 2
    subprocess.run(f45 + ["--text", text, "-o", png], check=True, stdout=subprocess.DEVNULL)
    im = Image.open(png).convert("RGB")
    return im.crop((0, im.height - strip, im.width, im.height))


rows = []
with tempfile.TemporaryDirectory() as tmp:
    for f in fonts:
        name = os.path.splitext(os.path.basename(f))[0]
        label = sample(tmp, LABEL, name)
        # (the label's width its text's: the preview is at least a grid row wide)
        ink = ImageChops.difference(label, Image.new("RGB", label.size, label.getpixel((0, 0)))).getbbox()
        label = label.crop((0, 0, min(label.width, (ink[2] if ink else 0) + 16), label.height))
        rows.append((label, sample(tmp, f, "The quick brown fox 0123")))
lw = max(l.width for l, _ in rows)
W = lw + max(s.width for _, s in rows)
bg = rows[0][0].getpixel((0, 0))
sheet = Image.new("RGB", (W, sum(max(l.height, s.height) for l, s in rows)), bg)
y = 0
for l, s in rows:
    h = max(l.height, s.height)
    sheet.paste(l, (0, y + (h - l.height) // 2))
    sheet.paste(s, (lw, y + (h - s.height) // 2))
    y += h
sheet.save(out, optimize=True)
print(f"hershey_sheet.py: {len(rows)} fonts -> {out} ({sheet.width}x{sheet.height})")
