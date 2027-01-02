# Examples

The programs in [`examples/`](https://github.com/CTalkobt/m65compiler-examples)
(a repository of their own, this tree's git submodule `examples/`: `git submodule
update --init examples` in a clone made without `--recurse-submodules`, #934),
each with what it shows and its screen 2.5 seconds after it starts (xemu-xmega65,
real speed; sprite_demo's after 18 seconds, fonts' after 8). Build them all with
`make -C examples` (or `make` in one example's directory; most have `make run`
to start xemu). The pictures are made by
[`examples/capture_screens.py`](https://github.com/CTalkobt/m65compiler-examples/blob/main/capture_screens.py)
(run from the project root after building the examples).

The MEGA65's own boot screen and `READY.` prompt show in the pictures of the
programs that print text and return to BASIC.

The examples are in three places (#1310): `examples/c/` the portable ones, built
for the MEGA65 by `make` and for the C64 by `make MACHINE=c64` (`c64u` for a C64
Ultimate); `examples/mega65/` those that need the MEGA65's own hardware (DMA, far
memory, the VIC-IV, audio DMA, Ethernet, overlays, BASIC 65); `examples/c64/` the
C64's (no pictures here: they run on a C64, in VICE or on a C64 Ultimate). The
portable ones are hello_world, hello_linked, multi_module, unit_convert,
ext_tour, forth, game_of_life, memset_screen, text_scroller, vic4_colors,
vector_fonts and the library checks; the pictures show their MEGA65 builds.

## The examples disks

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/disk) —
`make -C examples/mega65/disk` builds every example and puts them on two D81 disk
images with [disk45](../bin/disk45.md) (`create`, an `add` for each program,
`validate` and `list`): `examples/mega65/disk/games.d81`, "CC45 GAMES" (invaders,
rogue, hanger and Glam Lambs with its music and pictures), and `examples/mega65/disk/demos.d81`,
"CC45 DEMOS" (the rest, with the code overlays the overlay examples load).
Each disk's programs, their names on it and their lines in the menu are in
[`games.txt`](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/disk/games.txt)
and [`demos.txt`](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/disk/demos.txt).
The menu,
[`menu.bas`](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/disk/menu.bas),
is a BASIC 65 program written in [basic45](../bin/basic45.md)'s source form
(labels, no line numbers); the Makefile makes each disk's from it with
`#include` and the disk's title and programs as `DATA`. It is saved as
`AUTOBOOT.C65`, so a MEGA65 that starts with the disk mounted runs it, and
as `MENU`. It lists the programs on pages of 13; space turns the page. A key
loads and starts one with `DLOAD`: inside a running program it loads the next
one and runs it, and every example is a BASIC `SYS` line at `$2001` followed
by its code. When an example ends, `RUN "MENU"` brings the menu back.
`make -C examples/mega65/disk run` starts xemu with the games disk in drive 8,
`run-demos` with the demos disk; on a MEGA65, copy the D81s to the SD card and
mount one.

![The games disk's menu](images/disk_games.png)
![The demos disk's menu](images/disk_demos.png)

## Games and demos

### invaders

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/invaders) —
A Space Invaders game. The game objects are structs with single inheritance
and virtual `update()`/`draw()`, positions an operator-overloaded `Vec2`. The
character set is copied to bank 4 with `dma_copy_far` and redefined (aliens,
shields); the cannon and UFO are 16-colour VIC-IV sprites, their images in bank 4
too (16-bit sprite pointers); SID sound effects (through `<audio_sid.h>`)
and the marching beat. It starts on a title screen (shown): the name in block
letters in cycling colours, the score table typed out with the aliens marching
in place and the UFO sprite, the high score. After about 5 seconds without
input the computer plays (an attract mode) for about 20 seconds, then the title
comes back. FIRE or SPACE starts a game from either; Z/X, `,`/`.`, the cursor
keys or a joystick move; RUN/STOP quits.
The high score is kept on disk: `INVADERS.HI`, a sequential file on device 8
holding the score in decimal, read with `fopen`/`fread` at the start and
written with `fwrite` after a game that beat it (a missing file or a disk
error leaves it at 0; the attract mode's score does not count).

![invaders](images/invaders.png)

### mandelbrot

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/mandelbrot) —
A Mandelbrot set viewer: the VIC-IV's full-colour character mode as a
320x192 bitmap (a byte per pixel in bank 4), the iteration in 45GS02
assembly (the 32-bit Q register and the hardware multiplier, 4.28 fixed
point; the C side's coordinates are cc45's `__fixed(4, 28)`; points in the main cardioid and the period-2 bulb are recognised
without iterating), progressive rendering with border checks (an 8x8 cell
whose border is one colour is filled; otherwise its four 4x4 quadrants are
checked the same way; the picture is still filling in at 2.5 seconds),
palette cycling. Cursor keys or a joystick move,
Z/X zoom, `?` shows the keys.

![mandelbrot](images/mandelbrot.png)

### musicgen

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/musicgen) —
A random music generator in seven styles (pop, rock, blues, jazz,
classical, ambient, chiptune): Markov chord tables with fixed cadences, AABA
or 12-bar blues form, melodies built from a motif with chord tones on the
strong beats, voice-led chords, walking/boogie/Alberti bass and drums with
swing, played by 14 SID instruments on four SIDs (`<audio_sid.h>`: SIDs 1-2 mirrored to 3-4 for stereo). Keys 1-7 choose the style,
`+`/`-` the tempo, N a new song. `make check` composes songs of every style
and checks them against the chords and scales.

![musicgen](images/musicgen.png)

### calc_graph

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/calc_graph) —
A scientific calculator that plots. An expression (+ - * / ^, parentheses,
implicit multiplication like `2x` or `3sin(x)`, `x`, `pi`, `e`, `ans`, sin cos
tan atn sqrt log exp abs int) is compiled to bytecode by a shunting-yard
parser and run by an evaluator that dispatches with computed goto
(`goto *ops[*pc++]`), in cc45's ROM-backed floats; with `x` in it, it is
plotted (up to four curves) on a full-colour 320x128 graph. A raster
interrupt colours the graph area's border and background and counts frames:
an `__interrupt` handler behind a stub at the KERNAL's `$0314` vector, which
also handles interrupts that arrive while the float routines have the BASIC
ROM mapped over the program. Shows GCC extensions: computed goto, nested
functions, statement expressions with `typeof`, case ranges, designated
initializers, `?:`, `__attribute__`. The demo at the start computes two
values and plots three curves (shown); a marker runs along the newest one.
(xemu's exit screenshot is rendered without the CPU, so it shows no raster
split.)

![calc_graph](images/calc_graph.png)

### rtc_clock

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/rtc_clock) —
The real-time clock in big digits (a 5x7 font drawn with reverse spaces),
the weekday and date, a bar of the seconds and a stopwatch counted in video
frames. The RTC's BCD registers at `$FFD7110`-`$FFD7116` lie outside the
16-bit address space, so a `dma_copy_far` copies them into a buffer each
frame. H switches 12/24 hours, S starts and stops the stopwatch, R resets
it, C changes the colours. `make check` reads the RTC twice, a second
apart, and checks the values.

![rtc_clock](images/rtc_clock.png)

### sample_player

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/sample_player) —
A drum machine on the audio DMA (`<audio_digi.h>`). It needs no sample
files: at start it synthesizes a kick (a falling sine sweep), a snare (a
sine under noise), a hi-hat (high-passed noise) and a one-cycle sine tone
as 8-bit samples at 8 kHz, then plays them on the four audio DMA channels,
placed in the stereo field with `digi_set_volume`. The 16-step pattern
starts playing at once (SPACE stops and restarts it; four patterns, P); keys
1-3 trigger the drums, + and - set the
tempo, T loops the tone and Q/W change its pitch (the playback rate).
`make check` synthesizes the samples, starts each channel and checks the
data and the registers.

![sample_player](images/sample_player.png)

### keyboard_viewer

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/keyboard_viewer) —
The MEGA65 keyboard drawn with conio; every frame each key of the 8x8
matrix is read with `<input.h>`'s `input_pressed()` (several at once, SHIFT and CTRL too)
and a held key shows reversed in yellow. Below, conio's `kbhit()` and the
characters `getch()` returns, with their PETSCII codes. It is the
interactive test of `kbhit`/`getch` (headless xemu can't press keys): run it
in a windowed xemu or on a MEGA65. RUN/STOP quits.

![keyboard_viewer](images/keyboard_viewer.png)

### rogue

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/rogue) —
A mini rogue-like: each level is a new random dungeon (a 3x3 grid of rooms,
some only a corridor crossing, joined along a random spanning tree plus a
few extra corridors), rooms light up when entered and what you have seen
stays on the map. Monsters (rats to dragons, by depth) wake when they see
you and chase you; walk into one to fight. Potions heal, weapons and armour
improve attack and defence, experience raises your level; the amulet waits
on depth 8. Monsters and items are structs with single inheritance
(`struct Monster : Thing`) and a method. Cursor keys or h/j/k/l and y/u/b/n
move, `>` goes down. `make check` tests levels from fixed seeds
(everything reachable, nothing overlapping), scripted moves, a fight and a
3000-step random walk.

![rogue](images/rogue.png)

### hanger

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/hanger) —
Hangman with a different victim each level: a human, a cat, a duck, a
giraffe, an elephant and an octopus (6 to 9 parts: the 6th to 9th wrong letter hangs it). Each
wrong letter adds a part, and a hanged animal's eyes are crossed out. One
player guesses the computer's words (3 lives; solve a word to move on to the
next animal) or two players type secret words for each other. The words are
the 500 most common English words of 3 or more letters (`words.txt`, from the
wordfreq ranking; `make_words.py`), sorted by the misses of a player who
guesses letters in order of English frequency and cut into six tiers, one per
level. The pictures are drawn with PIL shapes in `gen_gfx.py` and cut into
8x8 character cells (in 80 columns a pixel is half as wide as it is tall, so
the shapes are drawn in square units and squeezed). Each level's glyphs (105
to 170, in room for 182) are copied into a character set in bank 4 with `dma_copy_far` when it
starts. Each stage of the drawing is stored as the cells it changes. The
generated `gfx.h` and `words.h` are in the repository, so the example builds
without Python (`make gfx` remakes them). The screen is built in two buffers
and copied out by DMA each frame. The sounds (a letter right or wrong, a
word won or lost) are in `sounds.txt`, played by the library's tune player
(`<audio_tune.h>`; `tune45 convert` makes `sounds.c`, `make sounds` plays them
on the PC). Untried letters show in the alphabet and
tried ones become dots; the wrong letters are listed by the miss count, so
nothing depends on colour alone. Keys: 1 or 2 on the title, A-Z to guess,
RETURN to go on, RUN/STOP back to the title or quit. `make demo` builds a
version that plays by itself (`DEMO_LEVEL=n` starts at level n).

![hanger](images/hanger.png)

### fcm_graphics

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/fcm_graphics) —
The VIC-IV's full-colour characters: 64 bytes each, a byte a pixel, every
pixel a palette entry (`$00` the screen's background, `$FF` the character's
colour). `<conio.h>`'s full-colour mode (`fcm_enable`) uses them to give each
character its own background: the title's letters and the table of the 16
colours are drawn with `fcm_putch`, `fcm_cputs`, `fcm_cprintf` and
`fcm_fill_rect`, and conio makes the glyphs from the font. The plasma is 756
of the program's own characters (36x21 of them, 288x168 pixels: the screen's
left half), computed from a sine table
into bank 4 with `dma_copy_far` and placed with `fcm_putglyph`; each pixel is
one of 64 palette entries set to a colour wheel, as is the bar of 32
characters below it. It moves by palette cycling alone: each frame the 64
entries are rewritten one step further round and nothing on the screen
changes. Keys: SPACE pause, RUN/STOP quit. `make check` builds a test that
runs 100 frames, then reads cells back and reports on the screen.

![fcm_graphics](images/fcm_graphics.png)

### fonts

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/fonts) —
[font45](../bin/font45.md) and `<font.h>`: the Makefile converts one TrueType
font (Russo One, SIL Open Font License) three ways and makes a segment
display's font, and the program shows all four on conio's full-colour screen
(`fcm_enable`). The title is 80 pixels, 2 bpp, its five letters alone
(`--map` moves them to five codes in a row): drawn in layers by
`font_draw_bitmap` into a buffer (a drop shadow, a one-pixel outline, the
letters, each letter in its own palette entries, a ten-band gradient down
them) and copied into full-colour characters. The letters fade in one after
another, then a highlight sweeps across them again and again: only the
palette changes. The paragraph, a proportional 2 bpp font, is typed into
another block of characters a letter at a time by `font_draw_fcm`. The
counter is a 16-segment display's digits (`--segments 16 --fcm`, a glyph
set), unlit segments dim, put by `font_put_cells` each frame. conio's own
text is in an 8x8 charset made from the same font (`--charset screencode
--center`, `font_install`, `font_select`). Any key quits; `make check` builds
`fontscheck.prg`, which runs 50 frames, reads the title's cells and glyph
bytes back and reports.

![fonts](images/fonts.png)

### tgi_demo

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/tgi_demo) —
cc65's TGI (`<tgi.h>`) on the MEGA65, written as a cc65 TGI program is: the
driver installed (`tgi_install(tgi_static_stddrv)`), `tgi_init`, then only
`tgi_*` calls, so it ports to and from the other TGI platforms unchanged; the
drawing follows the driver's resolution and colours (`tgi_getmaxx`,
`tgi_getcolorcount`). It runs twice: on the standard driver, 320x200 with
256 colours (VIC-IV full-colour characters, a byte a pixel), then on the
640x200 one with 16 (`tgi_static_ncm640`: nibble-colour characters, 4 bits
a pixel). The first screen of each shows the drawing functions: the first
32 palette entries (or all 16) as bars, lines clipped at the screen's edge,
circle, ellipse, arc and pie slice (the circle's x radius doubled at 640,
its pixels being half as wide), and bitmap text at 1x, 2x and turned
(`TGI_TEXT_VERTICAL`). A key goes on to `tgi_bar`'s fill patterns (a
cc45 extension: `tgi_setpattern_mono` for eight one-colour patterns,
`tgi_setpattern` for a pattern of colours, two bars side by side meeting
without a seam, a transparent pattern over stripes; `tgi_setsolid` back to
the colour), copied by DMA. A key loads the two-page driver by name
(`tgi_load_driver("mega65-fcm2.tgi")`, `"mega65-ncm2.tgi"`) and turns two
stars, each frame drawn on the page not shown, then shown
(`tgi_setdrawpage` / `tgi_setviewpage`). A key goes on; `tgi_unload` puts
the text screen back. `make check` builds a test that runs both modes, 50
frames each, then reports on the text screen; `tgi_demo640.prg` is the
640x200 part alone, and `make patterns` builds the pattern page alone
(`tgi_patterns.prg`, `tgi_patterns640.prg`).

![tgi_demo](images/tgi_demo.png)

![tgi_demo's fill patterns](images/tgi_patterns.png)

![tgi_demo at 640x200](images/tgi_demo_640.png)

![tgi_demo's fill patterns at 640x200](images/tgi_patterns_640.png)

### vector_fonts

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/vector_fonts) —
the toolchain's Hershey vector fonts drawn by `<tgi.h>`. Four of the fonts it ships (`futural`, `timesr`,
`scripts`, `gothiceng`; `font45 path` finds them) go on the program's disk as USR files, with the fonts' `COPYING`
(their licence wants its acknowledgements with the font data). Each is loaded with `tgi_load_vectorfont`, a line
drawn in it at text scale 1 and freed (`tgi_free_vectorfont`); the last line is futural at scale 2, in yellow. A
key goes back to the text screen. `make check` builds a test that draws them without waiting and prints how many
loaded.

![vector_fonts](images/vector_fonts.png)

### tgi_images

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/tgi_images) —
`<tgi.h>`'s images (a cc45 extension, after BGI's `getimage` / `putimage`;
#756). An image is a rectangle of pixels in vertical stripes, pixel (x, y)
of a w x h image at `data + x * h + y`: the layout of the draw page's own
pixel columns, so `tgi_putimage` copies each column with one DMA job. The
example makes a ball in that layout directly (a C array, colour 0 its
transparent background), stamps it over a striped backdrop with
`TGI_PUT_MASK` (the DMA's transparency keeps the stripes around it), then
at twice, 3/2 and half its size, 4 times as wide and stretched tall with
`tgi_putimage_scaled`, and bounces one across the bottom: each frame what
it covered goes back (`tgi_putimage` of what `tgi_getimage` saved), then
the backdrop under its new place is saved and the ball drawn. A key quits.
`make check` builds a test that runs 200 frames, takes the ball away and
checks the backdrop came back as it was and a stamped ball is the image,
then reports on the text screen.

![tgi_images](images/tgi_images.png)

### bob_demo

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/bob_demo) —
`<bob.h>`'s software sprites ("bobs", #756). Ten balls bounce over a picture
on the 320x200 TGI screen: bobs of a set on `bob_blit`, drawn into the page
by DMA (`tgi_putimage`, a job a column, colour 0 transparent), each one's
background saved first and put back the next frame (`BOB_ERASE_SAVE`), in
depth order: a ball lower on the screen is nearer, so its depth is its y
(`bob_depth`). Each ball spins, an animation of four images with the
highlight going round (`bob_anim`, `BOB_ANIM_LOOP`), and two balls that
touch (`bob_hit`, hit boxes inside the round) bounce apart. A star circles
above them all on a hardware sprite: a second set, on `bob_hw`. A key quits.
`make check` builds a test that runs 150 frames, takes the balls away
(`bob_done`) and checks the picture came back as it was, then reports on the
text screen.

![bob_demo](images/bob_demo.png)

### bob_rrb

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/bob_rrb) —
`<bob.h>`'s software sprites on the raster rewrite buffer (`bob_rrb`, #756).
Thirty spinning balls bounce over a picture on the 320x200 TGI screen without
being drawn into it: each is a GOTOX token and a character per column in
cells after each row of the screen (`TGI_IOCTL_RRB`), which the VIC-IV draws
over the picture as it builds each raster line, so nothing is erased. A ball
is placed to the pixel vertically by the token's Y offset, its image columns
of characters with a blank at each end (`bob_chars_from_rows`). Lower balls
are nearer (`bob_depth` by y), and a second set of three big balls, made
later, is in front of them all. A key quits. `make check` builds a test that
runs 150 frames, then checks the picture was never touched and `bob_done`
left only unused tokens, and reports on the text screen.

![bob_rrb](images/bob_rrb.png)

### particles

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/particles) —
`<particle.h>`'s emitters (#757) on the 320x200 full-colour TGI screen, at 50
frames a second. A fire burns at the bottom (the `particle_fire` preset: three
particles a frame, white to yellow, orange, red and grey over their lives) and
two torches beside it (a copy of the fire's style with fewer particles, a
narrower spread and shorter lives: a style is data). Fireworks go off at
random: 10 to 70 frames apart, now and then two at once, each a burst of 16 to
47 sparks (a copy of `particle_sparks` with the burst's own colours, speeds
and lives; speeds from near 0, so the sparks fill the burst) that fall and
bounce off the ground (the emitters' floor). Each burst takes an emitter of
its own, so the bursts still falling keep their colours. Every particle is a
pixel with the byte under it saved; each frame the emitters are erased in the
reverse order they were drawn, updated and drawn again. A key quits. `make
check` builds a test that runs 300 frames, clears the emitters and checks the
picture came back as it was, and reports on the text screen.

![particles](images/particles.png)

### comets

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/comets) —
`<particle.h>`'s emitters (#757) with `<bob.h>`'s software sprites (#756) on the
320x200 full-colour TGI screen, at 50 frames a second. Five balls bounce over a
picture: bobs on `bob_blit`, each one's background saved (`BOB_ERASE_SAVE`).
Each drags a fiery tail, an emitter of its own moved to the ball every frame,
its style a copy of `particle_fire` pointed away from the ball's way (turned
again when the ball bounces). Two balls that touch (`bob_hit`) blow up: a
`particle_explosion` burst at each, the balls hidden for a second, then back
somewhere else. Particles and bobs share the frame by order: the tails are
drawn, then the balls in front of them, then the explosions, and they are
erased in the reverse order, so every byte comes back as it was under it. A
key quits. `make check` builds a test that runs 300 frames, takes it all away
(`particle_clear`, `bob_done`) and checks the picture came back as it was and
balls blew up, and reports on the text screen.

![comets](images/comets.png)

### map_decode

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/map_decode) —
what the 45GS02 sees in its 64 KB for a memory configuration you set up,
drawn with TGI. The MEGA65 banks memory four ways, in order of priority (the
MEGA65 Book, "CPU Memory Banking"): the C64's `$01` port (BASIC, KERNAL,
the character ROM or I/O), the MAP instruction (each 8 KB slab of the lower
and upper 32 KB moved by an offset, in a megabyte of the 28-bit space), the
VIC-III's `$D030` ROM bits (C65 ROM at `$8000`, `$A000`, `$C000`, `$E000`),
and I/O at `$D000` above them all. You edit the MAP offsets, slabs and
megabytes, `$01` and `$D030` (nothing is actually remapped); the program
decodes each 4 KB block and draws the CPU's 64 KB as a bar coloured by what
is there (chip RAM labelled with its bank: `RAM 1`), the first 384 KB of chip
RAM (the ROMs in banks 2-3) with where each block reads from marked in its
colour and a line to it, the A / X / Y / Z a MAP needs (and
the first MAP that sets a megabyte), and the chosen block's 28-bit address
and what is there. Presets: the C64's `$37`, `$34` and `$33`, a cc45
program's `$35`, the C65 ROMs by `$D030`, the Book's MAP example and its
Ethernet buffer at `$6800`, bank 4 at `$8000`, bank 1 at `$0000`-`$7FFF`
(an offset moves only the slabs whose bit is set: the program says so when
one is set and no slab uses it). Keys: CRSR up / down chooses
a value, CRSR left / right or + / - changes it, 0-9 / A-F type it in hex, P
the next preset, Q quits. Four pages (any key goes back): F1 or `?` the keys
and a summary of the registers (MAP's A / X / Y / Z, `$01`'s bits, `$D030`'s
ROM bits, the priority); F3 or CTRL+D each block in detail (the CPU range,
the 28-bit address, which mechanism put it there, what is there); F5 or
CTRL+B a BASIC 65 program that sets the configuration up (`BANK 128`, the
routine POKEd to `$1600` from DATA, `SYS $1600`: dangerous, as BASIC 65 needs
its own map); F7, CTRL+M, M or RETURN that routine as machine code (`$D030`,
then `$01`, then a MAP for the megabytes if any, the MAP, EOM, RTS; interrupts
left off). B and D are hex digits, so their pages take CTRL; CTRL+M arrives
as 13, the same as RETURN. `make check` builds a test of the decoder and the
drawing (10 checks at `$C0C0`, the routine's bytes among them) and one that runs the editor by keys pressed
through the virtual key registers (`$D615`: through the keyboard scanner, as
typed), then checks the values, the screen and the pages each key opens (5 checks).

![map_decode](images/map_decode.png)

### glamlambs

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/glamlambs) —
Glam Lambs, a sheep makeover game by Kimberly Taylor. Catch an adult sheep in
full fleece, carry it to the salon and style it: wool dye, lipstick,
eyelashes, eyeshadow, rosy cheeks, headwear (a bow, a dotty bow, a flower, a
tiara or a top hat), a pearl necklace or a ribbon collar, and polished
hooves. Rams
seek out ewes, a lamb takes each trait from one of its parents, and the score
comes from the glam lambs born (more for later generations, double for the
season's trend) and the wool sold: the dye, the lipstick, the lashes and
any headwear score, the other styles are passed on too but only for the
look. The **styling studio** (chosen on the title page) has no clock, score
or shearer: it opens in the salon with a sheep in the chair, and back in
the field fire beside any other takes it straight there, for players who
just like dressing sheep up; RUN/STOP goes back to the title. Farmer Fergus comes out to shear full
fleeces, the made-up sheep first, which takes the makeup off. The screen is
80 x 25 multicolour characters (a multicolour pixel is square in 80 columns),
the glyphs (`gen_gfx.py`, from ASCII pictures; `gfx.h` is in the repository)
in a character set in bank 4, and the whole screen is built in two buffers
(the characters in the ROM's screen RAM at `$0800`, shown from a copy in bank
5) and copied out by DMA each frame. After a minute on the title page the
computer plays a season by itself.

The salon is a full-screen room: the sheep in a salon chair, life size, and
its face from the front in the vanity's mirror, so the whole look shows. It
is a picture in the VIC-IV's full-colour characters (8 x 8 pixels a
character, any of 256 colours a pixel) on a screen of two-byte cells
(`<seam.h>`), the score and message lines text on the same screen.
`gen_salon.py` draws it with Python's PIL (`make salon`; its output,
`salon.h`, `salon1.dat` and `salon2.dat`, is in the repository): 1,221
characters (76 KB) after identical cells are shared, loaded from the disk as
`GLAMSALON` (bank 4) and `GLAMSALON2` (bank 5, with the screen, the looks and
the palette) with `cbm_load_far`. The dye and the lipstick are palette
entries (sixteen shades of wool, eight of lipstick, rewritten from tables by
`palette_restore`), so the shading stays at any colour; the eyelashes, a
blink, a bow and a ram's horns are runs of cells copied over the room, in
profile and in the mirror at once; the mirror's bulbs take turns and
sparkles twinkle round whatever was just changed. The eyeshadow, the cheeks
and the hooves' polish are palette tones too; the headwear and the necklaces
are runs of cells swapped in. `gen_salon.py` checks that each group of
cells (the eyes, the horns, the headwear, the necklace) changes cells no
other one does, and that all 144 combinations are their groups' cells.
Without the two files the salon is the panel beside the field.

The game is three files: `main.c`, and `title.c` and `salon.c`, which are
**code overlays** (`#pragma cc45 overlay`): they take turns in one region of
bank 0, their code kept in bank 5 from `GLAMLAMBS.OV1`, which crt0 loads at
start. The title overlay also holds what runs only at the start, at a
season's end and at the exit; `glam.h` declares what the files share.

The music is a nine-voice band on SIDs 2-4, written as tune45 text
(`music.txt`): in the field the farm band plays Old MacDonald, Baa, Baa,
Black Sheep and Mary Had a Little Lamb in turn, and the salon has a slow bump
and grind. The text was written from the game's own band, which built the
bass, chords and drums from one-bar patterns, and plays as it did, frame for
frame: the trombone's slides into a note are glides (`g4^3`), the kick drum's
fall is a fast glide down, and a tick is a frame, so the lead lets go a
frame before each note. As data the band is 4.4 KB, more than the game has
room for, so `tune45 convert --bin --load-at 0` writes it as `GLAMMUSIC`, which
the game loads from the disk into bank 5 at start (`cbm_load_far` from
`<cbm.h>`) and plays from there
(`tune_play_far`). Coming back from the salon, the farm songs carry on where
they were: the game keeps the tune's position (`tune_ticks` modulo the
`TUNE_FARM_TICKS` of a time through) and `tune_seek`s to it. The sound effects
(bleats, a birth's arpeggio, clicks) stay on SID 1 with `<audio_sid.h>`.
Without the music file the game plays silently. Keys: cursor keys / WASD or
a joystick to walk, SPACE / RETURN / fire to grab, style and let go, M music
on / off, RUN/STOP quit. `make` builds `glamlambs.d81` (the program, its
overlay file, the music and the salon), `make demo` a self-playing version
(`make demo-studio` one that plays the studio), `make music` plays the band
on the PC.

![glamlambs](images/glamlambs.png)

![glamlambs salon](images/glamlambs_salon.png)

### tunes

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/tunes) —
The pfest game's music (its `music.txt`: 12 tunes on three voices, 2.8 KB)
played by the library's tune player, `<audio_tune.h>`. `tune45 convert`
turns the text into `music.c` and `music.h` as part of the build. The music
plays from a raster interrupt, as a game's would: `tune_update` runs in an
`__interrupt` handler once a frame (the player has no static allocation, so
ln45 allows it there), reached through a small stub at the KERNAL's `$0314`
vector that passes the other interrupts on. The main loop only draws: the
tunes, the one playing, and each voice's note (`tune_note`) as a bar. Keys:
CRSR or 1-9 a tune, SPACE stop/play, + - tempo, V vibrato, T G transpose, S
the game's "sick" music (faster, a wobble and a voice out of tune, made with
`tune_tempo`, `tune_vibrato` and `tune_detune`), RUN/STOP quit. `make play`
plays the music on the PC (`tune45 play`); `make check` builds a test that
plays from the interrupt for 150 frames and reports.

![tunes](images/tunes.png)

### drums

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/drums) —
A SID band and a sampled drum kit, both from one `music.txt` played by the
library's tune player (`<audio_tune.h>`): a bass through the filter, a lead
with a wave table, arpeggio chords, and two digi voices (`d1:`, `d2:`) on the
audio DMA: kick and snare, and the hi-hats at 16 kHz, cut out of one CC0 kit
(`samples/SOURCE.txt`) with `sample ... from= len=` lines. `tune45 convert`
makes `music.c` and `music.h` as part of the build, the samples (8-bit, in
`tune_sample_bank`) too; the program gives them to the player
(`tune_samples`) and the audio DMA's channels 2 and 3 (`tune_digi_channels`),
updates the music in its main loop, and shows each voice's note and each drum
channel's sample. Keys: SPACE stop/play, + - tempo, RUN/STOP quit. `make play`
plays the music on the PC (`tune45 play`); `make check` builds
`drumscheck.prg`, a test that plays 240 frames and reports.

![drums](images/drums.png)

### forth

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/forth) —
A tiny Forth: a calculator you can program. Numbers go on a 16-bit stack,
words act on it (`2 3 + 4 * .` prints 20); `: sq dup * ;` defines a new word,
with `if`/`else`/`then`, `do`/`loop`/`i`, `begin`/`until`, variables and
constants; `*/`, `sqrt`, `hex`/`decimal`. A definition compiles to threaded
code that the inner interpreter runs with GCC's computed goto, one jump per
word (`goto *ops[code[ip++]]`); statement expressions, case ranges and a
nested function appear too. The picture shows the demo lines it runs at
start; type more at the keyboard, BYE or RUN/STOP returns to BASIC.

![forth](images/forth.png)

### far_scroller

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/far_scroller) —
A 400x25 landscape map allocated with `far_malloc` in bank 4, outside the
program's 64 KB, scrolled with one `dma_copy_far` per row each frame (the sky
at half speed: parallax); colours written straight into colour RAM at
`$FF80000` with `dma_fill_far`.

![far_scroller](images/far_scroller.png)

### text_scroller

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/text_scroller) —
A horizontal text scroller in C and assembly (arguments through shared
variables, so both calling conventions work), with a bouncing ball (hardware
sprite 0 through `<sprites.h>`) that passes in front of and behind the
reverse-video message.

![text_scroller](images/text_scroller.png)

### sprite_demo

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/sprite_demo) —
"The Farmer and the Fish", a short and silly movie: the VIC-IV's 8 hardware
sprites through `<sprites.h>` over a TGI picture drawn once. The lake ripples
by changing its 16 water colours every few frames; the sky follows the time
of day (a violet and orange dawn, near-white light from mid-morning to noon,
an orange sunset, dusk). The sun rises from behind the left hills and sets
behind the right ones (its image clipped where the land is in front: a sprite
behind the picture would be behind the whole sky too), with a silver glint
on the water below it (16 colours in V400 rows, twinkling through its second
colour set); a farmer (16 colours, expanded) walks onto the
dock and casts: the line is a tall sprite whose length is `sprite_height`; a
fish bites when its box meets the line's (`sprite_overlap`) and is reeled in;
the farmer cheers and leaves; night falls: THE END. A cloud
(64 wide, expanded) and thin wisps repeated across the sky (`sprite_tile`) are
alpha-blended on a MEGA65 (xemu does not show it); a bird flaps by. The sprites
take their colours from a palette bank of their own (`sprite_palette_bank`),
so the picture keeps its 256. It plays again until RUN/STOP; `make check`
plays it once and reports.

![sprite_demo](images/sprite_demo.png)

### game_of_life

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/game_of_life) —
Conway's Game of Life on the 80x25 text screen: 2D arrays, signed neighbour
offsets, direct screen RAM writes.

![game_of_life](images/game_of_life.png)

## Graphics and hardware registers

### palette_fade

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/palette_fade) —
C and assembly together: an assembly routine scales the VIC-IV palette's R/G/B
values by a fade level the C code steps up and down (shown mid-fade).

![palette_fade](images/palette_fade.png)

### vic4_colors

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/vic4_colors) —
A volatile struct overlaid on the border and background colour registers
(`$D020`/`$D021`), stepped through a few colours (shown part way), ending on
white with black text.

![vic4_colors](images/vic4_colors.png)

### bitfield_registers

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/bitfield_registers) —
VIC-III/VIC-IV control registers (`$D031`, `$D054`) as bitfield structs: reads
and changes single bits by name, enables sprites, writes characters with
VIC-III attributes.

![bitfield_registers](images/bitfield_registers.png)

### memset_screen

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/memset_screen) —
Fills screen RAM with each character code 0-255 in turn with `memset`.

![memset_screen](images/memset_screen.png)

## Programs that print

### https_get

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/https_get) —
A page over HTTPS: `RUN "HTTPSGET" : REM EXAMPLE.COM/` (the host and path
from the BASIC line). DHCP, DNS, a TCP connection to port 443, the TLS 1.3
handshake (`<tls.h>`, about 3.5 s), an HTTP/1.0 GET, and the response
printed, headers then page, until the server closes; text goes out in
ASCII and comes back to the screen in PETSCII. The certificate is not
checked. Bank 0 is tight with the TLS client and the network stack, so it
uses `NET_FRAME_SIZE(590)` and prints with `putchar` rather than `printf`.
`make` also writes `https_get.d81`; `-DHTTPS_LOG='"a.b.c.d"'` sends each
line to a PC (UDP 6666) too. Checked on a MEGA65 against example.com;
`make test` runs it without a host only.

### wget

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/wget) —
A page over HTTP or HTTPS with `<http.h>`: `RUN "WGET" : REM EXAMPLE.COM/`,
`RUN "WGET" : REM HTTPS://EXAMPLE.COM/`, or with a file name after a comma
(`... : REM HTTPS://EXAMPLE.COM/, PAGE`) to save the page into a sequential
file on drive 8. `http_get` follows redirects and undoes chunked transfer
coding; each header line is shown as it comes (`http_header`), then the
page. `HTTP_HTTPS;` links the TLS client; to fit bank 0 with it the frame
buffers, the client's and its own go in `$1600`-`$1EFF`
(`NET_FRAME_SIZE(590)`, `HTTP_BUFFERS_AT(0x1AA0)`, `#pragma section` at
`$1D28`), it keeps 2 sockets (`NET_SOCKETS(2, 1536)`: 122 bytes less), and the file is written
with the KERNAL's own calls (`cbm_k_*`), not `stdio`. `-DWGET_LOG='"a.b.c.d"'`
sends each line to a PC (UDP 6666). Checked on a MEGA65 against example.com
(HTTP and HTTPS) and httpbin.org (redirects, chunked), and saving to a D81
attached as drive 8 (the page read back from the disk); `make test` runs it
without a URL only.

### sshterm

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/sshterm) —
An SSH terminal: `<ssh.h>` and `<vt100.h>` in one program in bank 0, no
overlays. `RUN "SSHTERM"` asks for the host (`a.b.c.d[:port]`), user and
a private key's file on drive 8 (Ed25519, OpenSSH's format, no passphrase),
shows the server's host key (SHA-256, hex), logs in with the key (or a
password: without a key, or when the server refuses it) and opens a
shell as an xterm of 80 x 25: vi, less, top, colours; the cursor keys,
F1-F4, RUN/STOP and CTRL+letter go to the shell. To fit, it puts the
client's work areas in BASIC's memory (`SSH_LOW_RAM`), the screen in bank 5
(`vt_screen`), its own buffers at `$1AA0` and `$1D00` and code up to `$CFFF`
(as every program may), so it resets the
MEGA65 at the end instead of returning to BASIC; host names are not looked
up (DNS would not fit). `make test` only builds it (it needs a network and
a server); `demo.sh` (`make demo`) checks it on a MEGA65 unattended: OpenSSH
in a container on the PC, the `-DDEMO` build sent with etherload, a key
login, the window sizes, the `ls --color` and vi screens and the exit status reported to the
PC and checked. Checked on a MEGA65, interactively and by the demo.

### sshkeys

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/sshkeys) —
SSH keys on the MEGA65: `RUN "SSHKEYGEN"` makes an Ed25519 key pair and
writes it to drive 8 in OpenSSH's files (`id_ed25519`, `id_ed25519.pub`; no
passphrase), or shows a key file's public line, with OpenSSH's fingerprint;
`RUN "SSHCOPYID"` logs in to a server with the password and puts a public
key's line into its `~/.ssh/authorized_keys`, as `ssh-copy-id` does, so
that sshterm logs in with the key. `make test` runs sshkeygen's demo in xemu
and has `ssh-keygen -y` read the files it wrote; `demo.sh` (`make demo`)
checks sshcopyid on a MEGA65 against sshterm's OpenSSH container (the
password login, the copy, then a login with the key). Checked on a MEGA65.

### weather

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/weather) —
The weather in a line from wttr.in over plain HTTP: `RUN "WEATHER" : REM
LONDON` asks for `http://wttr.in/LONDON?format=3` and shows the answer, its
weather symbol (an emoji in UTF-8) as words. Without `HTTP_HTTPS` no TLS is
linked: the program ends at `$7E00`.

### ping

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/ping) —
ICMP echo over the Ethernet port, as the ping command: `RUN "PING" : REM
WWW.CNN.COM` (or `REM host, count`; `main`'s `argc` / `argv` from the BASIC
line, the `REM` keeping BASIC from making keywords of the name). It starts
the network (`net_init`, `net_dhcp`), looks the name up (`gethostbyname`),
pings it once a second with 56 data bytes (`net_ping`: the reply waited
for, its round trip timed by `clock_us`, frames refined by the raster line)
and prints each reply and the statistics; a key stops it. `make` also writes `ping.d81` with PING on it; sent with
etherload instead, `RUN : REM WWW.CNN.COM`. Checked on a MEGA65; `make test`
runs it without a host only (its usage), not on xemu's network.

### traceroute

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/traceroute) —
The routers on the way to a host, as the traceroute command: `RUN "TRACEROUTE" : REM WWW.CNN.COM` (or `REM host,
hops`). It starts the network (`net_init`, `net_dhcp`), looks the name up (`gethostbyname`), then sends ICMP echo
requests with a time to live of 1, 2, 3 ... (`net_ping_ttl`): each router where one runs out answers "time exceeded"
(#881), and `net_ping` gives its address and round trip; three a hop, `*` for none in 2 s, until the host's echo
reply (or `!H` / `!N` / `!P` for a destination unreachable). `make` also writes `traceroute.d81`. `make test` runs it
without a host only (its usage).

### chat

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/chat) —
UDP messages between the MEGA65 and a PC: `RUN "CHAT" : REM 192.168.1.96` (or `REM host, port`; 6000 unless given),
and `nc -u -p 6000 <mega65> 6000` on the PC. It starts the network (`net_init`, `net_dhcp`), looks the name up
(`gethostbyname`), binds a UDP socket and serves the keyboard and the network in one loop (`net_select` with
`NET_KEYBOARD` beside the socket): a line typed is sent when RETURN is pressed, each datagram that comes shown with its
sender above the line being typed; ASCII on the wire. `make` also writes `chat.d81`. `make test` runs it without a host
only (its usage); `make demo` checks it on a MEGA65 (`demo.sh`: UDP both ways with the PC, the text's case kept).

### fortune

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/fortune) —
A TCP server: `RUN "FORTUNE"` (port 23, or `REM port`), then `telnet <mega65>` on the PC: a fortune, then each line
typed sent back until `quit`. `socket`, `bind`, `listen`, `accept`; `net_select` waits for the listening socket, up
to three connections and the keyboard (a fourth is told "Busy": `NET_SOCKETS(5, 1024)`); telnet's options refused
(`IAC WONT` / `DONT`), a 255 sent back doubled. `make` also writes `fortune.d81`. `make test` runs it to its banner
(xemu has no network for it); `make demo` checks it on a MEGA65 (`demo.sh`: three connections at once from the PC with
telnet's negotiation, a fourth refused, the lines echoed, `quit`).

### ntptime

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/ntptime) —
The network's time beside the RTC's: `RUN "NTPTIME"` (the NTP server DHCP gave, else pool.ntp.org), `RUN "NTPTIME" :
REM TIME.GOOGLE.COM`, or `REM POOL.NTP.ORG, -5` with the RTC's time zone (hours from UTC, or `+5:45`). It starts the
network (`net_init`, `net_dhcp`), asks the server (`net_sntp`), reads the RTC (`clock_gettime`) and shows both and how
far apart they are; Y sets the RTC (`clock_settime`) at the start of the network's next second, timed by `clock_us`.
`make` also writes `ntptime.d81` with NTPTIME on it. `make test` runs `make check`'s build: a fixed network time shown,
no network.

### hello_world

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/hello_world) —
The smallest program: `puts("hello world")`. Its Makefile compiles with `cc45 -c` and links with `ln45 -basic`; `cc45 -O2 hello.c -o hello.prg` does the same in one step.

![hello_world](images/hello_world.png)

### hello_linked

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/hello_linked) —
The same build (`cc45 -c`, then `ln45`) with a few library calls (`itoa`,
`printf`, `strlen`).

![hello_linked](images/hello_linked.png)

### ext_tour

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/ext_tour) —
cc45's extensions to C, one per line: each is a short function that uses
it (struct methods and operators, `break N`, `continue <value>`, `repeat`,
`__unlikely` / `__builtin_expect`, `__pure`, `__zp`, `__cpu`/`__flags`, `__bit`/`__bits`, `__jsr`, `#pragma section`/`__section`, `__fastcall__`, string
encodings, `optimize(off)`, `__noescape`, vectors, `long long`/`__int(N)`,
`_Complex`, builtins, `#pragma weak`, `push_macro`) and checks its result.
The uses are marked `EXT:` in the source. `make check` builds it with both
calling conventions (`__CC45_STACK__` in the `-fno-zpcall` build) and runs
both in xemu.

![ext_tour](images/ext_tour.png)

### multi_module

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/multi_module) —
A program in three C files with a shared header, compiled separately and
linked with ln45; prints the results of its vector functions and its own
checks.

![multi_module](images/multi_module.png)

### overlays

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/overlays) —
Code overlays: three tools (a prime sieve, the Towers of Hanoi, text
statistics), each a file with `#pragma cc45 overlay(name)`, share one
region of memory; ln45 writes their code to `OVLDEMO.OV1`, which the
program loads into bank 5 at start, and a call copies the overlay it
needs into the region by DMA. The text statistics call the prime sieve's
overlay and back; each section shows which overlay the region holds.
`make` also builds `ovldemo.d81` with both files (`make run`).

![overlays](images/overlays.png)

### mapped_overlays

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/mapped_overlays) —
Mapped code overlays (ln45 `--overlay-map`) checked at work. The 45GS02
runs only what it sees in its 64 KB, so far code means changing what it
sees. Here three overlays (`red`, `green`, `blue`) stay in bank 5, where
the program loaded `MAPDEMO.OV1`, and a call maps the window `$6000`–`$7FFF`
to the one it needs. Each overlay reports the window address of a byte of
its own code and the MAP registers at that moment. The program then checks,
from both sides (the CPU through MAP, and DMA directly), that:
1. MAP translates each overlay to its own place in bank 5;
2. the bytes there are the overlay's code;
3. a store through the window changes bank 5, and a change made in bank 5
   is seen through the window without a reload;
4. an overlay that calls another gets the window back.

It ends with `MAPPED OVERLAYS: 6/6 PROVEN`. Linked as copied overlays, only
2/6 pass, because the code would then run from one copy in bank 0. The
comments in `main.c` walk through the call path. `make` builds
`mapdemo.d81`.

![mapped_overlays](images/mapped_overlays.png)

### far_functions

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/c/far_functions) —
`__far` functions: their code is kept in bank 5 and mapped into the
window `$6000`–`$7FFF` when called, with no pragma and no linker option.
Three files mix resident and far code:
- far math functions (a sieve whose table stays resident, `fib`, `gcd`
  with a static far helper);
- far text functions that call the resident library (`isalpha`, `printf`);
- a far `checksum` in `main.c`, beside a resident function with the same
  code.

Each result shows the automatic overlay (`far1`) that ran it. `make`
builds `fardemo.d81`; the map file `fardemo.map` shows the overlays and the
stubs.

![far_functions](images/far_functions.png)

### unit_convert

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/unit_convert) —
Miles/kilometres conversion in 32-bit fixed point (`long`), with `sprintf` and
`puts`.

![unit_convert](images/unit_convert.png)

### ctype_demo

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c/stdlib/ctype_h) —
`<ctype.h>` on PETSCII: classifies a few characters and converts their case.

![ctype_demo](images/ctype_demo.png)

## BASIC and C

### c_routines

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/mega65/basic/c_routines) —
A BASIC 65 program (basic45 source with labels) that calls C functions:
`basic45 --link routines.c menu.bas` compiles the C file with cc45 and links it
after the BASIC program. The picture shows its results and the prompt for the
next part.

![c_routines](images/c_routines.png)

## Library checks

These programs check standard library functions and return 0 (in A, and as
the exit status at `$FD/$FE`) when they all pass; most print nothing, so
their screen is BASIC's `READY.` (test_gets and test_ftoa print what they
check).

| Program | Checks | Source |
|---------|--------|--------|
| test_atoi | `atoi` | [stdlib_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/stdlib_h/test_atoi.c) |
| test_itoa | `itoa` | [stdlib_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/stdlib_h/test_itoa.c) |
| test_gets | `gets`, `gets_s` (a typed line: the keys preloaded) | [stdlib_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/stdlib_h/test_gets.c) |
| test_ftoa | `ftoa`, `heapfree` | [stdlib_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/stdlib_h/test_ftoa.c) |
| test_memops | `memset`, `memcpy`, `memcmp` | [string_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/string_h/test_memops.c) |
| test_strchr | `strchr`, `strrchr` | [string_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/string_h/test_strchr.c) |
| test_strcmp | `strcmp` | [string_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/string_h/test_strcmp.c) |
| test_strcpy | `strcpy` | [string_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/string_h/test_strcpy.c) |
| test_strlen | `strlen` | [string_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/string_h/test_strlen.c) |
| test_min_max | `min`, `max` | [math_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/math_h/test_min_max.c) |
| test_gcd_lcm | `gcd`, `lcm` | [math_h](https://github.com/CTalkobt/m65compiler-examples/blob/main/c/stdlib/math_h/test_gcd_lcm.c) |

![test_strlen](images/test_strlen.png)

## Assembly

[`examples/mega65/asm/zpcall_prototype.s45`](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/asm/zpcall_prototype.s45)
is a stand-alone assembly prototype of the ZP parameter-block calling
convention from early in the project (parameters at `$03`-`$12`; cc45's
convention now uses `$10`-`$2F`, see
[calling conventions](../architecture/calling-conventions.md)): nested calls,
a 32-bit result in A/X/Y/Z, an ltoa-style conversion.

## The C64 and the C64 Ultimate

### colony_rescue

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c64/c/colony_rescue) —
a horizontally scrolling rescue shooter. Raiders drop out of the sky to carry off
the colonists; shoot them down, catch a colonist as they fall or land beside one,
and fly up to three back to the base. The main loop waits for raster lines to
split the screen (the score bar and scanner stay still while the playfield
scrolls a pixel at a time); the VIC-II sees bank 3, with a character set of ROM
letters and tiles of its own; all eight sprites, the collision register and three
SID voices; joystick in port 2. It keeps to 50 frames a second: rows drawn only
when they change, through pointers indexed with Y, and the frame's work placed
around the beam. A demo plays itself on the title screen.

### sid_tunes

[Source](https://github.com/CTalkobt/m65compiler-examples/tree/main/c64/c/sid_tunes) —
a six-voice tune (tune45 text) played by `<audio_tune.h>`, `tune_update` once a
frame from the main loop. Voices 1-3, SID 1's, are the whole tune on a stock C64
(`make`); built for a C64 Ultimate (`make MACHINE=c64u`), `sid_detect()` finds
the SIDs its menu maps and voices 4-6 sound on the second. The screen shows the
SIDs found and each voice's note.
