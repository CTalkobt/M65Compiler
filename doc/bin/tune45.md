# tune45 — Music for the Tune Player

`tune45` turns music written as text (or a MIDI file) into the data of the library's tune player, `<audio_tune.h>`; plays it on the PC, in xemu or on a MEGA65; composes new tunes; imports MIDI files, tracker modules (MOD, XM, S3M, IT) and C64 `.sid` tunes as text; and plays sampled sound as the audio DMA does. The player itself is in the standard library ([stdlib.md](../architecture/stdlib.md), `audio_tune.h`), also the C64's (`cc45 --target=c64`: the same data, no digi voices), and `convert --sid` writes a PSID file for a C64's SID; the example `examples/mega65/c/tunes` plays the pfest game's music with it from a raster interrupt, and `examples/mega65/c/glamlambs` loads its band's music from the disk into bank 5.

## Usage

```bash
tune45 convert music.txt -o music.c          # C source and music.h (--bin, --asm)
tune45 convert music.txt --sid -o music.sid  # a PSID file: the tunes on a C64's SID
tune45 list music.txt                        # each tune's size and length
tune45 play music.txt [--tune march]         # on the PC (reSIDfp), --emulator, --send, --wav
tune45 play tune.sid [--song 2] [--length 60] # a C64 tune as it is: its player run into reSIDfp
tune45 create --genre jazz --length 16 -o song.txt
tune45 import song.mid -o song.txt           # convert, list and play take a .mid too
tune45 import song.mod -o song.txt           # a MOD (or XM, S3M, IT) as text: SID instruments, samples kept
tune45 import tune.sid --song 2 -o tune.txt  # a C64 tune: its player run, the SID registers it writes as text
tune45 import song.mod --report              # a MOD's samples weighed for the SID; --extract <dir>
tune45 import song.mod --audition [n]        # each sample: the original, the SID, both; then sid or sample?
tune45 sample growl.pak --rate 8000          # sampled sound as the audio DMA plays it
tune45 trace music.txt --tune march          # the model's registers a frame (for tests)
tune45 -V | --version
tune45 -h | --help
```

`-v` … `-vvvv` anywhere among the arguments log on stderr as `[tune45:LEVEL] …` (the toolchain's format, `include/Logger.hpp`); cumulative, at most `-vvvv`; `-v0` off: the tunes and instruments read, the file written, the player program built (`-v`); each tune's voices and data size, the commands run (`-vv`).

In a makefile:

```make
music.c music.h: music.txt
	tune45 convert music.txt -o music.c
```

and in the program:

```c
#include <audio_tune.h>
#include "music.h"
...
tune_play(tune_march);            /* or tunes[TUNE_MARCH] */
for (;;) { wait_frame(); tune_update(); }   /* or in a raster __interrupt handler */
```

## The text format

The pfest game's `music.txt` format, which `tune45` accepts unchanged, with optional additions.

```
; a comment                        (a line ending in \ goes on)
wavetable snare noise pulse:-12 pulse:-19 pulse:-24
instrument calliope pulse 09 a6 0600 1 1
instrument kick     pulse 08 00 0800 0 0 slide=-47
instrument drum     pulse 00 f0 0800 0 0 hr=1 table=snare
instrument fbass    saw   00 f8 0800 0 0 hr=2 filter=lp res=12 cutoff=200 fsweep=12
sample kick  drums/kick.wav rate=8000
sample snare drums/snare.wav
sample hat   drums/hat.wav gain=60
tune march 5 loop 8
v1: @calliope c5:2 e5:2 g5:2 e5:2 | f5:2 a5:2 g5:4 | ...
v2: @bass c3:4 g2:4 | ...
v3: @stab r:2 e4:2 r:2 g4:2 | ...
d1: kick:2 hat:2 kick+snare:2 hat:2 | ...
```

| Line | Meaning |
|------|---------|
| `instrument <name> <wave> <ad> <sr> <pulse> <vibrato> <gap> [pwm=n] [vdelay=n] [slide=n] [vspeed=n] [hr=n] [tail] [free] [pwrun] [cutrun] [pwlo=x pwhi=x [pwsaw]] [filter=m res=n cutoff=x fsweep=n] [table=name]` | `wave`: `tri`, `saw`, `pulse`, `noise`, joined by `+` (`pulse+saw`), or a hex control value. `ad`, `sr`: the envelope's nibble pairs, hex. `pulse`: pulse width, hex `0`-`fff`. `vibrato`: depth 0-15 (`(frequency >> 8) * depth * triangle / 2`, a triangle over 8 frames). `gap`: ticks the note is released before the next event (staccato). `pwm`: pulse-width change a frame, signed (bouncing between `$200` and `$E00`). `vdelay`: frames before the vibrato starts. `slide`: pitch change a frame, signed, in 16ths of the frequency register (stopping at 0 and `$FFFF`; a falling kick drum). `hr`: hard restart, 0-3 frames: that many frames before the voice's next note (not a tie or a rest) its gate goes off and AD/SR to 0, so the envelope is at rest when the note starts (no ADSR bug: every note's attack the same). `filter`: `lp`, `bp`, `hp`, `notch`, or joined by `+`: a note of the instrument sets its chip's filter (`cutoff` hex `0`-`7ff`, default `400`; `res` 0-15; `fsweep` the cutoff's change a frame, signed, stopping at `0` and `7ff`) and routes the voice through it; a note of an unfiltered instrument takes its voice out. The filter is the chip's (three voices): the last filtered note on it sets it. `table`: a wave table. `tail`: its effects (arpeggio, sweeps, slide, vibrato, the wave table) go on through the release, after the gate is off (a C64 player's sound that rings on and changes). `free`: its pulse-width sweep goes straight on, stopping at 0 and $FFF, instead of bouncing at $200 and $E00. `vspeed`: frames a step of the vibrato's triangle, 1-16 (1: its 8 frames a swing; 10: 80). `pwrun`: a note leaves the pulse width and its sweep as they are (`pw:` sets them), and the sweep goes on in rests (a sweep running across the notes, as a C64 player's). `cutrun`: its note sets its chip's filter mode, resonance and routing but leaves the cutoff and its sweep as they are (`cut:` sets them). `pwlo`, `pwhi` (hex): a pulse-width cycle: its sweep turns at these limits (at them: going up at `pwhi`, down at `pwlo`; whole 16ths), instead of $200 and $E00; `pwsaw`: a sawtooth, from the top back to the bottom (from the bottom to the top going down). With `pwrun` the cycle runs on across the notes. A tune with a cycle has 19-byte instruments (their limits at the end) |
| `sample <name> <file> [rate=hz] [gain=percent] [from=s] [len=s] [note=n] [loop[=s]]` | A sound for the digi voices: WAV, AU, MP3 (MP4, OGG, FLAC ... by `ffmpeg`), the path from the text file's directory; mixed to mono and made 8-bit (unsigned) at `rate` (default: the lowest that keeps 99.9% of it, at most 12000 Hz: `pack45 --suggest-rate`; a hi-hat or cymbal is nearly all high frequencies: give it 16000 or so); `gain` scales it (100). `from` and `len` (seconds, with a fraction) cut a part out (one hit of a kit in one file), its end faded over 5 ms. `note`: the note it sounds at its rate (default `c4`), for pitched hits. `loop`: it loops from its start to its end until a stop or the next hit (`loop=0.25`: from 0.25 s in; a mix of several samples plays once) |
| `d1:` ... `d4:` | A digi voice, in order: samples on the MEGA65's audio DMA, a channel each. Tokens: `name:ticks` a hit, `name:note:ticks` a hit at a note (`piano:g4:4`: the same bytes at a rate 2^(semitones/12) times the sample's, from its `note=`; every pitch shares one copy in the bank), `a+b:ticks` samples hit together, `r:ticks` / `~:ticks` (the sample rings on), `-:ticks` the channel stopped (a loop ended, a sample cut), `vol:n` the voice's volume from here, 0-64 (no time; also the sample sounding: a slide is a `vol:` a tick), `\|` a bar line. A channel plays one sample: the next hit cuts the one before short (tune45 warns of each hit that is cut, and by how much), so samples hit together are mixed by tune45 into one (`kick+snare`: the samples at the highest of their rates, added, clipped; each combination once, in any order). A tune's digi voices are as long as its SID voices; a tune may have only digi voices |
| `wavetable <name> <step> ... [loop <n>]` | A step a frame from the note's start (1-64): a waveform (as an instrument's) and `:semitones` from the note (`pulse:-12`; signed). After the last step, step `n` (from 1) again, or the last held. A step's waveform replaces the instrument's; semitones other than 0 set the pitch from the note (with an arpeggio, added to it), 0 leaves the pitch to the glide, slide and vibrato. A drum: `noise pulse:-12 pulse:-19`; a chord buzz: `pulse saw pulse:12 saw:12 loop 1`. Defined before an instrument names it |
| `pattern <name>: <tokens>` | A part a voice plays where it says `*name` (`*name*3`: three times running, 1-255; `*name+5`, `*name-2*4`: its notes and legato notes so many semitones up or down, -127..127, a SID voice's): its tokens as a voice's (a SID voice's or a digi voice's, as the voice calling it; no calls in a pattern). In the data once (for each kind of voice that calls it), called and returning: a repeated phrase costs its bytes once. Ticks and bars are counted through the calls. Defined before a voice calls it |
| `tune <name> <frames per tick> loop\|once [ticks a bar]` | The name is a C identifier. Frames per tick may have a fraction (`6.25`: 8.8 fixed point). With ticks a bar, every bar between `\|` marks must be that long |
| `v1:` ... `v12:` | A voice, in order. Tokens: `note:ticks` (`c4` is MIDI 60, middle C; `c#4`, `eb4`, octaves -1 to 9), `r:ticks` a rest, `~:ticks` the note held longer (a tie), `@name` an instrument, `arp:a,b` an arpeggio (the note, +a, +b semitones, a frame each; `arp:off`), `note^s[,k]:ticks` a glide, `~note:ticks` a legato note (the pitch changes, the note goes on: no new envelope, instrument or wave table), `arp2:a` a two-note arpeggio (the note and +a, a frame each), `pw:hex[,s]` the pulse width from here and its sweep a frame (signed; free: on to 0 or $FFF and stopping), `cut:hex[,s]` the voice's chip's filter cutoff (0-7ff) and its sweep a frame (both no time), `vol:n` the voice's chip's volume (0-15, the mode bits kept), `filt:on` / `filt:off` the voice routed through its chip's filter or not, nothing else changed (kept through the notes of unfiltered instruments from then on), `mod:n` BASIC 65's modulation (from each note and rest the frequency $20 a frame up for n frames, down for 2n, up for 2n, ...; on through the release; 0 off), `port:n` BASIC 65's portamento (each note from the last one's frequency, n × $50 a frame towards its own; 0 off) (these four no time: BASIC 65's `PLAY` U, X, M, P), `\|` a bar line, `\|:` the voice's loop point (a looping tune goes on from there at its end, not from its start: an intro before it; once a voice, not in a pattern; a bar line too where a bar has begun; the voices' loops, from `\|:` or their start to their end, as long; voices may loop from different ticks), `tempo:f` the tune's frames per tick from there (as the `tune` line's; a fraction allowed) |

A **tempo change** (`tempo:5`, in any `v` voice, taking no time) holds from that tick on, for all the voices; one of a later voice on the same tick wins. A looping tune starts again at its `tune` line's tempo (tune45 puts it at the start of `v1`). `list` and `play` count the changes in a tune's length; the digi voices' cut-short warning too.

A **glide** starts the note `s` semitones below its pitch (above when `s` is negative) and from its second frame moves (distance + 2^k − 1) >> k a frame towards it, then stops there: `g4^3:12` slides up into G4 from E4, an eighth of the way a frame (`k` 1-7, default 3); `c-1^-68,2:10` falls from G#4 a quarter of the way down a frame (a kick drum).

A **loop point** and **patterns** with transposition: a bar of intro, then a riff played as written, 5 semitones up, and 2 down twice, over a bass that waits out the intro with a rest:

```
instrument lead pulse 09 a6 0600 1 1
instrument bass saw   00 f8 0800 0 0
pattern riff: c4:2 e4:2 g4:2 e4:2
tune song 6 loop
v1: @lead c5:8 |: *riff | *riff+5 | *riff-2*2 |
v2: @bass r:8 |: c3:8 | f3:8 | bb2:8 | bb2:8 |
```

```
$ tune45 list loop.txt
song          2 voices    89 bytes     40 ticks     4.8 s  6.00 frames/tick  loop
             voices: v1 20 v2 14 bytes
             instruments: lead bass
1 tunes, 89 bytes
```

The tune plays its 40 ticks once, then from the `|:` on (tick 8) for as long as it plays: each voice's loop, from its `|:` to its end, is 32 ticks. v1's stream in `tune_song[]` is `129 0` (`@lead`), `72 8` (C5 for 8 ticks), `140` (the loop point, `$8C`), `134 80 0 1` (`*riff`: the pattern at offset 80, once), `139 80 0 1 5` (`*riff+5`), `139 80 0 2 254` (`*riff-2*2`: twice, −2), `254` (back to the loop point); the riff's 8 bytes are in the data once, at 80. The loops must be as long, whatever the voices' intros (a voice without `|:` loops from its start). Here v1 has an 8-tick intro and v2 none, so both voices are 24 ticks but their loops are not (`bad.txt`, its two instrument lines as above):

```
tune song 6 loop
v1: @lead c5:8 |: c4:8 | e4:8 |
v2: @bass |: c3:8 | f3:8 | g3:8 |
```

```
$ tune45 list bad.txt
bad.txt:3: error: tune song: the voices' loops are not as long (ticks from |: or the start to the end: v1 16, v2 24)
```

(exit status 1). Without loop points the voices themselves must be as long (`the voices are not as long (ticks: v1 …, v2 …)`).

A voice plays instrument 0 (the file's first) until it names one. A duration over 255 ticks is split into a note and ties (or several rests). Errors carry the file and line: an unknown instrument, a note out of range, a glide out of range, a voice not `v1:`, `v2:`… in order, voices of one tune of different lengths (the ticks of each are listed), a bar that does not add up, a tune name that is not a C identifier.

## convert

| Option | Output |
|--------|--------|
| `-o music.c` (default) | C source: `const unsigned char tune_<name>[]` a tune, `tunes[]` of them all; `music.h` (or `--header <file>`) declares them with `#define TUNE_<NAME> <index>`, `TUNE_<NAME>_TICKS` (its ticks once through: `tune_seek` back to where a looping tune was), `TUNE_<NAME>_BAR` (a tune with ticks a bar: its bar, for `tune_queue`) and `NTUNES` |
| `--bin -o music.bin` | One blob to load into far memory: the number of tunes, a 16-bit offset each, then the tunes; the header gives `TUNE_<NAME>_AT` (its offset) and `TUNES_SIZE`. `tune_play_far(<where it was loaded> + TUNE_MARCH_AT)` |
| `--load-at <addr>` | With `--bin`: the file starts with a 2-byte load address, as a KERNAL LOAD reads it (`cbm_load` skips it; offsets stay from the blob's start) |
| `--asm -o music.s45` | ca45 source of the same data (`_tune_<name>`, `_tunes`) |
| `--sid -o music.sid` | A PSID file for a C64's SID: the C64 library's player and the tunes (see below) |
| `--coded`, `--coded-all` | Each tune's data coded where that is smaller (`--coded-all`: every tune's), not plain (as below): the player reads it as it plays, unpacking nothing. Also for `list`, `play`, `trace`. The program then links the player's reader of coded data (`tune_codec`, about 1.7 KB with its RAM): `music.h` has `tune_play`, `tune_play_far` and `tune_queue` call it first |
| `--samples <file>` | With `--bin` and digi voices (needed then): the samples, one bank (with `--load-at`, its load address first too). In C and `--asm` they are `tune_sample_bank` (`TUNE_SAMPLES_SIZE` bytes). The program says where they are with `tune_samples(addr)`: chip RAM (the audio DMA reads nothing else), not across a 64 KB boundary; at most 64 KB |

The data of a tune (`lib/stdlib_asm/tune.s45` reads it): a header (flags: bit 0 loops; voices; frames per tick, 8.8; the number of instruments, an instrument's bytes (17; 0 in data of before hard restart, filters and wave tables, whose instruments are 10 bytes and still play) and their table's offset; a 16-bit offset per voice's stream), the instruments it uses (17 bytes: waveform, AD, SR, pulse width, vibrato, gap, pulse-width sweep, vibrato delay, slide, hard restart, filter (mode bits 4-6, resonance 0-3), cutoff, cutoff sweep, the wave table's offset; renumbered), the wave tables they use (steps, the step to loop to or `$FF`, a waveform and semitones a step), with digi voices (their count in the flags' bits 1-3; their streams' offsets after the SID voices', then the sample table's) the sample table (9 bytes a hit, flags bit 4: its offset in the samples, its bytes, the audio DMA's rate value, its loop's start from it or `$FFFF`; 7 bytes, without the loop, in data of before loops), and a byte stream a voice (a digi voice's: `$00`-`$7F h d` hit h for d ticks, `$84 h d` any hit 0-255, `$80 d` / `$82 d` ringing on, `$81 d` stopped, `$83 v` its volume 0-255, `$8C`, `$FE`, `$FF`): `$00`-`$7F n d` note n for d ticks, `$80 d` a rest, `$81 i` instrument i, `$82 d` a tie, `$83 a b` an arpeggio, `$84 s k` the next note's glide, `$85 lo hi` the frames per tick from then (8.8), `$88 n d` a legato note, `$89 lo hi s` the pulse width and its sweep, `$8A lo hi s` the chip's cutoff and its sweep (`$83 a $80`: a two-note arpeggio), `$86 lo hi n` a pattern called n times, `$8B lo hi n t` called transposed t semitones (signed) (its offset in the tune; the voice's stream on after it), `$87` a pattern's end, `$8C` the loop point (the player keeps its place: `$FE` goes back there, and v1's has the tempo there after it in a tune with `tempo:`), `$FE` back to the start (a tune that loops), `$FF` the end.

**Coded data** (`--coded`; `TunePack.hpp`; flags bit 5): the player plays it where it lies, unpacking nothing. Its streams' events are found again as patterns across all the voices (by their notes' intervals, transposed; nested two deep: a pattern's body may call another; called by number, `$86 n r`, `$8B n r t`), then each kind of field (22: the op or note, a duration, an instrument, a legato note, an arpeggio's two, a glide's two, a tempo's two, a pulse width's three, a cutoff's three, a pattern's number, times and transposition, a digi voice's op, hit and volume) is Huffman-coded in its own canonical code, bit by bit (MSB first). Each stream and pattern begins on a byte; the player keeps a voice's place as a byte's offset and a bit (a pattern's return, the loop point). The instruments: their fields in six groups (the envelope: waveform, AD, SR, gap, slide, hard restart; the pulse width and its sweep; the vibrato and its delay; the filter; the wave table; a cycle's limits), each group a dictionary of the values it takes, an instrument a byte a group (its entry): read in a few copies. The header as a plain tune's, then after the voices' offsets the code tables' offset and the pattern table's (2 bytes a pattern); byte 6-7 the instruments. The four .sid test tunes (each its whole song, looping): 6-10 KB coded against 14-24 KB plain, about as small as pack45 makes the plain data (from 5% larger to 14% smaller); a tune `create` made, 424 bytes against 2872. Its cost: the reader (`lib/stdlib_asm/tune_code.s45`, a library member of its own: 1448 bytes of code, 306 of RAM; a program with plain tunes alone links none of it: `music.h` names `tune_codec` only when a tune is coded, and a coded tune started without it plays nothing); a frame's update on those tunes 1.25-2.6 times the plain data's on average and at most 1.4 ms (40 MHz; plain at most 0.5 ms), `tune_play` 0.4 ms, `tune_seek` 1.6-3.2 times as long. So it suits long tunes where the memory they lie in is scarce; music in attic RAM is better plain. `--coded` leaves a small tune plain (the code tables cost about 100 bytes).

### A PSID file for a C64: `--sid`

`tune45 convert music.txt --sid -o music.sid` (#1323) writes a PSID v2 file, so the tunes play on a C64's own SID: in a `.sid` player (sidplayfp, VICE's VSID), on a C64 Ultimate (its `runners:sidplay`), or in `tune45 play music.sid`. Inside it is the C64 library's tune player (`<audio_tune.h>`, cc45 `--target=c64`'s: `lib/build/c64/c64.lib`) with the tunes, linked at the load address (`--load-at`, default `$1000`) behind a small driver (`lib/tools/psid_c64.s45`, `lib/build/c64/psid_c64.o45`):

| Address | Routine |
|---------|---------|
| load | init (A: the song, 0-based): clears the player's BSS, sets `$02A6` from the clock (the player takes PAL or NTSC from it), sets every SID register to 0 and the volume to 15 as `sid_init` does, sets up `tune_codec` for coded tunes, then `tune_play(tunes[A])` |
| load + 3 | play, once a frame: `tune_update` |

| Header field | Value |
|--------------|-------|
| songs, start song | one song a tune, in the file's order; the start song is `--tune`'s, else the first |
| speed | 0: every song on the raster (50 Hz PAL, 60 Hz with `--ntsc`; the player counts an NTSC frame as 213/256 of a PAL one, so a tune takes as long) |
| name, author, released | `--name` (default: the file's name without its extension), `--author`, `--released`; 32 bytes each |
| flags | the clock: PAL, or NTSC with `--ntsc`; the SID: the 8580 (as `tune45 play` has it), the 6581 with `--6581` |

The player and the tunes, with the player's BSS, must end below `$D000` (else an error names the range). A PSID player drives SID 1 alone: a tune's digi voices (no audio DMA) and voices past the third are left out with a warning. Coded data (`--coded`) works as in a program. `tune45 trace music.sid` runs the file's own player on the 6502 and prints the SID registers after each call of its play routine, in `trace`'s format; `test_tune45.sh` compares SID 1's with the model's (`tune45 trace music.txt`) for 300 frames, for the four tunes that `test_xemu.sh` traces, plain and coded, PAL and NTSC: they are the same frame for frame. Played into a WAV, `tune45 play music.sid` against `tune45 play music.txt` correlates 0.83 in its envelope, and sidplayfp's rendering 0.88 (after its 2 s of silence).

### Music and samples loaded from the disk: `--bin --samples`

`beat.txt` has a digi voice, so a `--bin` build needs `--samples`; the music goes to bank 5 and the samples to bank 4 (chip RAM, as the audio DMA needs):

```
instrument bass saw 00 f8 0800 0 0
sample kick kick.wav
sample hat  hat.wav rate=16000
tune beat 6 loop 8
v1: @bass c3:4 c3:4 | g2:4 g2:4 |
d1: kick:2 hat:2 kick:2 hat:2 | kick:2 hat:2 kick+hat:4 |
```

```
$ tune45 convert beat.txt --bin -o beat.bin
beat.txt:6: warning: tune beat d1: kick (0.30 s) is cut short by the next hit 3 times (after 0.24 s at least)
tune45: the tunes have digi voices: --samples <file> for their samples
$ tune45 convert beat.txt --bin --samples beat.smp --load-at 0x0000 -o beat.bin
beat.txt:6: warning: tune beat d1: kick (0.30 s) is cut short by the next hit 3 times (after 0.24 s at least)
```

(exit status 1, then 0): `beat.bin` (89 bytes) and `beat.smp` (7282: the 7280 bytes of the three hits, `kick`, `hat` and the mix `kick+hat`, after the load address). `beat.h`:

```c
#define NTUNES 1
#define TUNE_BEAT 0
#define TUNE_BEAT_TICKS 16
#define TUNE_BEAT_BAR 8
#define TUNE_SAMPLES_SIZE 7280

/* beat.bin: tune_play_far(<its address> + TUNE_<NAME>_AT) */
#define TUNE_BEAT_AT 0x0003
/* beat.smp: in chip RAM, not across a 64 KB boundary: tune_samples(<its address>) */
#define TUNES_SIZE 87
```

```c
#include <audio_sid.h>
#include <audio_digi.h>
#include <audio_tune.h>
#include <load.h>
#include "beat.h"

#define MUSIC   0x50000UL           /* beat.bin in bank 5 */
#define SAMPLES 0x40000UL           /* beat.smp in bank 4: chip RAM, inside one 64 KB bank */

static void wait_frame(void) {
    while (*(volatile unsigned char *)0xD012 != 0xF8) ;
    while (*(volatile unsigned char *)0xD012 == 0xF8) ;
}

int main(void) {
    if (!load_far("beat.bin", 8, 0, MUSIC) || !load_far("beat.smp", 8, 0, SAMPLES))
        return load_error;
    sid_init();
    digi_init();
    tune_samples(SAMPLES);
    tune_play_far(MUSIC + TUNE_BEAT_AT);
    for (unsigned int f = 0; f < 150; f++) { wait_frame(); tune_update(); }
    return 0;
}
```

```bash
cc45 -O2 beat.c -o beat.prg
disk45 create beat.d81
disk45 add beat.d81 beat.prg BEAT
disk45 add beat.d81 beat.bin BEAT.BIN
disk45 add beat.d81 beat.smp BEAT.SMP
```

`load_far` skips the two-byte load address, so `TUNE_BEAT_AT` and the samples' offsets count from the address given. The samples could equally be linked into the program (`-o beat.c`: `tune_sample_bank`, `tune_samples((unsigned int)tune_sample_bank)`, as `examples/mega65/c/drums` does).

## list

For each tune: voices, bytes (the data convert writes: `coded` after it when coded; plain, what `--coded` would make of it, `(coded 819)`), ticks, its length in seconds (the same at PAL and NTSC: the player counts NTSC frames as 5/6 of a PAL one), frames per tick, loop or once, each voice's bytes (plain) and the instruments; then the total.

## play

| Option | Meaning |
|--------|---------|
| (none) | On the PC: a model of the player (`TunePlayer`, the same register writes as the library's, checked against it frame by frame in `test_xemu.sh`) drives four reSIDfp SID chips (SIDs 1-2 left, 3-4 right, voices mirrored on SIDs 3-4 as `sid_set_mirror`), and the sound goes to `pw-play`, `paplay` or `aplay` (the first on `PATH`; no audio library is linked) |
| `--tune <name>` | That tune (again for more; default: all, in order) |
| `--loops <n>` | Times through a looping tune (default once round) |
| `--wav <file>` | A 48 kHz stereo WAV file instead of the speakers |
| `--ntsc`, `--6581`, `--mono` | An NTSC machine; the MOS 6581 SID (default the 8580); SIDs 1-2 only |
| `--emulator`, `--emulator-path <f>` | On the MEGA65 in xemu: a player program (`lib/build/tuneplay.o45`, `lib/tools/tuneplay.c`) linked with the tunes by cc45 and ln45 from tune45's directory, run in xemu. On its screen: the tunes, the one playing, each voice's note, the ticks; keys: CRSR or 1-9 a tune, SPACE stop/play, R from the start, + - tempo, V vibrato, T G transpose, RUN/STOP |
| `--send`, `--send-cmd <cmd>` | The same program on a MEGA65: `etherload -r <prg>` (mega65-tools) when on `PATH`, else `m65 -F -r <prg>`, or the command given (`{prg}` the program) |
| `--prg <file>` | Keep the player program there |
| `--watch` | Again whenever the text file changes (Ctrl-C stops): on the PC the tunes start again; xemu is restarted; `--send` sends again |

### A C64 tune (.sid)

`tune45 play tune.sid` plays a PSID (or a simple RSID) as it is, on the PC: its player runs as `import` runs it (`SidFile.cpp`: init with the song, then the play routine or the interrupt handler init installed, at the tune's rate) and each SID write goes to reSIDfp at the cycle the tune made it (`PsidRunner`, `SidChips`), so the timing within a frame is kept. A raster-timed tune is called every 312 × 63 cycles (PAL: 50.12 Hz; NTSC 263 × 65: 59.83 Hz) as on a C64, a CIA-timed one at its timer's rate. For choosing a subtune before `import`, and as a reference rendering (the four .sid test tunes match `sidplayfp`'s rendering closely: the same tempo and pitch; their sound envelopes correlate 0.73-0.91, `sidplayfp` adding about 1.9 s of silence first).

| Option | Meaning |
|--------|---------|
| `--song <n>` | The song (default the file's start song) |
| `--length <s>` | Seconds, or `m:ss` (default: until Ctrl-C; a WAV file is finished then) |
| `--6581`, `--8580` | The SID model for every chip (default the header's per chip: 6581 when it names none) |
| `--ntsc` | An NTSC C64 (default the header's clock: PAL unless it says NTSC only) |
| `--wav <file>` | A 48 kHz stereo WAV file instead of the speakers (the same samples each run) |
| `--mono` | Every SID on both sides (default: one SID on both, a second SID's on the right, a third's on both) |

A second and third SID (PSID v3/v4) are their own reSIDfp chips. `--emulator` and `--send` are refused (on the MEGA65 it needs a C64-mode player: `import` it). An RSID that needs a real C64 (an init that never returns, C64 BASIC) and errors in the run (a JAM, a jump into a ROM routine) are reported, not played as silence. HVSC song lengths are not read: `--length`.

Digi voices are mixed in as the audio DMA plays them (each sample held to the next, its channel's side; at half scale beside the SIDs, so the balance is near, not exact). reSIDfp emulates the 6581 and 8580 closely, filters included; the MEGA65's SIDs are an FPGA implementation, so the PC sound is very close, not identical. reSIDfp (libsidplayfp's libresidfp, GPL-2.0-or-later) is in `third_party/libresidfp` (`PROVENANCE.md`) and linked only into tune45.

## create

Composes a tune in the text format: the composer of `examples/mega65/c/musicgen`, ported. A genre's chords and the Markov table of how one follows another, AABA form (blues: 12 bars, call and response), melodies from the genre's rhythm cells and a motif with chord tones on the strong beats and steps between, voice-led chords, the genre's bass line (walking, boogie, Alberti...) and drums. A tick is a 16th note (a swung genre: a 12-tick beat, 4-4-2-2); bars are marked and checked. The text's first line says the genre, key, tempo, bars and seed.

| Option | Meaning |
|--------|---------|
| `--genre <g>` | `pop`, `rock`, `blues`, `jazz`, `classical`, `ambient`, `chiptune` (default: drawn from the seed) |
| `--tempo <t>` | Beats a minute, or `slow` / `medium` / `fast` (0.8, 1, 1.25 times the genre's); default the genre's |
| `--length <n>` | Bars, rounded up to whole sections of 8 (blues 12), ending on an A section; or seconds (`60s`). Default 32 |
| `--voices <n>` | `3` lead, bass and the chords as an arpeggio (one SID; default); `4` and drums (kick, snare, hats); `6` three chord voices |
| `--seed <n>` | The same tune again (default: from the clock) |
| `--key <k>` | `c`, `c#`, `d`, `eb` ... `b` (default: drawn) |
| `--once`, `--loop` | The tune ends (no pickup after its last cadence) / loops (default) |
| `--name <n>` | The tune's name (default the genre) |
| `-o <file>`, `--append <file>` | Write the text (default: to the output); or add the tune to a music file, with the instruments it does not have yet |
| `--play` | Play it afterwards (play's options apply) |
| `--check [--count n]` | Compose every genre (or `--genre`'s) with seeds 1 to n (default 20) and check each melody as `musicgen`'s `check_songs.py` does (every note in the scale or the chord, 80% chord tones on beats 1 and 3, 40% steps (the blues scale's minor thirds count), no leap over an octave, the range, the cadence on the tonic) and that the text parses |

## import

Reads a Standard MIDI File (format 0 or 1; ticks a quarter note, not SMPTE time) and writes tune45 text: up to `--voices` (default 3) monophonic voices from the first tracks with notes (format 1) or channels (format 0, or `--channels`); `--tracks a,b,c` / `--channels a,b` choose them. Where notes overlap the newest wins. Times are quantised to `--ticks-per-beat` (default 4: 16ths); the first tempo gives the frames per tick and the first time signature the bar length (notes across a bar line are tied). Channel 10 (drums) only with `--drums`. `--transpose <n>`, `--name <n>`, `--loop`. Instruments: `--instruments <file>` gives instrument lines (`voice1`, `voice2`... a voice's; `gm<program>` used at a program change); otherwise each voice gets one of three of tune45's. `convert`, `list` and `play` read a `.mid` file directly (by its `MThd` header).

### A MOD

`tune45 import song.mod -o song.txt` writes a MOD (ProTracker's `M.K.`, `4CHN`, `6CHN`, `8CHN`, `FLT4`... and the old 15-sample Soundtracker files) as tune45 text: each sample a SID instrument or kept as a sample, by its verdict (below: the best guess), or by the choices of `--audition` (`--choices song.choices`).

- **The rows**, in the order the song plays them (position jumps, pattern breaks, pattern loops and delays followed), a tick each; it stops where it would play a position again, and the tune loops there. The frames a tick are the speed * 125 / BPM (`tempo:` where they change); a pattern a line, between `|` marks.
- **A channel** is a `v` voice for its notes on SID instruments and a `d` voice for its samples kept (a channel with both has one of each: a sample stops at the channel's SID note, by a silent hit, `cut`). More than 4 channels of samples are folded onto `d1`-`d4` (hits at once mixed).
- **A SID note** sounds at the sample's own pitch (its measured period, the finetune too); its instrument is the report's (`s06`: sample 6), with `hr=1`.
- **A kept sample** is a WAV a note it is played at (`s08_c2`: at C-2, its rate the note's, so `sample` keeps the pitch), in `song_samples/` beside the text (without `-o`: beside the MOD); a loop is unrolled to the longest the song holds it (at most 2 s). Hi-hats at 16000 Hz.
- **Patterns**: a voice's part of a MOD pattern (a line) played more than once is a `pattern` (`p1`...), called where it plays (`*p2*3`: three times running): the data and the text a good deal smaller (the four test MODs': to 27-63% of the data).
- **Effects**: arpeggio (`arp:`, a row's), tone portamento (a glide on the note), vibrato (an instrument of that depth, `s06v4`), note cut and `C00` (a rest; the silent hit for a sample), speed and BPM. Not carried over, and counted in a comment: volume (a SID voice has none), pitch slides, tremolo, retriggers, note delays, sample offsets.
- **64 KB**: tune45's samples are one bank. When the kept samples are more (about: their notes, at the rate tune45 will choose), the best guess makes SID instruments of the biggest, the melodic ones first, the drums last, until they fit (said, and in the instrument's comment). With `--choices` they are kept as chosen: the text is written, with convert's error and the kept samples' sizes.

The text then converts, lists and plays as any other (`tune45 play song.txt`); it is a start to edit.

**XM, S3M and IT** (FastTracker 2, Scream Tracker 3, Impulse Tracker) are read by their headers and taken as a MOD is (`--report`, `--audition`, `--extract` and the text alike): their notes as the periods a MOD would have (XM's C-4, ST3's C-4, IT's C-5 at ProTracker's C-2), a sample's own tuning (XM's relative note and finetune, S3M's and IT's C5 speed) kept; 16-bit and stereo samples made 8-bit mono; XM's delta-coded and IT's compressed samples (IT 2.14 and 2.15) unpacked; ping-pong loops unrolled once; instruments' note-to-sample maps resolved (each note its sample); effects as ProTracker's (S3M and IT letters: A speed, T tempo, B, C, D, E, F, G, H, J, K, L, O, Q, R, SB, SC, SD, SE; effect memory resolved), the volume column's volume and slides, note-offs as cuts; patterns of 1-256 rows. Not taken: envelopes, fadeout, NNA, panning, global volume, tempo slides and the other effects (counted among those not carried over). Channels past the SIDs' 12 voices: the busiest 12 kept, the rest's notes counted.

### A C64 tune (.sid)

`tune45 import tune.sid -o tune.txt` reads a PSID (or a simple RSID) and runs its player on an emulated C64 (`SidFile.cpp`: a cycle-counting NMOS 6502 with the undocumented opcodes and decimal mode, which passes Klaus Dormann's functional and decimal tests; RAM, the I/O the players read, stubs for the KERNAL's entries and IRQ exits), init with the song (`--song n`, default the file's start song), then the play routine (or the interrupt handler init installed), recording each call's SID writes: for `--search` seconds (default 900) while it looks for the tune's loop, else (`--no-loop`, or none found) `--seconds` of it (default 180). A tick is a call: a frame (50 or 60 a second) or the CIA timer's rate (where 8.8 frames a tick cannot hold it, the two nearest in turn, `tempo:`, keeping within a quarter of a frame of the tune). Each voice (of up to three SIDs):

- **a note** where its gate goes on (or off and on within a call: hard restart; or the test bit released with the gate on), until the gate goes off: a rest after it;
- **its instrument** its registers at the start: waveform, AD, SR, pulse width (its sweep a frame: `pwm=`), the filter when the voice is routed through it (mode, resonance, cutoff and its sweep); its first frames (up to 8) where the waveform differs from the note's own, with their pitch: a **wave table** (a drum: `noise:12 pulse`). The same registers, the same instrument;
- **after its gate**: a note lasts until the next starts, its release included: what the player does to it then (a C64 bass that rings on, its pitch and waveform changing) is kept, and the instrument is `tail` (its effects through the release); a player's hard restart (AD and SR 0 the frames before the next note) is the instrument's `hr=`, so a short note's attack is not lost to the SID's envelope;
- **its pitch** after the first frames: two or three notes in turn a frame (most frames changing) an **arpeggio** (`arp2:a`, `arp:a,b`, its lowest the note); else, the pitch's median over 8 frames moving on by more than half a semitone, a **legato note** where it jumps (`~c4`); what swings round that a **vibrato**, its depth from the swing and its speed (`vspeed`) from how long a swing takes;
- **the pulse width** (each voice that plays a pulse): a cycle found where it turns (a triangle: steady limits; a sawtooth: jumping back from a steady top), and either one sweep running on across the notes (`pwrun`, the cycle's `pwlo` `pwhi` `pwsaw`) or begun again at each note (its instrument's start and sweep); each way simulated a frame at a time as the player runs it, a `pw:` wherever it strays where a pulse is heard (by a 16th of the way to its nearer end, at most $100); the way with the fewest kept. **The cutoff** (each chip's) as straight lines: at a note's start the instrument's (`fsweep=`), where a line turns `cut:`. A player called several times a frame: its sweeps scaled to a frame's.

Not carried over: the volume register's changes (fades, and samples played through $D418: counted in a comment); a player's several updates a frame are one (tune45's effects run a frame); ring modulation and sync are kept as the waveform's bits. **Its loop**: where what plays repeats from a call on to the end, period after period, the tune loops: the shortest period (a second at least, with 8 notes in it) that the calls keep from their earliest, twice over and 20 s more (a tenth of `--search` if less), its gates, waveforms, envelopes and filter alike, the cutoff within 64, the pitch within a semitone (or its median over 8 frames, or the pitch two calls either way: a vibrato, arpeggio or sweep running freely); the pulse width not compared (a sweep running freely); a few calls amiss let pass. Each voice's loop point (`|:`) is its first note from that call (no note crosses it), and its text runs a period past it; after `|:` its instrument and arpeggio are named again (a voice that changes them), its pulse width (`pw:` where a pulse is next heard), its chip's cutoff (`cut:`) and the tempo (the compiler's) as they were there, so the loop plays on as it began (the four test tunes: their registers a period apart the same across it, the pulse width aside). The text's first line gives the loop (`it loops from 4.0 s, every 214.9 s`). Gone silent to the end, the tune ends there (a second of release after; `once`); with neither, `--seconds` of it, `once`. **Its repeats** are made patterns: each time the run of tokens that saves the most bytes (found among the voices' maximal repeats, a suffix array; by the notes' intervals, so a phrase played at another pitch is a copy too, called transposed: `*p3+5`), every copy of it that does not overlap another called (`*p3`; again at once `*p3*2`), until none saves anything; the search is made with transposed copies and with exact ones alone, the smaller kept; a call stands for the very text it replaces, so the tune plays as written out (`--no-patterns`: written out). The four test tunes' data: 3 minutes 35-59% of it written out (packed, the two alike: pack45 finds the repeats too); what keeps a phrase from repeating exactly is mostly a pulse width sweeping at its own pace (its `pw:`, and the instruments at a note's start). The text then plays, converts and lists as any other, a start to edit.

### A MOD: which samples the SID can play

`tune45 import song.mod --report` reads a MOD (ProTracker's `M.K.`, `4CHN`, `6CHN`, `8CHN`, `FLT4`... and the old 15-sample Soundtracker files) and weighs each sample for the SID: whether one of tune45's instruments can stand in for it, or it is too far from the SID and is best kept as a sample on a digi voice.

Each sample is measured at the period the song plays it at most (the Amiga's PAL clock: 3546894.6 / period Hz):

| Measured | How | Counts against the SID |
|----------|-----|------------------------|
| Pitch | the normalised square difference function's first key maximum (McLeod): its height is the *clarity*; a loop of up to 512 bytes is read round (a single cycle) | no steady pitch (clarity under 0.75): a drum or a noise |
| Repetition | the periods folded into one (up to 16), and the share of the energy not in it | breath, noise, chorus, a chord or a voice |
| Timbre | the folded period's harmonics against the SID's waveforms' (triangle, saw, pulse at 5%-50%, each also through a 12 dB low-pass at 1-8 times the note): the nearest by cosine, the *fit* | a timbre none comes near |
| Change | the harmonics after the attack against the loop's (or later on) | a timbre that changes as it sounds |
| Pitch over time | the pitch every half window | vibrato or a slide in the sample |
| Loudness | 20 ms frames: attack, decay, sustain (the loop's level) as the SID's nearest AD and SR; swells after the peak | several hits, tremolo or an echo in the sample |
| The song | notes, periods, channels; vibrato, slides, arpeggios, volume changes and sample offsets on it | many volume changes (a SID voice has no volume of its own) |
| The name | drum words make a sound with a doubtful pitch a drum; voice words count against it | |

A score from 0 (easy) to 100 gives the verdict: `sid` (up to 25), `sid~` (approximately, up to 55), `sample` above, and every unpitched sound (`kick`, `snare`, `hat` by its name or brightness, `texture` when it is held in a loop). The table gives each sample's bytes, loop, notes, the notes it is played at (as the tracker names them), the verdict and score, and for the SID its waveform, pulse width (`pulse 400`: 25%), low-pass, AD and SR and the notes it sounds at; then each sample's measurements and the reasons, and a summary: the instruments, the samples kept and their bytes, how many of them sound at once (the digi voices they need: the audio DMA has 4 channels), and those played at several notes (a digi voice plays a hit at one rate: a hit a note until the player has pitched hits).

`--extract <dir>` writes the samples kept (`--all`: every one the song uses) as WAV files, `NN_name.wav`: 8-bit at the rate of the period played most, the loop and the note it sounds at in a `smpl` chunk; a `sample` line reads them.

`--audition [n]` plays each sample the song uses (or sample `n`) to compare by ear: the original as the audio DMA plays it (8-bit, its loop, each sample held to the next), then the SID's stand-in (the report's waveform, pulse width, low-pass and envelope through the player's model and reSIDfp; a drum's: noise, or a falling pulse for a kick), then both at once, **the original on the left and the SID on the right**. Each at up to four of the notes the song plays it at (the lowest, the highest, between), as long as the sample sounds (a looped one 0.8 s); each part scaled to the same loudness (the SID's offset and the click of its volume left out), so the sound is compared, not the level.

At a terminal it then asks, after each sample:

```
 6  in sample bank 1f      sid~    35  SID: pulse a1 c3 733 0 0
  6: [sid] d s r 1 2 3 b q >
```

| Key | |
|-----|--|
| Enter | as shown in brackets: the verdict (`sid` for `sid` and `sid~`), or the choice made before |
| `d` / `s` | a SID instrument / keep the sample |
| `r`, `1`, `2`, `3` | all three again; the original, the SID, both alone |
| `b`, `q` | back a sample; quit (the choices made are kept) |

The choices are saved as they are made to `--choices <file>` (default: beside the MOD, `song.choices`), a line a sample (`6 sid`, `8 sample`; `;` comments), and are the defaults the next time, so an audition can be taken up again or redone. `--report --choices <file>` and `--extract <dir> --choices <file>` use them as the verdicts (marked `*`; the measured verdict stays among the reasons). `--wav <file>` writes the audition to a file instead (and asks nothing); `--ask` asks without a terminal, the answers read from the input (with `--wav`: the file written first, nothing played).

## sample

Plays sampled sound as the MEGA65's audio DMA plays it: 8-bit samples at their rate, each held until the next (the DMA does not interpolate), on the PC through `pw-play`, `paplay` or `aplay` as `play` does, or into a 48 kHz WAV (`--wav`). What it plays:

| The file | Played |
|----------|--------|
| A pack45 stream (with its load address or `--raw`) | Unpacked: the samples `pack45 --sound -d ...` packed |
| A sound: WAV, AU, MP3; MP4, M4A, OGG, FLAC ... by `ffmpeg` | Made into samples first as `pack45 --sound` does: mixed to mono, low-passed, resampled to `--rate` or the rate `pack45 --suggest-rate` names (`--max-rate <hz>` its cap) |
| Anything else | The bytes as samples |

| Option | Meaning |
|--------|---------|
| `--rate <hz>` | The samples' rate (needed for samples: they do not say it; `pack45 --sound` prints it) |
| `--max-rate <hz>` | A sound file: the highest rate to suggest |
| `--unsigned` | Unsigned samples, offset by 128 (default signed, as `pack45 --sound` makes them) |
| `--wav <file>` | A 48 kHz WAV file instead of the speakers |

So a sound can be heard as it will be, its rate and 8 bits and all, before it goes on a disk: `tune45 sample --max-rate 12000 dragon.wav` plays it at the rate pack45 would choose. See [pack45](pack45.md#sounds---suggest-rate---sound).

## trace

`tune45 trace music.txt` runs the PC's model of the player (`TunePlayer`, as `play` does) on one tune and prints its registers after each frame, a line a frame in hex: the four SIDs' 128 bytes, then the audio DMA's `$50` from `$D710`. `test_xemu.sh` compares these lines with the library's player in xemu. `tune45 trace tune.sid` runs a `.sid`'s own player (as `play` of a .sid does; `--song`, `--ntsc`) and prints the SIDs' registers after each call of its play routine in the same format (the audio DMA's bytes 0).

| Option | Meaning |
|--------|---------|
| `--tune <name>` | The tune (default the file's first) |
| `--frames <n>` | Frames to print (default 100) |
| `--seek <ticks>` | `tune_seek` to that tick first |
| `--ntsc`, `--mono` | As `play`'s: an NTSC machine; no mirror on SIDs 3-4 |
| `--samples-at <addr>` | Where the samples are (`tune_samples`) |
| `--digi-first <n>` | The digi voices' first audio DMA channel (`tune_digi_channels`) |
| `--coded`, `--coded-all` | The tune's data coded, as `convert`'s |

## Exit Codes

0 on success, 1 on an error (the messages on stderr).

## Tests

`src/test/test_tune45.sh` (`make test`): the data of a tune byte by byte, glides, `TUNE_<NAME>_TICKS`, `--bin`, `--asm`, the errors, pfest's format, `list`, `create --check` and its options, the data of hard restart, a filter and a wave table and their errors, digi voices (the data, `--samples`, the cut-short warning, play's mix, the errors), `import` of a MIDI file made by the test, `import` of MODs, an XM, an S3M and an IT made by the test (the rows, tempo, effects, a kept sample stopped, the notes' pitch, fitting 64 KB), `--report`, `--extract` and `--audition`; `play` of a .sid made by the test (the header's line, its length, sound from the first frame, the same WAV twice, the CIA rate, `--8580`, `--ntsc`, a second SID on the right, the errors); `import` of a .sid made by the test (a PSID whose player plays back known register writes: a drum's wave table, an arpeggio, a legato note through the filter; called a frame and by its CIA timer; a phrase repeated: a pattern, and the trace as without; a phrase played on and on after a note: a loop, `|:` after the note; a phrase and silence: it ends); coded data (a tune `create` made: plain by default, `list` giving its coded size, `--coded` a third of the plain at most, its trace the plain's; a small tune left plain, `--coded-all` coding it; `music.h`'s `tune_codec` calls) (a saw, a pulse and a triangle the SID plays, a noise and a bell it does not), `play --wav`, `sample` (a sound and the same samples packed by pack45, played into a WAV, and the error without `--rate`). `src/test/test_xemu.sh`: the player (`test_tune_xemu.c`, its tunes in the 10-byte instruments of older data) and `tune45 trace` (the model's registers, voices and filter) against the player's in xemu for 300 frames: a tune with every effect, one of glides after a `tune_seek`, one of the filter, wave tables and hard restart (and loop points), and one of digi voices (a loop point too), each with its data plain and coded (`digi.txt`: the audio DMA's registers too, from channel 2, a third voice left out). `examples/mega65/c/tunes` and `examples/mega65/c/glamlambs` (`test_examples.sh`).
