# The Hershey fonts in m65compiler

Dr. A. V. Hershey's stroke fonts, in the `.jhf` form, converted by `make lib`
into TGI vector fonts for `<tgi.h>`'s vector text (`font45 --vfn`:
`lib/build/fonts/<name>.vfn`, installed in `<prefix>/lib/cc45/fonts/`; #1286).

- Upstream: https://github.com/kamalmostafa/hershey-fonts
- Commit: 1356bf2f83d380fcef68c887e88675eb9d445d86
- License: the Hershey fonts' own terms (`COPYING`, the part of that
  repository's COPYING for `hershey-fonts/*.jhf`; its GPL-2 covers its code,
  none of which is taken): any use, converted to any format but NTIS's, with
  the acknowledgements in `COPYING` distributed with the font data. The
  installed fonts have them beside them (`<prefix>/lib/cc45/fonts/COPYING`).
- Taken: the `.jhf` files of its `hershey-fonts/` directory but
  `japanese.jhf` (193 glyphs: more than the 95 ASCII codes a font holds), and
  `hershey.txt`, the note of the original Usenet distribution. Not the
  library, the tools or the build files.
- No file is changed. Each font is in ASCII order, glyph *n* code 32 + *n*
  (the symbol, Greek and Cyrillic ones too: their glyphs on the ASCII keys).

The fonts:

| Files | Style |
|---|---|
| `futural`, `futuram` | Futura-like sans serif, single and double stroke |
| `rowmans`, `rowmand`, `rowmant` | Roman, simplex, duplex and triplex |
| `timesr`, `timesrb`, `timesi`, `timesib` | Times-like roman, bold, italic, bold italic |
| `scripts`, `scriptc`, `cursive` | script, simplex and complex; cursive |
| `gothiceng`, `gothicger`, `gothicita`, `gothgbt`, `gothgrt`, `gothitt` | Gothic: English, German, Italian; and the Times-styled ones |
| `greek`, `greeks`, `greekc`, `timesg` | Greek |
| `cyrillic`, `cyrilc_1` | Cyrillic |
| `astrology`, `markers`, `mathlow`, `mathupp`, `meteorology`, `music`, `symbolic` | symbols |
