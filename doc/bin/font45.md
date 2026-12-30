# font45 — Fonts for the MEGA65

`font45` converts a font (bitmap, TrueType, Hershey strokes or an image of glyphs) into one of four forms (#466):

- an **8x8 charset** for the VIC-IV's text mode, 256 or 512 characters, in ASCII, screen-code or PETSCII order;
- a **`<font.h>` font**: 1, 2 or 4 bits a pixel, fixed or proportional, any height up to 255 rows. The library
  measures it and draws it into a bitmap or into characters ([stdlib.md](../architecture/stdlib.md#fonts-fonth));
- a **glyph set** (`--fcm`, `--ncm`): each glyph pre-drawn into the VIC-IV's full-colour or nibble-colour
  characters, coloured from a ramp of palette entries, which `font_put_cells` puts on the screen (large digits,
  titles, score displays);
- a **vector font** (`--vfn`): a `.vfn` file for `<tgi.h>`'s vector text (`tgi_load_vectorfont`), drawn with
  lines at any text scale and in either direction: a Hershey font's strokes, or any other font filled with strokes
  ([Vector fonts](#vector-fonts---vfn)).

`--segments 7|14|16` makes a segment display's font instead of reading one.

All but the vector font are written as C (an array and its header), ca45 assembly or a binary file; a vector font is
a file.

## Usage

```bash
font45 convert <font> [options] -o <output>
font45 list <font> [options]
font45 preview <font> [options] -o <image.png>
font45 path [NAME]                     # the library's vector font NAME, or their directory
font45 -V | --version
font45 -h | --help
```

### Inputs

The format comes from the extension, or from `--format`:

| Extension | `--format` | What it is |
|-----------|------------|------------|
| `.bdf` | `bdf` | X11 BDF. The cell comes from `FONT_ASCENT` + `FONT_DESCENT` (or the bounding box), and each glyph's `BBX` is placed by its offset from the baseline. `ENCODING` gives the codes and `DWIDTH` the advance |
| `.psf`, `.psfu` | `psf` | Linux console fonts, PSF1 (8 wide, 256 or 512 glyphs) and PSF2 (any width, its header's glyph size). Glyph *n* is code *n* (the Unicode table is not read) |
| `.bin`, `.64c`, `.chr`, `.rom` | `charset` | A C64 / C65 charset: 8x8, 8 bytes a character, 256 or 512 of them. Read with or without a two-byte load address in front. Its order is `--from`'s: screen codes by default (the ROM's charsets; 0-127, as 128-255 are their inverse) |
| `.txt`, `.glyphs` | `text` | Hand-drawn glyphs, below |
| `.ttf`, `.otf` | `truetype` | TrueType and OpenType fonts, rasterized by `stb_truetype` (not hinted) at `--size` pixels: the line's height from ascent to descent. It takes ASCII, Latin-1 and the arrows and π PETSCII has. Coverage is anti-aliased, 0–255 |
| `.png`, `.bmp`, `.gif`, `.jpg`, `.tga` | `image` | A sheet of glyphs (`stb_image`). With `--grid WxH`, cells W x H pixels, rows first (`--order columns`: down the columns first), codes from `--first` (32). With `--marker`, one row of glyphs whose top row marks where each glyph starts (proportional sheets). The background is the image's commonest brightness (transparent pixels are background; `--invert` when the commonest is the ink), and a pixel's coverage is its difference from it |
| `.jhf` | `hershey` | A Hershey stroke font in the `.jhf` form (as the hershey-fonts collection has them): a glyph to a record, its strokes as letter pairs. Glyph *n* is code `--first` + *n* (32: the collection's are in ASCII order). Read as strokes for `--vfn`; drawn one pixel a unit for the other outputs, `list` and `preview` |
| `.vfn`, `.tch` | `vfn` | A TGI vector font (cc65's, or font45 `--vfn`'s): read back as strokes, for `--vfn` again, `list`, `preview` or a bitmap output |
| a 128 KB `.rom` | `rom` | A MEGA65 ROM image: its lower / upper case set at `$29800` (`--upper`: the upper case / graphics set at `$29000`), in screen-code order |
| `.bin`, `.prg` with `F4`; `.c`, `.h`, `.s45`, `.asm` | `font45` | font45's own fonts: a binary (with or without a load address), or the C or assembly it wrote. They keep their codes (no `--encoding`), so a font can be converted again, listed or previewed |

A **hand-drawn** font has one glyph to a line: the code, a colon, then the rows separated by spaces. Each row is
`0`/`1`, or `.`/`#` (`x`, `X`, `*` are set too; `-` is clear). The code can be a character (`A`, `' '`), a
number (`65`, `0x41`) or hex (`$41`). `baseline: N` gives the baseline (the default is the tallest glyph's height).
Lines starting with `#` are comments. A glyph's width is its longest row.

```
baseline: 5
A: 0110 1001 1111 1001 1001
I: 1 1 1 1 1
' ': 00 00 00 00 00
```

### Options

| Option | Description |
|--------|-------------|
| `-o FILE` | The output. A `.c` (with a `.h` beside it) or `.h` name gives C; `.s45`, `.asm` or `.s` gives assembly; anything else (`.bin`, `.prg`) gives binary |
| `--c`, `--asm`, `--bin` | The output form, whatever the file is called |
| `--name NAME` | The array's or label's name. The default is the output's base name |
| `--charset ORDER` | Write an 8x8 charset in this order instead of a font: `ascii`, `screencode` or `petscii` (below) |
| `--count N` | With `--charset`: 256 (the default) or 512 characters |
| `--tall` | With `--charset`: 8x16 characters for the VIC-IV's CHARY16 (256, 4096 bytes; [below](#8x16-characters---tall)). With `--fcm` / `--ncm`: a glyph set of 16-row cells, 8x16 / 16x16 ([Glyph sets](#glyph-sets---fcm---ncm)). With a charset input: read it as 8x16 |
| `--center` | With `--charset`: a glyph narrower than 8 pixels centred across its cell (by its inked columns), not at its left |
| `--encoding E` | A `<font.h>` font's codes: `petscii` (the default: cc45's plain literals, `'A'` is 193, `'a'` 65), `ascii` (a program under `#pragma encoding ascii`, or `a"…"` strings) or `screencode` |
| `--bpp 1\|2\|4` | Write a `<font.h>` font with this many bits a pixel (the default is 1) |
| `--vfn` | Write a TGI vector font (`.vfn`) instead: a Hershey or `.vfn` font's strokes, any other font filled with strokes ([Vector fonts](#vector-fonts---vfn)). Not with `--charset`, `--bpp`, `--fcm` / `--ncm`, `--pack`, `--load-at` or a C / assembly output |
| `--proportional` | Store a width for each glyph. The default is fixed: every glyph is the widest glyph's width |
| `--fixed W` | A cell W pixels wide (wider glyphs are cut) |
| `--range A-B` | Keep only codes A to B (in the font's encoding: `--range 193-218` is PETSCII's A-Z). They also become the font's first and last code (codes with no glyph are blank) |
| `--map FROM=TO` | Give code TO the glyph of code FROM (repeatable; in the font's encoding, applied before `--range`) |
| `--bold` | Bold: each pixel also drawn one to the right (one wider) |
| `--italic` | Italic: rows slant right, one pixel for each four rows above the baseline |
| `--outline` | Outline: the pixels around the glyph, the glyph itself cleared (two wider) |
| `--load-at ADDR` | Binary output: a two-byte load address (0–`$FFFF`) in front (for `cbm_load` or [`load_far`](../architecture/stdlib.md#loading-files-anywhere-loadh)) |
| `--format F` | The input's format: `bdf`, `psf`, `charset`, `text`, `truetype`, `hershey`, `vfn`, `image`, `rom`, `font45` |
| `--size N` | TrueType: the line's height in pixels, 4–255 (default 16). Hershey: the font scaled to N units from its lowest point to its highest (default: as drawn, about 32 for the hershey-fonts collection's) |
| `--grid WxH`, `--first N`, `--order rows\|columns` | An image: the cells, the first cell's code, the cells' order. `--first` is also a Hershey font's first code |
| `--marker` | An image: one row of glyphs, each starting at a mark in the top row |
| `--invert` | An image: the commonest colour is the ink, not the background |
| `--baseline N` | An image: the baseline's row (default: the cell's bottom) |
| `--upper` | A ROM image: the upper case / graphics set |
| `--fcm`, `--ncm` | A glyph set: full-colour characters (8x8, a byte a pixel) or nibble-colour ones (16x8, 4 bits a pixel, the left pixel the low nibble) |
| `--palette B,L` | A glyph set: coverage levels 1 to L as palette entries B to B+L−1 (default 1,1; 0 is transparent). With `--ncm` the entries are a character's 16 (0–15) |
| `--gradient N` | A glyph set: N ramps down the glyph, ramp r's entries B + r·L … (a vertical gradient) |
| `--shadow C`, `--edge C` | A glyph set: a drop shadow (one pixel below and right) / an outline in palette entry C |
| `--segments 7\|14\|16` | No input: a segment display's font, `--size` pixels high (7–255): the digits, the letters the display can show (lower case as upper case) and some signs. Unlit segments are drawn dim, at a third of the coverage (`--bpp 2`'s level 1, the lit ones 3), unless `--no-ghost` |
| `--pack ADDR` | The output is a pack45 stream that unpacks to ADDR (a 28-bit address), for `font_load`: the stream alone (`pack45 -x --raw` unpacks it on the host), or with `--load-at` a two-byte load address in front |
| `--scale N`, `--text "..."` | `preview`: pixels a font pixel (1–16, default 4), the sample line (default "The quick brown fox") |
| `--from ORDER` | A charset input's order: `screencode` (the default), `petscii` or `ascii` (as font45 `--charset ascii` writes) |
| `-v` … `-vvvv` | Log on stderr as `[font45:LEVEL] …` |

The glyphs of BDF, PSF and hand-drawn fonts have character codes (ASCII, or Unicode in BDF). A `<font.h>` font moves them to its encoding's codes. Characters the encoding does not have (`{`, `|`, `}`, `~` and the backtick in PETSCII) are dropped. Codes between the glyphs are stored as blank glyphs, so a PETSCII font of the space to `Z` holds 187 codes. Use `--range` to keep fewer.

`list` prints the font's height, baseline, glyph count, codes and widths in their character codes.

`preview` writes a PNG: every glyph on a grid (each cell's advance a lighter shade) and the sample line below
it. With `--bpp` the coverage is shown in that many levels, as the MEGA65 would draw it. A font45 font in PETSCII
shows the sample text in PETSCII's letters.

With `--fcm` / `--ncm` (and their options: `--palette`, `--gradient`, `--shadow`, `--edge`, `--tall`, `--range`)
`preview` shows the **glyph set** as a program will: it makes the set as `convert` would and draws it back from its
bytes as the VIC-IV reads them: a byte a pixel (FCM) or a nibble, the left pixel the low one (NCM); a `--tall`
cell's odd rows from its second character. Each entry is in the colour a MEGA65 has at boot (0-15 the text colours,
16-31 the hypervisor's sixteen, 32-255 black: a program that sets its ramp's entries shows them in its own colours;
NCM's 0-15 as the first 16), entry 0 transparent (the cell's background). The glyphs are each their characters'
block, and `--text` lays them out as `font_put_cells` puts them, in the codes `convert` gives the set (#1291).

### Charset orders

| Order | Character *i* is the glyph of |
|-------|-------------------------------|
| `ascii` | code *i* |
| `screencode` | the C64's lower/upper-case set: screen code *i* (1–26 `a`–`z`, 65–90 `A`–`Z`, 32–63 as ASCII). 128–255 are 0–127 inverted, as in the ROM's charsets |
| `petscii` | PETSCII code *i*: 65–90 `a`–`z`, 193–218 `A`–`Z` (the shifted set) |

With `--count 512` the second 256 characters repeat the first. Glyphs taller than 8 rows lose their lower rows
(a warning; `--tall` keeps 16); glyphs narrower than 8 are placed at the left (`--center`: centred).

### 8x16 characters (`--tall`)

`--charset ORDER --tall` writes 256 characters 8 pixels wide and 16 high for the VIC-IV's CHARY16 mode
(`$D07A` bit 4): in V200 text each character row is drawn on two rasters, and with CHARY16 the second takes its row
from the character ROM's second 2 KB. So the 4096 bytes hold each character's even rows (0, 2 … 14) at
character × 8 and its odd rows (1, 3 … 15) at 2048 + character × 8. A 16-row font fits as it is: the PC's VGA
console fonts (PSF, 8x16), TrueType at `--size 16`, BDF. In screen-code order 128–255 are 0–127 inverted, all
16 rows.

The set goes in the character ROM (`$FF7E000`), the only place CHARY16 reads it from: `<font.h>`'s
`font_install`, `font_select(0x1000)` and `font_tall(1)`
([stdlib.md](../architecture/stdlib.md#fonts-fonth)). A charset input read with `--tall` is taken as this
layout (4096 bytes), so a `--tall` set can be listed, previewed or converted again.

```bash
font45 convert Lat15-VGA16.psf --charset screencode --tall --name vga -o vga.c
```

```c
#include <font.h>
#include "vga.h"
static unsigned char saved[FONT_TALL_BYTES];

font_install(FONT_CHARROM, FONT_TALL_BYTES, (unsigned long)(unsigned int)saved);   /* the machine's font kept */
font_install((unsigned long)(unsigned int)vga, FONT_TALL_BYTES, FONT_CHARROM);
font_select(0x1000);                    /* the character ROM, as the KERNAL's screen has it */
font_tall(1);
/* ... the screen in 8x16 characters ... */
font_tall(0);
font_install((unsigned long)(unsigned int)saved, FONT_TALL_BYTES, FONT_CHARROM);
```

## The font format (format 1)

All values are bytes.

| Offset | Value |
|--------|-------|
| 0–1 | `F4` (`$46 $34`) |
| 2 | 1, the version |
| 3 | height: rows per glyph |
| 4 | baseline: the row below the glyphs' feet, counted from the top |
| 5, 6 | first, last: the codes the font holds |
| 7 | bpp: 1, 2 or 4 |
| 8 | flags: bit 0 = proportional |
| 9 | cellw: the cell's width in pixels |
| 10 | rowbytes: bytes per glyph row, `(cellw * bpp + 7) / 8` |
| 11 | 0 (reserved) |
| 12 | proportional only: `last - first + 1` widths (each glyph's advance) |
| … | the glyphs, first to last, each `height * rowbytes` bytes, row by row |

The leftmost pixel of a row is in the top bits of its first byte. A pixel's value is its coverage: 0 is blank and
1, 3 or 15 is full. Pixels in between come from a source with grey levels.

## Glyph sets (`--fcm`, `--ncm`)

A glyph set keeps format 1's header, with flags bit 1 (FCM, bpp 8) or bit 2 (NCM, bpp 4):

| Offset | Value |
|--------|-------|
| 3 | the rows of pixels: rows × 8 |
| 7 | 8 (FCM) or 4 (NCM) |
| 9 | the cell's width in pixels |
| 10, 11 | cols, rows: a glyph's characters across and down |
| 12 | proportional: the widths, as format 1 |
| the next multiple of 64 | each glyph's cols × rows characters, 64 bytes each, numbered down each column, then the next column |

The characters start 64-byte aligned from the font's start, and the font must be 64-byte aligned (font45's C array
is `_Alignas(64)`, its assembly `.align 64`), so character *n* of the set is at the font's address + 64·*n*. That is
what the VIC-IV needs to show it, and what `font_put_cells` writes to the screen. A glyph is drawn from its cell's
top-left, coverage level *n* as palette entry B + *n* − 1 (0 transparent), the edge and the shadow round it.

**16-row cells (`--tall`, flags bit 3, `FONT_TALL`).** With CHARY16 (`font_tall(1)`) the VIC-IV draws a full-colour
or nibble-colour character's row twice in V200 text and takes the second raster line from the *next* character
(mega65-core #902). So a `--tall` set's cell is 16 pixels high and two characters: its rows 0, 2 … 14, then its
rows 1, 3 … 15. A glyph's characters are still numbered down each column (two a cell), offset 3 is rows × 16, and
`font_put_cells` puts the first of each cell on the screen, one screen row a cell. An FCM cell is 8x16, an NCM one
16x16. The VIC-IV takes the next character only for full-colour ones it fetches through FCLRLO (characters 0–255)
or FCLRHI (above 255; `$D054` bits 1 and 2), not those of a character with colour RAM byte 0 bit 4 set.

```bash
font45 convert DejaVuSans.ttf --size 16 --fcm --tall --palette 16,4 --bpp 2 --range 32-126 -o big.c
```

## Vector fonts (`--vfn`)

`--vfn` writes a TGI vector font, the `.vfn` file cc65's `chrcvt65` writes and `<tgi.h>`'s `tgi_load_vectorfont`
reads ([stdlib.md](../architecture/stdlib.md#12a-graphics-tgih)). Its characters are ASCII `$20`-`$7E` (the font's
own codes, not `--encoding`'s: `tgi_outtext` turns the program's PETSCII into ASCII); a character the font does not
have draws nothing and is 0 wide. Each is a list of points, x right from the pen and y up from the baseline, each a
move or a line from the point before, scaled by `tgi_settextscale` when drawn.

- **A Hershey font** (`.jhf`) keeps its strokes: thin lines that stay thin at every scale, in either direction
  (`TGI_TEXT_VERTICAL`). Its baseline is the lowest point of `H`, x is from the glyph's left edge, the width its
  right edge.
- **Any other font** (TrueType at `--size`, BDF, PSF, a charset, an image, hand-drawn glyphs) is **filled when it
  is converted**: each glyph's pixels (coverage 128 and more) as lines, one for each run of pixels in a row, or in a
  column when that takes fewer lines. Drawn at a text scale of 1 (`$100`, or less) the glyph is solid, pixel for
  pixel the bitmap; above 1 the lines move apart, so for bigger text convert at a bigger `--size` instead.

`.vfn` points are 7-bit signed, -64..63, so a glyph is at most 64 units wide and 127 high; a point outside is an
error naming the character (a smaller `--size`). A filled TrueType font fits up to about `--size 70`.

```bash
font45 convert futural.jhf --vfn -o futura.vfn             # Hershey strokes
font45 convert DejaVuSans-Bold.ttf --size 24 --vfn -o dj.vfn  # filled, 24 pixels a line
font45 preview futura.vfn -o futura.png                    # what a .vfn holds
disk45 add game.d81 dj.vfn DJ.VFN -t usr                  # on the disk as a USR file
```

**The library's vector fonts.** `make lib` converts the Hershey fonts in `third_party/hershey-fonts` this way into
`lib/build/fonts/<name>.vfn`, and `make install` puts them in `<prefix>/lib/cc45/fonts/` (#1286): sans serif
(`futural`, `futuram`), roman (`rowmans`, `rowmand`, `rowmant`), Times-like (`timesr`, `timesrb`, `timesi`, `timesib`),
script (`scripts`, `scriptc`, `cursive`), gothic (`gothiceng`, `gothicger`, `gothicita`, `gothgbt`, `gothgrt`,
`gothitt`), Greek (`greek`, `greeks`, `greekc`, `timesg`), Cyrillic (`cyrillic`, `cyrilc_1`) and symbols
(`astrology`, `markers`, `mathlow`, `mathupp`, `meteorology`, `music`, `symbolic`; the Greek, Cyrillic and symbol
glyphs on the ASCII keys). About 25 units above the baseline and 7 below, drawn as they are at a text scale of 1.
![The library's vector fonts](../examples/images/hershey-fonts.png)

(Each line as `font45 preview` draws it, a pixel a unit; `python3 tools/fonts/hershey_sheet.py` makes the image again
after `make lib`. `make test` checks every font against its `.jhf`: the strokes exactly, the widths, the top and the
bottom, `src/test/check_hershey_fonts.py`, #1290. Italic and script glyphs reach a unit or two past their width, as
Hershey drew them: the next character overlaps them a little.)

The fonts' licence: any use, provided the acknowledgements in `fonts/COPYING` (Dr. A. V. Hershey, U.S. National
Bureau of Standards; James Hurt, the data's format) go with them, so a program shipping one of the fonts ships that
too, on its disk or in its documentation (`third_party/hershey-fonts/PROVENANCE.md`).

`font45 path NAME` prints a font's path, found as the other tools find the library (beside the binary: the build
tree's `lib/build/fonts`, else an installed `lib/cc45/fonts`); `font45 path` alone, the directory (with `COPYING`).
A name it does not have is an error that lists the fonts (#1289).

```bash
disk45 add game.d81 "$(font45 path futural)" FUTURAL.VFN -t usr
ls "$(font45 path)"                                  # the fonts, and COPYING
```

**On the disk, a `.vfn` is a USR file.** `tgi_load_vectorfont` opens it with `fopen(name, "rb")`, and the library's
`fopen` takes a `b` mode as a USR file (`",U,R"`): add it with `disk45 add … -t usr` (or from a host file named
`name.usr`).

The file: `TCH`, version 0, the size of the rest (16 bits, low byte first); then the top (the highest point above
the baseline), the bottom (the lowest below it, as a positive number) and their sum; a width per character; each
character's offset from the operations (16 bits); then the operations, two bytes each: x (7 bits; bit 7 set on the
character's last) and y (7 bits, up; bit 7 a line from the point before, else a move). A character with nothing to
draw is the one operation `$80 $00`. (`<tgi/tgi-vectorfont.h>`'s struct names the second byte `baseline`; the files
hold the bottom there, and the library reads only the top.)

## Example

`examples/mega65/c/fonts` ([doc/examples](../examples/README.md#fonts)) uses every form: a TrueType title as a glyph set, a
2 bpp paragraph, a 16-segment counter and an 8x8 charset, built by its Makefile with font45.

```bash
font45 convert title.bdf --bpp 1 --proportional -o title.c
cc45 -O2 game.c title.c -o game.prg
```

```c
#include <font.h>
#include "title.h"

font_t t;
font_from(&t, (unsigned long)(unsigned int)title);
font_draw_bitmap(&t, 0x40000UL, 320, 10, 20, "Hello");    /* palette entry 1 */
```

An 8x8 charset for the text screen:

```bash
font45 convert term.psf --charset screencode -o term.bin --load-at 0x3000
```

```c
font_install(0x3000UL, 2048, 0x40000UL);       /* (after loading it to $3000) */
font_select(0x40000UL);
```

A **segment display** needs no input: `--segments` draws it, here a 7-segment font's digits alone (`--range`):

```
$ font45 convert --segments 7 --size 24 --bpp 2 --range 48-57 -o seg7.c
font45: 7-segment: a fixed font, 2 bpp, codes 48-57, 24 rows, 1212 bytes -> seg7.c
$ font45 list seg7.c
glyphs:   10 (codes 48-57)
height:   24 (baseline 24)
widest:   17
widths:
  48:17 49:17 50:17 51:17 52:17 53:17 54:17 55:17 56:17 57:17
```

A **glyph set** of the same, pre-drawn into characters: with `--fcm` the 2-bit levels become palette entries 16-18 (`--palette 16,3`: the unlit segments 16, the lit ones 18), each digit 3 x 3 full-colour characters; with `--ncm`, nibble-colour characters whose levels are a character's colours 1-3:

```
$ font45 convert --segments 16 --size 24 --bpp 2 --fcm --palette 16,3 --range 48-57 -o score.c
font45: 16-segment: a fixed glyph set, FCM characters 3 x 3 a glyph, codes 48-57, 5824 bytes -> score.c
$ font45 convert --segments 7 --size 16 --ncm --palette 1,3 --range 48-57 -o lcd.c
font45: 7-segment: a fixed glyph set, NCM characters 1 x 2 a glyph, codes 48-57, 1344 bytes -> lcd.c
```

`score.h` gives the set's shape (`list` does not read a glyph set back: `font45: score.c: a glyph set (FCM / NCM characters): not read back`):

```c
/* score: a fixed glyph set, FCM characters 3 x 3 a glyph, codes 48-57 (font45) */
#define SCORE_SIZE 5824
#define SCORE_HEIGHT 24
#define SCORE_BASELINE 24
#define SCORE_FIRST 48
#define SCORE_LAST 57
#define SCORE_BPP 8
#define SCORE_COLS 3
#define SCORE_ROWS 3
/* font_from(&f, (unsigned long)(unsigned int)score) (<font.h>) */
extern const unsigned char score[5824];
```

The program sets palette entries 16-18 and puts digits on a 16-bit character screen with `font_put_cells(&f, screen, row_bytes, col, row, "0042")` (`examples/mega65/c/fonts` does this with exactly this font).

**`preview`** draws a font as the MEGA65 would, to look at before converting:

```
$ font45 preview seg7.c -o seg7.png --text "0123"
font45: seg7.c: 10 glyphs -> seg7.png
$ font45 preview RussoOne-Regular.ttf --size 16 --bpp 2 --proportional --scale 3 --text "Score 1200" -o russo.png
font45: RussoOne-Regular.ttf: 191 glyphs -> russo.png
```

`seg7.png` (1224 x 224) is the ten digits on their cells, the dim unlit segments grey, then `0123` below; `russo.png`
(774 x 714) the font's 191 glyphs from the space to `ÿ`, 16 to a row, and the sample line.

```
$ font45 preview --segments 7 --ncm --tall --palette 2,1 --text "12" -o seg.png
font45: 7-segment: a glyph set, NCM (tall), 90 glyphs -> seg.png
```

draws a 16x16-cell 7-segment set as `font_put_cells` will show it: each digit's two characters, the segments in
entry 2 (red).

A font **packed** for loading from the disk (`--pack`: where it unpacks to; `--load-at`: a load address in front):

```
$ font45 convert RussoOne-Regular.ttf --size 16 --bpp 2 --proportional --pack 0x50000 --load-at 0x0000 -o body.bin
font45: RussoOne-Regular.ttf: a proportional font, 2 bpp, codes 32-218, 16 rows, packed to unpack at $50000 (12167 bytes), 2419 bytes -> body.bin
```

`font_load` loads it from the program's drive to the address given and, seeing a pack45 stream, unpacks it to
`$50000` (the 12167 bytes `--bin` alone writes):

```c
#include <font.h>
#include <load.h>

int main(void) {
    const font_t *f = font_load("body.bin", 8, 0x40000UL);  /* loaded to $40000, unpacked to $50000 */
    if (!f) return 1;
    font_ramp(1, 3);                    /* levels 1-3: palette entries 1-3 */
    font_draw_bitmap(f, 0x40000UL, 320, 10, 20, "Hello");   /* (the packed file there is spent) */
    return f->height;                   /* 16 */
}
```

(`cc45 -O2 fl.c -o fl.prg`, with `BODY.BIN` on its disk: exit status 16.) A font not packed loads the same way, used where it was loaded.

## Third-party code

`stb_truetype.h`, `stb_image.h` and `stb_image_write.h` (`third_party/stb`, public domain or MIT; the commit is in its
`PROVENANCE.md`), compiled into `src/main/Font45Stb.cpp` only.

## Known problems

- TrueType is not hinted: small sizes are softer than a hinted rasterizer makes them. 2 bpp keeps them readable.
- PSF's Unicode table is ignored: glyphs keep their position as their code.
- A filled vector font is solid at a text scale up to 1; scaled up, its rows of lines move apart.
