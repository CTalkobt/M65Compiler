# disk45 — CBM Disk Image Utility

## Synopsis

```
disk45 <command> [arguments] [options]
disk45 batch <scriptfile>
disk45 sd <command> <card.img> [arguments]
disk45 -a2p | -p2a
```

## Description

**disk45** creates, reads and manipulates Commodore disk images, tape images and archive files. It handles 25 container formats spanning C64, C128, PET, MEGA65 and CMD devices (read/write support varies, see [Supported Formats](#supported-formats)). It also offers FUSE mounting, an SQLite catalog of image collections, format conversion, batch scripts and PETSCII conversion.

The format is chosen from the file extension; an unrecognised extension is treated as D81. GZ compression is transparent: append `.gz` to any format (e.g. `.d81.gz`) and the image is decompressed on load and compressed on save. A disk image can also live inside a zip (`game.d81.zip`, `archive.zip:disk.d64`, see [Compression](#compression)).

`disk45 sd` works on MEGA65 SD card images (FAT32 with the MEGA65 system partition, see [MEGA65 SD Card Images](#mega65-sd-card-images)).

Running `disk45` with no arguments or an unknown command (`Unknown command: x`) prints the usage summary on stderr (exit status 1). `-?`, `-h` or `--help` anywhere among the arguments prints it with exit status 0, `-V` or `--version` anywhere (or `-v` as the only argument) the version line (`disk45 v1.8.0 (…)`); not after `sd`, which has a help of its own (`disk45 sd --help`). `-v` … `-vvvv` with a command turn on the log (see the [Command Summary](#command-summary)).

## Commands

Each command accepts only its own options: one it does not have is an error that names those it has
(`Error: disk45 create has no option --name (its options: -n <value> -i <value> ...)`), as is an option given
without its value. A name or pattern that starts with `-` goes after `--` (`disk45 list game.d81 -- "-x*"`).
Numbers are decimal, `0x` or `$` hex, a bad one an error (`Error: 'zz' is not a number`), `add`'s placement numbers (`-s`, `-b`, `--track`) and the track and sector of `dump` and `edit` included (#735). (`sd`, `catalog` and `mount` check their own arguments.)

### File Operations

#### create

```
disk45 create <image> [-n name] [-i id] [-t tracks] [--geos] [--partitions LIST] [--dir-sectors N]
```

Create a new, empty image or archive. An existing file is overwritten.

| Option | Description |
|--------|-------------|
| `-n name` | Disk name (default `CC45 DISK` for D64/D71/D81/D65/X64/G64/G71, `CBM DISK` for D80/D82, `CBM HD` for D90/D60, `CMD DISK` for CMD images (a D1M/D2M/D4M's default partition is named `PARTITION 1`); archives use a fixed name such as `ARK ARCHIVE`) |
| `-i id` | 2-character disk ID (default `CC`) |
| `--geos` | Format for GEOS (D64/D71): `GEOS format V1.0` at `$AD` of the BAM sector and a border sector (searched from 19/0 upwards, then from 1/0), as [GEOS.TXT](https://ist.uwaterloo.ca/~schepers/formats/GEOS.TXT) describes. |
| `-t tracks` | Track count larger than the format default (e.g. 36-40 for an extended D64). The image is padded with the extra tracks, but the BAM is not extended, so files are not allocated there. |
| `--dir-sectors N` | D64, D71, D81, D65, D80, D82 (and X64, G64, G71): the directory keeps `N` sectors of its track, and files use the rest of the track once the rest of the disk is full. See [The directory track for files](#the-directory-track-for-files---dir-sectors). |
| `--partitions LIST`, `-P` | D1M/D2M/D4M: the partitions, from the start of the disk: `TYPE[:NAME[:BLOCKS]],...`, TYPE `native`, `1541`, `1571` or `1581`. An emulated partition is formatted as its D64/D71/D81 (342/683/1600 blocks); a native one takes BLOCKS 512-byte blocks (rounded up to whole 256-sector tracks, at least 256), or with no size the rest of the disk. Default: one native partition filling the disk. |

**Examples:**
```bash
# Standard MEGA65 disk
disk45 create game.d81 -n "MY GAME" -i "MG"

# 40-track C64 image (standard is 35 tracks)
disk45 create extended.d64 -n "SPEEDDOS" -t 40

# CMD FD-2000 disk: a native partition, a 1581 and a 1541 partition, native for the rest
disk45 create fd.d2m --partitions native:GAMES:512,1581:WORK,1541:OLD,native:DATA
disk45 add fd.d2m:WORK game.prg GAME      # into partition WORK (or fd.d2m:2)

# Compressed image
disk45 create backup.d64.gz -n "BACKUP"

# MEGA65 native double-size disk
disk45 create large.d65 -n "ARCHIVE" -i "AR"
```

#### list / ls / dir

```
disk45 list <image> [pattern]
disk45 list <image> SUBDIR/              # list a subdirectory
disk45 list <image> SUBDIR/pattern       # filter within a subdirectory
disk45 list <image> --petscii            # names in the C64's characters
```

Display the directory. Patterns use `*` and `?` and match the CBM file name (case-insensitive); they do not match the file type.

Unclosed (splat) files show `*` before the type (`*PRG`); locked files show `<` after it (`PRG<`). Columns are tab-separated:

```
0 "MY GAME" MG
1	"ASSETS"	CBM
12	"GAME"	PRG<
1	"README"	SEQ
12	"LEVEL1"	*PRG
3109 blocks free.
```

`--petscii` shows the listing as the C64 does: the disk name padded to 16 in quotes, `BLOCKS FREE.`, and each name's PETSCII bytes in the power-on upper case / graphics set as Unicode (letters, `£ ↑ ←`, the box and block graphics from the Symbols for Legacy Computing block of Unicode 13, `π`); control codes show as `·`. It needs a terminal font with those characters.

**Examples:**
```bash
disk45 list game.d81
disk45 list game.d81 "LEVEL*"        # names starting with LEVEL
disk45 list game.d81 ASSETS/         # contents of subdirectory ASSETS
disk45 list game.d81 "ASSETS/S*"
disk45 list game.d81 | grep "<"      # locked files
```

#### add / write

```
disk45 add <image> <host_file> [cbm_name] [-t prg|seq|usr] [-p|--petscii]
```

Add a host file. The CBM type is `-t` / `--type`'s (`prg`, `seq` or `usr`, or `p`, `s`, `u`; any case) when given;
otherwise it comes from the host file's extension: `.seq`→SEQ, `.usr`→USR, anything else→PRG. So a file keeps its
name on the host and is still added as the type a program opens it as: `disk45 add game.d81 font.vfn FONT.VFN -t usr`
(`<tgi.h>`'s `tgi_load_vectorfont` opens a USR file). A REL file is made with `rel-create`. The CBM name defaults to the host file name without directory and extension; names are upper-cased and truncated to 16 characters (the `Added "…"` line shows the name stored, noting a cut one, #737). Adding fails if the name already exists or the image is full.

`-p` converts ASCII→PETSCII, but only when the file is added as SEQ (`-t seq`, or the host extension `.seq`).

Placement (for loaders that read sectors in a set order; sector-based images): `-s N` puts each next sector `N` sectors on along the track (the interleave; without it, the next free sector), `-b N` starts at sector `N`, `-e` on the empty track nearest the directory, `--track T` on track `T`; a file that fills its track goes on where the format would put it, at the same interleave. Without these options the format's own allocation is used.

```bash
disk45 add demo.d64 part1.prg PART1 -e -s 10   # an empty track, interleave 10
disk45 add demo.d64 loader.prg LOADER --track 1 -b 0
```

A **GEOS Convert file** (a `.cvt`, recognised by its signature whatever its extension) is added as a GEOS file: its info block, the record block and the record chains of a VLIR file, or the data chain of a sequential one, with the directory entry from the CVT (GEOS type, structure, date). The name is the one in the CVT unless `cbm_name` is given. See [GEOS Files](#geos-files).

A name with a path adds into a CBM subdirectory: `ASSETS/SPRITES` (the file `SPRITES` in `ASSETS`), `ASSETS/` (the host file's own name). The directory must exist (`mkdir`).

**Examples:**
```bash
disk45 add game.d81 build/main.prg GAME
disk45 add game.d81 build/main.prg          # CBM name "MAIN"
disk45 add game.d81 readme.seq README -p    # SEQ file, ASCII → PETSCII
disk45 add game.d81 notes.txt NOTES -t seq -p   # the same from a .txt
disk45 add game.d81 font.vfn FONT.VFN -t usr    # a USR file (tgi_load_vectorfont)
disk45 add game.d81 assets/sprites.bin SPRITES

for f in build/*.prg; do disk45 add game.d81 "$f"; done
```

#### extract / read

```
disk45 extract <image> <cbm_name> <host_file> [-p|--petscii]
```

Extract a file (name lookup is case-insensitive; `DIR/NAME` for a file in a subdirectory). `-p` converts PETSCII→ASCII (applied whatever the file type). The host file name is required; there is no stdout mode. A GEOS file is written as its Convert (CVT) form, the only form that keeps its info block and VLIR records; `extract-all` names GEOS files `<name>.cvt`.

```bash
disk45 extract game.d81 GAME recovered.prg
disk45 extract game.d81 README readme.txt -p
```

#### extract-all / extractall

```
disk45 extract-all <image> [output_dir] [pattern] [-p|--petscii]
```

Extract all files (or those matching `pattern`, default `*`) into `output_dir` (default `.`, created if missing). Host names get a type extension (`.prg`, `.seq`, `.usr`, `.rel`, `.del`); characters not allowed in host names become `_`. An existing host file is not overwritten: a numeric suffix is added (`GAME_1.prg`). `-p` converts PETSCII→ASCII for SEQ files only. A subdirectory becomes a directory of its name in `output_dir`, with its files (and so on down); the pattern is applied to the files of every directory.

```bash
disk45 extract-all backup.d81                    # into the current directory
disk45 extract-all backup.d81 ./recovered/
disk45 extract-all backup.d81 ./levels/ "LEVEL*"
disk45 extract-all backup.d81 ./text/ "*" -p
```

#### copy / cp

```
disk45 copy <src_image> <pattern> <dst_image> [-r|--recursive]
```

Copy the root-directory entries matching `pattern` between images of any formats, keeping the file type (each one copied is listed, then `Copied N file(s) [and N directories] from SRC to DST`; no match is an error). The destination must already exist (create it first). Files whose name already exists in the destination are skipped with a warning. A subdirectory that matches is passed over with a note (`ASSETS/ is a directory: not copied (copy -r copies it)`), or with `-r` made in the destination (if it is not there) and copied with everything in it, whatever the pattern; the destination must be a format with subdirectories.

```bash
disk45 create new.d81
disk45 copy old.d64 "*" new.d81
disk45 copy games.d81 "LEVEL*" backup.d64
disk45 copy games.d81 "*" new.d81 -r     # subdirectories too
```

#### convert

```
disk45 convert <source> <target>
```

Create `target` (format from its extension) and copy every root-directory file of `source` into it, keeping the disk name and ID. Subdirectory entries are skipped; files that do not fit produce a warning.

If `source` is a single file (`.prg`, `.seq`, `.usr` or `.cvt`), a blank target named `CONVERTED` (ID `CV`) is created and the file is added under its upper-cased base name (a `.cvt` file becomes a GEOS file on a disk image target, and is stored as-is, as a PRG, elsewhere). Between disk images, GEOS files are rebuilt as GEOS files and a GEOS disk's signature is kept (D64/D71 targets).

```bash
disk45 convert game.d64 game.d81
disk45 convert game.d81 game.d64          # files that don't fit are skipped
disk45 convert main.prg release.d81       # one PRG → new disk
disk45 convert games.d64 archive.ark
for f in *.d64; do disk45 convert "$f" "${f%.d64}.d81"; done
```

#### remove / delete / rm

```
disk45 remove <image> <cbm_name>
```

Delete one file (exact name, no wildcards; `DIR/NAME` in a subdirectory). A subdirectory is removed with `rmdir`.

#### rename / mv

```
disk45 rename <image> <old_name> <new_name>
```

Works for files and for CBM subdirectory entries, in the root or a subdirectory (`DIR/OLD DIR/NEW`). A new name in another directory moves the file there (`mv GAME TOOLS/`, `mv TOOLS/GAME GAME2`); a subdirectory is renamed but not moved.

#### lock / unlock

```
disk45 lock <image> <cbm_name>
disk45 unlock <image> <cbm_name>
```

Set or clear the locked flag (bit 6 of the file type; shown as `<`; `DIR/NAME` in a subdirectory). disk45's own `remove` does not check this flag.

#### splat / unsplat

```
disk45 splat <image> <cbm_name>
disk45 unsplat <image> <cbm_name>
```

Clear or set the closed flag (bit 7 of the file type). Splat files show `*PRG` in listings. Sector-based images only, files in the root directory. An unclosed file is not read: `extract` reports it as not found and `extract-all` skips it with a warning (`unsplat` it first).

#### label

```
disk45 label <image> [-n name] [-i id]
```

Change the disk name and/or ID (at least one option is required).

### Disk Operations

#### The directory track for files (`--dir-sectors`)

DOS never puts a file on the directory track, so most of it is wasted on a disk with few files: a D81's track 40
holds 37 directory sectors (296 entries), a D64's track 18 holds 18. `create --dir-sectors N` keeps `N` of them for
the directory (the first directory sector and the `N - 1` after it: D64/D71 18/1-, D81 40/3-, D65 40/5-, D80/D82
39/1-) and lets files use the track's other sectors:

- The `N` sectors are marked used in the BAM from the start. Two bytes the format leaves unused record `N` and its
  complement (D64 18/0 `$FE`-`$FF`, D71 53/0 `$FE`-`$FF`, D81 and D65 40/0 `$FE`-`$FF`, D80/D82 39/0 `$04`-`$05`; free
  in [Schepers' documents](https://ist.uwaterloo.ca/~schepers/formats.html)). Every later command (`add`, `copy`,
  `validate`, `repair`, `dir-shrink`, `dir-ensure`) reads them. A disk without them is as it always was.
- A file takes the directory track's free sectors last, once the rest of the disk is full, so a disk that is not
  full is laid out as without the option.
- The directory grows only into its `N` sectors. When they are full, `add` (and `dir-ensure`) fail:
  `the directory is full (its N sectors, --dir-sectors, are all in use)`. `dir-shrink` keeps the sectors it unlinks
  for the directory.
- `list` shows the directory track's free sectors after the count DOS shows (`0 blocks free (+7 on the directory
  track).`; the PETSCII listing `--petscii`, as a C64 shows it, does not). `info` adds `Free sectors: 0 (+7 on the directory
  track)` and a `Directory:` line: the sectors kept, how many are in use.

The DOS reads such files as any other: it follows a file's chain of sectors whatever their track (a file whose chain
runs onto track 40 of a D81 is read by the MEGA65's DOS in `test_xemu.sh`). A drive's own SAVE never uses those
sectors. Its VALIDATE keeps the files' sectors but frees the directory's reserved sectors not yet in use. disk45 still
keeps those for the directory, `validate` names them (`kept for the directory (--dir-sectors) but marked free in
BAM`), and `repair` marks them used again.

D90, D60 and CMD images are refused: a D90 or a CMD native partition already puts files on any track. A D71's second
BAM track (53) is not used for files.

```bash
disk45 create game.d81 -n "GAME" -i "GM" --dir-sectors 6   # 48 entries, 31 more sectors for files
```

#### info

```
disk45 info <image>
```

Show metadata. TAP images show version, platform, the timing they are decoded with, data size, file count and each file's state (`verified`, `repaired` with why, `DAMAGED` with why; see [Tape Formats](#tape-formats)); GEOS CVT files show GEOS name, type, structure (VLIR/sequential, record count), class, author and description; disk images formatted for GEOS also show the `GEOS format` signature; other images show format, name, ID, tracks, total/free sectors, image size and file count.

For a D1M / D2M / D4M the first lines are the whole image (`Whole image:  1658880 bytes, 6480 sectors, 2 partitions`) and the partition the lines that follow describe (`Partition:    1 "GAMES"`, the default native one); the partition table comes last.

#### validate / check

```
disk45 validate <image>
```

Check BAM consistency of a sector-based image: files found, sectors used by files, sectors marked used, free sectors, and counts of cross-linked sectors, orphaned sectors and broken chains. Exit status 1 if errors are found (archives always report "Validation not supported").

"Used" means: the directory and its subdirectories, every file's sectors (a REL file's side sectors, a GEOS file's info block and records), the header and the format's own reserved sectors (the BAM sectors: D71 53/0, D81 40/1-2, D65 40/1-4, D80/D82 38/0, 38/3 (38/6, 38/9); CMD's boot block and BAM; D90's configuration, bad-block and BAM sectors).

#### repair

```
disk45 repair <image> [--dry]
```

Rebuild the BAM from the file chains: every sector in use (as `validate` counts them) is marked used, every other one free. `--dry` (or `-n`) prints what would change and writes nothing (a read-only format needs it; an archive has no BAM and is an error). With nothing to change it prints `The BAM matches the files`. Broken chains and cross-links are reported as warnings; the files are not changed. A fresh image of every writable format needs no change (`test_disk45.sh`).

```
$ disk45 repair game.d64 --dry
Would mark used: 1 sector (17/0)
Would free: 1 sector (1/0)
```

#### basic

```
disk45 basic <image> <name> [--v2|--v7|--65]
disk45 basic <file.prg> [--v2|--v7|--65]
```

List a tokenized BASIC program as LIST shows it (`10 PRINT "HELLO WORLD"`), from an image (`DIR/NAME` in a subdirectory) or a `.prg` on the host. The dialect comes from the load address — `$0801` BASIC V2 (C64), `$1C01` BASIC V7 (C128, with its `$CE xx` / `$FE xx` tokens), `$2001` BASIC 65 (the tokens basic45 writes) — or from `--v2`, `--v7`, `--65` (short: `-2`, `-7`, `-6`). Keywords and letters are upper case, shifted letters lower case; in strings and REM text control codes are `{name}` escapes (`{clear}`, `{red}`, `{f1}` ...) and other bytes `{$xx}`. basic45 `--decompile` turns a BASIC 65 program into basic45 source instead.

#### shell

```
disk45 shell
```

Run disk45 commands one per line without starting disk45 for each (the prompt shows the attached image; without a terminal, as in `... | disk45 shell`, there is no prompt). `attach <image>` makes an image the one of the following commands: `list`, `add file.prg NAME`, `extract NAME out.prg`, `mkdir`, `tree`, `basic NAME`, ... leave it out (naming another image still works); `detach` drops it. `!<command>` runs a host shell command, `history` lists the commands entered, `help` (or `?`) shows these, `quit` (`exit`, `q`, or end of input) leaves; a line starting with `#` is a comment. Words are split at spaces, `"..."` keeps them together. Line editing is the terminal's own (no external line-editing library, so no tab completion). The exit status is the last command's.

#### edit

```
disk45 edit <image> <track> <sector>
```

A full-screen sector editor: the sector's 256 bytes as hex (16 a row, with their characters), the byte under the cursor in reverse. The arrow keys move; two hex digits set the byte under the cursor (the first changes its high half) and move on; `n` / `p` (Page Down / Page Up) go to the next / previous sector (the cursor stays); `w` writes the image; `q` quits, asking for a second `q` when there are unwritten changes. Keys piped in work the same without the screen (`printf 'ABwq' | disk45 edit x.d64 18 0`), which is how `test_disk45.sh` tests it.

`disk45 edit game.d81 40 0` on a D81's header sector, after → four times (to `$04`, the disk name) and `4E4557` (`NEW`) then `w`: the bytes typed are in place, the cursor (here in `[ ]`, reverse on the screen) has moved on to `$07`, and the status line says the image was written:

```
game.d81  track 40 sector 0

00: 28 03 44 00 4E 45 57 [47] 41 4D 45 A0 A0 A0 A0 A0  (.D.NEW[G]AME
10: A0 A0 A0 A0 A0 A0 4D 47 A0 33 44 A0 A0 00 00 00        MG 3D  ...
20: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00  ................
…
F0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00  ................

arrows move, hex digits set the byte, n/p next/previous sector, w write, q quit
written
```

Before the `w` the title line ends `(changed)`. The same keys piped in (`printf '\033[C\033[C\033[C\033[C4E4557wq' | disk45 edit game.d81 40 0`) make the same image, printing nothing; `disk45 list` then shows `0 "NEWGAME" MG`. Piped keys without a `w` print `disk45 edit: changes not written (no w)` on stderr.

#### diff / compare

```
disk45 diff <image1> <image2> [--sectors]
```

Compare two images. By default the files, subdirectories included (`DIR/NAME`): `- NAME` only in the first, `+ NAME` only in the second, `~ NAME: size a -> b crc X -> Y` changed (type, size, CRC-32 of the contents), and a different disk name or ID. `--sectors` (`-s`) compares every sector of two images of the same geometry and lists those that differ (`41/1: 256 bytes differ (first at $00)`). Exit status 0 when they are the same, 1 when they differ, 2 on an error. The images may be of different formats for the file comparison (`disk45 diff game.d64 game.d81`).

`v2.d81` is `v1.d81` with `GAME` replaced by a larger file, `NOTES` removed, `README` and `LEVELS/L2` added and the ID changed:

```
$ disk45 diff v1.d81 v2.d81
~ GAME: size 119 -> 316 crc EEA8C8AA -> 0C253A5A
- NOTES (PRG, 1 blocks)
+ LEVELS/L2 (PRG, 1 blocks)
+ README (PRG, 2 blocks)
~ disk name/ID: "MY GAME" MG -> "MY GAME" M2
5 difference(s)
$ disk45 diff v1.d81 v2.d81 --sectors
40/0: 1 byte differ (first at $17)
40/1: 1 byte differ (first at $05)
40/2: 3 bytes differ (first at $05)
40/3: 8 bytes differ (first at $1E)
41/0: 255 bytes differ (first at $00)
…
10 sector(s) differ
$ disk45 diff v1.d81 v1.d81
The files are the same
```

(exit status 1, 1, 0). The header (40/0), the BAM (40/1, 40/2) and the directory (40/3) change with any file; the rest are the files' sectors.

#### bam / map

```
disk45 bam <image>
```

Visual sector allocation map per track (`.` = free, `#` = allocated) with free/total counts. Sector-based images only.

### Block-Level Operations

These work on sector-based images. Track, sector and offset are decimal; every number (also `bpoke`'s and `bfill`'s byte values) can be given as `0x` or `$` hex too (a leading `0` is octal); anything else is an error ("'zz' is not a number").

#### dump / hex

```
disk45 dump <image> [track] [sector]
```

Hex dump with ASCII. No arguments: the format's header sector (`BAM / Header:`; 18/0 on a D64/D71, 40/0 on a D81/D65, 39/0 on a D80/D82, 76/20 on a D90/D60, 1/1 on a CMD native partition; #736). A track only: every sector of that track.

#### bread

```
disk45 bread <image> <track> <sector> [output_file]
```

Read a raw 256-byte sector into a file, or hex-dump it if no file is given.

#### bwrite

```
disk45 bwrite <image> <track> <sector> <input_file>
```

Write a raw sector from the first 256 bytes of a file (a shorter file leaves the rest of the sector as it was).

#### bpeek

```
disk45 bpeek <image> <track> <sector> <offset> [count]
```

Print `count` (default 1) bytes as hex, starting at `offset`.

#### bpoke

```
disk45 bpoke <image> <track> <sector> <offset> <value> [value...]
```

Write byte(s) starting at `offset`.

#### bfill

```
disk45 bfill <image> <track> <sector> <value>
```

Fill a sector with one byte value.

#### chain

```
disk45 chain <image> <filename>
```

Display a file's sector chain (root directory files) with sector and byte counts.

```
File "LEVEL1" chain:
  19/0 → 19/1 → 19/2 → 19/3 → 19/4 → 19/5 → 19/6 → 19/7 → 19/8 → 19/9
   → 19/10 → 19/11
  12 sector(s), 3000 bytes
```

### REL File Operations

REL files work on the sector-based images (D64, D71, D81, D65, D80, D82, D90/D60, CMD), laid out as CBM DOS does: the records packed one after another across the data sectors (254 data bytes each; a record can span two), an empty record being `$FF` and `$00`s, side sectors listing the data sectors (6 per group, 120 data sectors each), and on D81/D65, D82, D90/D60 and CMD native partitions a super side sector in front of the groups (as the 1581, the 8250's DOS 2.7, the D9090/D9060 and CMD drives use, following VICE; the 8050's D80 has none). `rel-create` on a D81 gives the same sectors as BASIC 65's DOS creating the file, and BASIC 65 reads, writes and extends a REL file disk45 made (`test_disk45_rel_xemu.bas` on xemu). The D64/D71 layout follows the 1541/1571 format;

#### rel-create

```
disk45 rel-create <image> <name> <record_len> [num_records]
```

Create a REL file with fixed-length records (1-254 bytes, default 10 records). As DOS does, the file fills its last data sector, so it can hold more records than asked (`rel-create x 20 30` makes 38); all of them are empty. Without a super side sector (D64, D71, D80) a REL file holds at most 720 data sectors.

#### rel-read

```
disk45 rel-read <image> <name> <record_num>
```

Print a record (1-based) as hex and as text.

#### rel-write

```
disk45 rel-write <image> <name> <record_num> <data...>
```

Write a record. Each data argument is a byte as a number (decimal, `0x` or `$` hex) or a string in literal double quotes (pass `'"HELLO"'` from the shell), whose bytes are written as they are (no PETSCII conversion). Data is zero-padded to the record length; more data than the record holds is an error, as is a record past the end (DOS extends a REL file when a program writes past it; `rel-write` does not).

#### rel-list

```
disk45 rel-list <image> <name>
```

Show the record count and the records that are not empty.

```bash
disk45 rel-create data.d64 SCORES 20 30
disk45 rel-write data.d64 SCORES 3 '"HELLO"'
disk45 rel-read data.d64 SCORES 3
disk45 rel-list data.d64 SCORES
```

### Subdirectory Operations

CBM subdirectories (file type `CBM`) work on all sector-based images (D64, D71, D81, D65, ...); on a CMD native partition, subdirectories are its own type `DIR` (see [Hard Drives & CMD Devices](#hard-drives--cmd-devices)). Paths use `/`: `list`, `add`, `extract`, `remove`, `rename`, `lock`/`unlock`, `mkdir`, `rmdir`, `dir-shrink`, `dir-ensure` and the FUSE mount work inside them, and `validate` checks their files.

A subdirectory is disk45's own layout: the `CBM` entry's first data sector starts the subdirectory's directory chain, and its files share the disk's BAM. This is not a 1581 partition (which has its own header and BAM and must cover whole tracks), so a 1581 drive does not see the files inside one.

#### mkdir

```
disk45 mkdir <image> <dirname>
disk45 mkdir <image> PARENT/NEWDIR       # nested
```

Create a subdirectory. The parent directory chain is extended by a sector when it is full.

#### rmdir

```
disk45 rmdir <image> <dirname>
```

Remove an empty subdirectory (`PARENT/DIR` for nested ones), free its sectors, and trim empty trailing sectors of the parent directory.

#### tree

```
disk45 tree <image>
```

Display the directory tree recursively.

```
MY GAME/
  ASSETS/
    SPRITES/
  GAME (PRG, 12 blocks)
  README (SEQ, 1 blocks)
```

#### dir-shrink

```
disk45 dir-shrink <image> [path]
```

Free empty trailing sectors of a directory chain (root, or the subdirectory `path`). On a disk made with
`--dir-sectors` the directory's reserved sectors stay used, for it to grow back into.

#### dir-ensure

```
disk45 dir-ensure <image> <min_free_slots> [path]
```

Make sure a directory has at least N free entry slots, adding sectors (8 slots each) as needed (on a disk made with
`--dir-sectors`, only its reserved sectors: an error when they are all in use).

### FUSE Filesystem Mount

```
disk45 mount <image> <mountpoint> [-ro|--readonly] [fuse options...]
```

Mount an image as a Linux directory using FUSE3. Only available when disk45 was built with libfuse3 (the Makefile detects it with `pkg-config fuse3`, and says at the start of a build whether it is in; the command then appears in the usage text; a disk45 built without it lists `mount` there as not in the build, and `disk45 mount` prints `Error: disk45 mount is not available: this disk45 was built without FUSE 3` and returns 1). Before mounting, disk45 asks for what the machine must have and names what is missing (`Error: disk45 mount cannot run here: …`, exit status 1): `/dev/fuse` (the kernel's fuse module; absent in most containers) and, for anyone but root, the `fusermount3` helper of the distribution's `fuse3` package on the `PATH`. The prebuilt Linux archives' disk45 has libfuse 3 linked in, so those two are all it needs. disk45 stays in the foreground until unmounted; extra arguments are passed to FUSE.

- Files appear with type extensions (`GAME.prg`, `README.seq`). CBM subdirectories appear as directories at any depth (`SUB/INNER/NOTE.seq`): files in them are created, written, renamed and deleted as in the root, `mkdir`/`rmdir` create and remove (empty) subdirectories, and `mv` moves a file between directories (a directory is renamed but not moved: `EXDEV`).
- Read/write: create, write, truncate, rename and delete files; the image is saved after every change. A new file's type comes from its extension (`.prg`, `.seq`, `.usr`, `.rel`; others become PRG); names are limited to 16 characters.
- Images with no tracks (TAP, T64, ARK, ARC/SDA, LNX, CVT, P00) and read-only formats are always mounted read-only.
- Files are listed with their type as a suffix (`NAME.prg`, `.seq`, `.usr`, `.rel`). A file created under a name with one of those suffixes gets that type; under any other name (`new.txt`, `notes`) it is a PRG named as written (`NEW.TXT`, listed as `NEW.TXT.prg`), and the name it was created under goes on naming it.
- GEOS files appear as `<name>.cvt`, their Convert (CVT) form (as `extract` writes it). A `.cvt` copied into the mount (or a GEOS file rewritten) is buffered and becomes a GEOS file when it is closed, named after the file (case kept); data that is not a CVT is stored as a USR file. Renaming keeps a GEOS name's case; deleting frees all its sectors.
- The image path may be relative (it is made absolute; FUSE runs from `/`); a change that cannot be saved fails with an I/O error.
- Every file and directory is owned by the user who mounted the image and dated with the image file's modification time (the CBM formats keep no dates); macFUSE checks permissions against that owner.
- `df` reports image blocks.

```bash
mkdir /tmp/cbm
disk45 mount game.d81 /tmp/cbm &
ls /tmp/cbm/                    # GAME.prg  README.seq
cp newfile.prg /tmp/cbm/        # add file to image
rm /tmp/cbm/OLD.prg             # remove file
fusermount3 -u /tmp/cbm         # unmount (disk45 then exits)
```

A CMD partition (`disk.d2m:N` or `:NAME`) or a zip member (`archive.zip:member.d81`) is mounted as any other image; an emulated partition and a zip member are written back into their container after each change (the zip's member deflated again, the others kept):

```
$ disk45 create fd.d2m -P native:WORK,1581:GAMES
Created D2M (CMD FD-2000 HD) image: fd.d2m (12 tracks, 786432 bytes)
$ disk45 add fd.d2m:2 avg.prg AVG
Added "AVG" (119 bytes, PRG)
$ disk45 mount fd.d2m:GAMES mnt &
Mounting fd.d2m:GAMES on mnt (read-write)
$ ls mnt
AVG.prg
$ cp hello.txt mnt/readme.txt
$ fusermount3 -u mnt
$ disk45 list fd.d2m:2
0 "GAMES" CC
1	"AVG"	PRG
1	"README.TXT"	PRG
3158 blocks free.

$ zip -q pack.zip disk1.d81 disk2.d64
$ disk45 mount pack.zip:disk1.d81 mnt &
Mounting pack.zip:disk1.d81 on mnt (read-write)
$ ls mnt mnt/LEVELS
mnt:
GAME.prg
LEVELS
NOTES.prg

mnt/LEVELS:
L1.prg
$ cp hello.txt mnt/new.txt
$ fusermount3 -u mnt
$ disk45 list pack.zip:disk1.d81
0 "MY GAME" MG
1	"GAME"	PRG
1	"NOTES"	PRG
1	"LEVELS"	CBM
1	"NEW.TXT"	PRG
3155 blocks free.
```

### MEGA65 SD Card Images

```
disk45 sd create <card.img> <size> [--label NAME] [--no-syspart] [--syspart SIZE]
                                   [--onboarded] [config options] [-f]
disk45 sd info <card.img>
disk45 sd list <card.img> [dir]
disk45 sd add <card.img> <file> [card-path] [-f]
disk45 sd extract <card.img> <card-path> [file]
disk45 sd rm <card.img> <card-path>
disk45 sd mkdir <card.img> <dir>
disk45 sd mv <card.img> <from> <to>
disk45 sd check <card.img>
disk45 sd config <card.img> [config options]
```

`sd create` refuses to overwrite an existing file without `-f` (`--force`). `sd extract` without a host file name writes the card file's own name into the current directory. The subcommands have aliases: `ls`/`dir` (list), `put` (add), `get` (extract), `remove`/`delete` (rm), `rename` (mv), `validate` (check); `on`/`off` values may also be `1`/`0` or `yes`/`no`. `sd create` and `sd config` reject an option they do not know (`Error: unknown option --x`); the other subcommands take a `-` argument as a name (`sd add`'s only option is `-f`). `sd list` leaves out hidden entries and marks a fragmented file `(fragmented)`. `disk45 sd --help` (or `-h`) prints the list; `-V` / `--version` are not answered after `sd`.

An SD card image is what xemu uses (`~/.local/share/xemu-lgb/mega65/mega65.img`, or `-sdimg`) and what `dd` reads from or writes to a real MEGA65 card: an MBR partition table, a FAT32 data partition (type `$0B`/`$0C`) and the MEGA65 system partition (type `$41`). The image is read and written sector by sector, so multi-gigabyte cards are fine. `sd create` makes a sparse file.

**`sd create`** lays the card out as the MEGA65's FDISK utility does (mega65-fdisk; xemu's `sdcontent.c` copies the same algorithm). Apart from card sector 1 (the configuration, which xemu writes during onboarding), xemu's signature block in sector 2 and the backup FS information sector (which xemu's own erase step overwrites), the first 4 MB of a 4 GB disk45 card are identical to xemu's card:

- **MBR**: disk signature `$A6CB7D83`. Partition 1 is FAT32 (`$0C`, LBA) from sector 2048. Partition 2 is the system partition (`$41`) at the end of the card. FDISK makes it half the card, at most 2 GB, in whole MB; `--syspart SIZE` sets the size and `--no-syspart` leaves it out.
- **FAT32**: FDISK's boot sector ("MEGA65r1", a "MEGA65 HYPPOBOOT" message for PCs), 568 reserved sectors, 2 FATs, 4 KB clusters (as many as fit beside their FATs), the root directory in cluster 2, FS information sector 1 and the backup boot sector 6 (+7). The volume label in the root directory is FDISK's `M.E.G.A.65!`; `--label` changes it. fsck.vfat rejects `.` in labels, and disk45 warns about such characters.
- **System partition**: the `MEGA65SYS00` header with the freeze and service slot areas (512 KB slots, sized as FDISK does), then 1 MB reserved and the slot directories.
- **Configuration sector**: written to **card sector 1**, where current hypervisors read it. They moved it out of the system partition so PAL/NTSC can be chosen without one. A copy goes to the system partition's sector 1, which older hypervisors read. FDISK's values: version 1.1, NTSC, audio amplifier on, mono, Amiga mouse as 1351, MAC `41:41:41:41:41:41`, default disk `mega65.d81`, DMAgic F018B. Onboarding is pending, so the MEGA65 (and xemu) run the onboarding utility on the first boot.
- **`--onboarded`** writes what that utility sets: onboarding done (`$0E` bit 7), long file names on, SID 8580, DMAgic F018B, a random locally administered MAC. Use it for cards that should boot straight to BASIC, for example under xemu.

Cards below 512 MB have fewer than 65525 clusters (FDISK formats them like that too). Tools such as fsck.vfat warn about it, and disk45 prints a note.

**Files.** `sd add` copies a host file onto the card. The default name is the file's own; a card path ending in `/` or naming a directory puts the file inside it; `-f` replaces an existing file. Every file is stored in **one contiguous run of clusters**, because the MEGA65 mounts only unfragmented D81 images. Names that are not valid 8.3 names get a long file name (VFAT) and a `NAME~N.EXT` short name. All-lower-case 8.3 names keep their case through the NT case flags, as Linux does. Names compare case-insensitively against both forms. Paths use `/`. `sd rm` removes files and empty directories. `sd mv` renames and moves (a moved directory's `..` is updated). Changes write both FATs and update the FS information sector's free count.

**`sd check`** walks the directory tree and reports:
- errors: cross-linked clusters, chains that run into free or bad clusters, chain lengths that don't match file sizes, lost clusters, FAT copies that differ
- warnings: fragmented files (for D81/D64/D71/D65 also "the MEGA65 cannot mount it"), names longer than the 64 characters the MEGA65 handles, a stale free count

**`sd info`** shows the partition table, the FAT32 volume (label, cluster size, free space, FAT size), the system partition's slots and the configuration.

**`sd config`** shows or changes the configuration sector:

| Option | Byte | Meaning |
|--------|------|---------|
| `--pal` / `--ntsc` | `$02` bit 7 | video standard |
| `--hdmi-audio on\|off` | `$0D` bit 1 | HDMI with digital audio, or pure DVI |
| `--audio-amp on\|off`, `--swap-stereo on\|off`, `--mono on\|off`, `--dac pdm\|pwm` | `$03` bits 0, 5, 6, 7 | audio |
| `--floppy sd\|drive` | `$04` bit 0 | F011 uses SD card disk images or the 3.5" drive |
| `--amiga-mouse on\|off` | `$05` bit 0 | Amiga mice as 1351 |
| `--mac XX:XX:XX:XX:XX:XX\|random` | `$06`-`$0B` | Ethernet MAC |
| `--super-sfx on\|off` | `$0C` | Super SFX cartridge emulation |
| `--onboarding done\|pending`, `--onboarded` | `$0E` bit 7 | whether onboarding has run |
| `--lfn on\|off` | `$0F` bit 7 | long file names in the hypervisor |
| `--default-disk NAME` | `$10`-`$1F` | disk image mounted at boot |
| `--dmagic old\|new` | `$20` | DMAgic F018A or F018B |
| `--crt-emulation on\|off`, `--blur on\|off` | `$21` bits 5, 3 | scanlines, horizontal blur |
| `--sid 6581\|8580` | `$22` | SID type |

The hypervisor applies the sector only if its version is 1.1. A card without one (version 0, for example a card formatted elsewhere) runs onboarding. When the card has no configuration yet, `sd config` starts from the system partition's copy, else from FDISK's values.

```bash
# a card for xemu: boots straight to BASIC with the card's ROM and D81
disk45 sd create card.img 1G --onboarded --pal
disk45 sd add card.img ~/.local/share/xemu-lgb/mega65/MEGA65.ROM
disk45 sd add card.img game.d81 MEGA65.D81
xemu-xmega65 -sdimg $PWD/card.img -defd81fromsd -romfromsd

disk45 sd list ~/.local/share/xemu-lgb/mega65/mega65.img        # xemu's own card
disk45 sd extract card.img MEGA65.D81 saved.d81 && disk45 list saved.d81
```

xemu mounts its own external default D81 instead of the card's `MEGA65.D81` unless it is given `-defd81fromsd`. `test_xemu.sh` boots a disk45 card this way (`test_disk45_sd_xemu.bas`): BASIC reads a file disk45 put on the card's D81 and writes one, which disk45 then finds. `test_disk45.sh` checks the layout bytes, the file operations and the configuration, and runs `fsck.vfat` when it is installed.

### GEOS Files

GEOS files on D64, D71, D81, D65 and D80/D82 images ([GEOS.TXT](https://ist.uwaterloo.ca/~schepers/formats/GEOS.TXT)) use directory bytes `$15`-`$1D`: the info block's T/S, the structure (`0` sequential, `1` VLIR), the GEOS file type and a time stamp. A VLIR file's first T/S is its record block: up to 127 sector chains (`00/00` ends the list, `00/FF` is an absent record).

- `list` marks them (`GEOS Application, VLIR`); names keep their mixed-case ASCII and are matched case-insensitively.
- `extract` writes the [CVT](https://ist.uwaterloo.ca/~schepers/formats/CVT.TXT) form, `add` takes one; `copy`/`convert` move GEOS files between disk images as GEOS files. The CVT layout is the one cbmconvert reads and writes: the directory entry and `PRG formatted GEOS file V1.0`, the info block, for VLIR the record block (block count and last-byte index per record) and the records padded to 254-byte blocks. An empty record takes one block, as cbmconvert's writer places it.
- `remove` and `validate` count a GEOS file's info block, record block and records (and a REL file's side sectors), and `validate` the border sector of a GEOS disk.
- `create --geos` formats a D64/D71 for GEOS; `info` shows the signature.

`test_disk45.sh` builds CVT files with `src/test/mkcvt.py` and checks that they survive add/extract, copy to a D81 and convert to a D71 byte for byte, and (where FUSE works) through a mount, which shows GEOS files as `<name>.cvt`.

### Catalog (Collection Indexing)

SQLite index of image collections with a CRC32 of each file's contents. It is in a disk45 built with SQLite: the Makefile detects SQLite's headers and says at the start of a build whether the catalog is in (`make check-deps` names the package to install; `make HAVE_SQLITE=` builds without it). Without SQLite `disk45 catalog` prints `Error: disk45 catalog is not available: this disk45 was built without SQLite` and returns 1, and the usage text says so. Every subcommand accepts `--db <file>`; the default database is `~/.disk45-catalog.db` (`disk45-catalog.db` in the current directory when `HOME` is not set; [CONFIGURATION.md](CONFIGURATION.md)). Running `disk45 catalog` alone prints the subcommand list.

Indexed: every disk image format disk45 reads (`.d64 .d71 .d81 .d65 .d80 .d82 .d90 .d60 .d1m .d2m .d4m .dnp .x64 .g64 .g71 .nib .nbz .t64 .tap .ark .arc .sda .lnx .p00 .cvt`, also with `.gz`, and Zipcode sets by their `1!` file), and the disk images inside containers: each image in a `.zip` and each disk image file on a MEGA65 SD card image is indexed as its own image, with the path `pack.zip:disk.d64` or `card.img:/GAMES/X.D81` (paths that disk45's other commands open too). A GEOS file's CRC32 and size are those of its Convert (CVT) form (its info block and every VLIR record), and `search` marks it `(GEOS Application, VLIR)`; a catalog made by an older disk45 gains the column on the next build.

#### catalog build / update

```
disk45 catalog build <dir|image> [more...] [--db file]
```

Scan directories recursively (or index single image files and containers). Incremental: images whose modification time is unchanged are skipped (and counted as unchanged); changed ones are re-indexed; a changed container is re-indexed as a whole, so members it lost disappear. `update` is a synonym.

#### catalog search

```
disk45 catalog search <pattern> [--db file]
```

Search file names (case-insensitive, `*` and `?` wildcards). Shows name, type, blocks, CRC32 and image path.

```
  LEVEL1            PRG     12 blk  99466F4E  coll/c.d64
  LEVEL1            PRG     12 blk  99466F4E  coll/g.d81
2 result(s)
```

#### catalog list

```
disk45 catalog list [--db file]
```

One line per indexed image: path, format, disk name, file count.

#### catalog duplicates

```
disk45 catalog duplicates [--db file]
```

Group files with identical CRC32 (empty files are ignored).

#### catalog stats

```
disk45 catalog stats [--db file]
```

Image and file counts with format and file-type breakdowns.

#### catalog prune

```
disk45 catalog prune [--db file]
```

Remove entries for images that no longer exist (for a container member: whose container no longer exists).

### Encoding Filters

```
disk45 -a2p    # or --ascii-to-petscii: ASCII → PETSCII (stdin → stdout)
disk45 -p2a    # or --petscii-to-ascii: PETSCII → ASCII (stdin → stdout)
```

These use the same conversion as `-p` (see [PETSCII Content](#petscii-content--p)).

```bash
disk45 -p2a < commodore_file > text.txt
echo "HELLO" | disk45 -a2p > hello.seq
```

### Batch Scripting

```
disk45 batch <scriptfile>        # or: disk45 --batch <scriptfile>
```

Run one disk45 command per line (without the `disk45` prefix). Blank lines and lines starting with `#` or `;` are ignored. Arguments are split on spaces; double quotes group words and are removed. A failing line is reported (`(script line N failed)`) and execution continues; the exit status is 1 if any line failed. `batch` cannot be nested.

```bash
# build_disk.script
create game.d81 -n "MY GAME" -i "MG"
add game.d81 build/main.prg GAME
add game.d81 assets/sprites.bin SPRITES
mkdir game.d81 ASSETS
validate game.d81
```

```bash
disk45 batch build_disk.script
```

## Common Use Cases

### Game Disk

```bash
disk45 create game.d81 -n "MY GAME" -i "MG"
cc45 -O2 src/main.c -o build/main.prg
disk45 add game.d81 build/main.prg GAME
disk45 add game.d81 assets/sprites.bin SPRITES
disk45 add game.d81 assets/music.bin MUSIC
disk45 validate game.d81
disk45 create backup.d81 && disk45 copy game.d81 "*" backup.d81
```

### Archival and Recovery

```bash
disk45 info old_disk.d64
disk45 validate old_disk.d64
disk45 convert old_disk.d64 archive.d81
disk45 extract-all archive.d81 recovered/
disk45 catalog build ./disk_collection/ --db games.db
disk45 catalog duplicates --db games.db
```

### Makefile Integration

```makefile
game.d81: build/main.prg build/sprites.bin
	disk45 create $@ -n "MY GAME" -i "MG"
	disk45 add $@ build/main.prg GAME
	disk45 add $@ build/sprites.bin SPRITES
	disk45 validate $@
```

## Supported Formats

R/W means `create`, `add`, `remove` etc. work and the image is written back in its own format. R means the format can be read (list, info, extract, copy/convert from).

### Commodore Floppy Disks

| Extension | Format | R/W | Size | Notes |
|-----------|--------|-----|------|-------|
| `.d64` | 1541 | R/W | 170 KB, 35 tracks | C64 standard. `-t` pads to 36-40 tracks. |
| `.d71` | 1571 | R/W | 340 KB, 70 tracks | C128 double-sided. |
| `.d81` | 1581 | R/W | 800 KB, 80 tracks | C65/MEGA65. **Recommended.** |
| `.d65` | MEGA65 | R/W | 1.6 MB, 162 tracks | MEGA65 native extended. The BAM (40/1-40/4, 40 six-byte track entries each) has no room for tracks 81 and 122: disk45 never allocates them (6360 blocks free on a new image, without the directory track 40). |
| `.d80` | 8050 | R/W | 533 KB, 77 tracks | CBM PET 8050. Header 39/0 → BAM 38/0, 38/3 → directory 39/1 ([D80-D82.TXT](https://ist.uwaterloo.ca/~schepers/formats/D80-D82.TXT)). |
| `.d82` | 8250 | R/W | 1 MB, 154 tracks | CBM PET 8250. BAM 38/0, 38/3, 38/6, 38/9 (50 tracks each); all 154 tracks are used. |
| `.x64` | Extended D64 | R/W | D64 + 64-byte header | |

### Hard Drives & CMD Devices

| Extension | Format | R/W | Size | Notes |
|-----------|--------|-----|------|-------|
| `.d90` | D9090 | R/W | 7.5 MB | CBM hard drive (6 heads, 192 sectors per track). |
| `.d60` | D9060 | R/W | 5 MB | CBM hard drive (4 heads, 128 sectors per track). |
| `.d1m` | FD-2000 DD | R/W | 810 KB | CMD FD-2000 double density (3240 sectors). |
| `.d2m` | FD-2000 HD | R/W | 1.58 MB | CMD FD-2000 high density (6480 sectors). |
| `.d4m` | FD-4000 ED | R/W | 3.16 MB | CMD FD-4000 extra density (12960 sectors). |
| `.dnp` | CMD Native | R/W | ≤ 16 MB | CMD native partition (a hard disk partition); `create -t N` gives N tracks (default 32, 2 MB). |

**D9090/D9060** images are laid out as VICE (which follows the drives' DOS 3.0) reads and writes them; there is no Schepers document for them. 153 cylinders, tracks 0-152, of 6 (D9090) or 4 (D9060) heads × 32 sectors, so a track has 192 or 128 sectors (sector = head × 32 + sector on the head); the image is the tracks in order, 7,520,256 or 5,013,504 bytes, and the size tells them apart (either extension loads either). 0/0 is the configuration block (`$00-$01` the bad-block list 0/1, `$03` `$FF`, `$04-$05` the directory 76/10, `$06-$07` the header 76/20, `$08-$09` the first BAM sector 1/0, `$0A-$0B` the ID), 0/1 the bad-block list (`$FF`s). The header holds the directory link, the name at `$06`, the ID at `$18` and the DOS version `3A` at `$1B`. The BAM is a chain of sectors (1/0, 9/0, 17/0, ... on a D9090, 8 tracks each; 1/0, 13/0, ... on a D9060, 12 tracks each; the last link 255/255): `$02-$03` the previous one, `$04` the first track it covers, `$05` the track after its last, and from `$10` 5 bytes per track and head, the free count and 32 bits (bit n of byte k = sector 8k+n of that head, 1 = free). Files are never put on track 0 (a link to track 0 ends a chain). `test_disk45.sh` checks these bytes. disk45 before 1.0.6 treated these images as read-only with another, wrong layout; it never wrote files to them.

**CMD images** follow [D2M-DNP.TXT](https://ist.uwaterloo.ca/~schepers/formats/D2M-DNP.TXT). A D1M/D2M/D4M has a system partition on its reserved last physical track (the DevBlock at its sector 5, the partition directory in sectors 8-11: up to 31 native or emulated 1541/1571/1581 partitions, offsets and sizes in 512-byte blocks); disk45 works on the first **native** partition by default and `info` lists them all; `disk.d2m:N` (the number) or `disk.d2m:NAME` opens another one, with every command and the FUSE mount. A native partition is opened in place; an emulated 1541/1571/1581 partition as the D64/D71/D81 it holds, written back into the image after a change. A native partition has 256-sector tracks counted from 1: 1/0 the boot block, 1/1 the header (name, ID, `1H`, the directory link), 1/2-1/33 the BAM (from offset `$20` of 1/2, 32 bytes per track, bit 7 = sector 0, 1 = free; byte 8 = the last track), the directory from 1/34. `create` makes a D1M/D2M/D4M with one native partition filling the disk (DevBlock `CMD FD SERIES`) or a DNP; `test_disk45.sh` checks these bytes. Native subdirectories (type `DIR`, 6) are entered like CBM ones (`GAMES/ARCADE/PONG`); `mkdir` on a native partition makes one as the FD-2000 does: the entry points to a header block (the link to its directory, `H`, the name, the partition's ID, `1H`; `$20` the block itself, `$22` the parent's header, `$24`-`$26` the entry's sector and the offset of its type byte), followed by one directory block, and the entry's size counts the header and directory blocks (updated when the directory grows or shrinks). Error bytes after the sectors are kept.

### GCR Formats

| Extension | Format | R/W | Notes |
|-----------|--------|-----|-------|
| `.g64` | GCR-1541 | R/W | Decoded to D64 sectors; written back as GCR. |
| `.g71` | GCR-1571 | R/W | The same for the 1571 (168 track entries, side 2 = tracks 36-70). |
| `.nib`, `.nbz` | nibtools read | R | Decoded to D64 sectors; `.nbz` is the `.nib` compressed with LZ77 (Geelnard's lz.c). |
| `1!name` | Zipcode | R | 4-file RLE pack; give the `1!` file, `2!`-`4!` are found automatically. |

**Decoding** reads a track as a bit stream ([G64.TXT](https://ist.uwaterloo.ca/~schepers/formats/G64.TXT)): a sync is 10 or more 1 bits and what follows need not be byte-aligned, a G64 track wraps around (a sector may cross its end), and a sector counts only when its header ($08, checksum, sector, track, ID) and data block ($07, 256 bytes, checksum) checksums are right. A NIB holds one 8 KB read per listed half track after a 256-byte header (`MNIB-1541-RAW`, then half-track/density pairs from $10); a headerless file of 84 reads is accepted too. Half tracks and tracks past 35 (G64) are not decoded but are kept.

**Writing a G64/G71** (any change, `create`, `convert` to `.g64`/`.g71`): a track whose sectors are unchanged since loading keeps its original GCR (copy protection, extra syncs, odd gaps, its speed zone or speed block); a changed or new track is encoded as a standard 1541 track: sectors 0..n-1, 5-byte syncs, the header with the format ID found on the disk (or the BAM's disk ID), a 9-byte header gap, the data block, gaps spread evenly to MNIB's track lengths (7692/7142/6666/6250 bytes for speed zones 3-0), every track slot 7928 bytes padded with $FF. A G64 disk45 writes from a D64 is byte for byte what `src/test/mkgcr.py`, an independent encoder, writes; `test_disk45.sh` also checks that a byte in an untouched track survives adding a file.

NIB, NBZ, Zipcode, TAP and CVT are read-only: `create` refuses them ("disk45 cannot create .tap images"), `convert` to one is refused before any file is copied (#737), and changes are refused (convert a NIB or Zipcode image to `.d64` or `.g64`).

### Tape Formats

| Extension | Format | R/W | Notes |
|-----------|--------|-----|-------|
| `.tap` | TAP | R | Raw tape pulses in the KERNAL's tape format: C64, VIC-20 and C16 / Plus 4 tapes; versions 0, 1 and 2 (half-waves). |
| `.t64` | T64 | R/W | Tape container. |

**TAP decoding.** A tape holds each block twice: a pilot tone of short pulses, a countdown (`$89`…`$81`, then `$09`…`$01` for the second copy), the bytes (each a long+medium marker, 8 bits least significant first, each bit a short and a medium pulse, and an odd parity bit), and a checksum (the EOR of the bytes). disk45 reads it as the KERNAL does:

- **Timing:** the pulses' boundaries (short, medium, long) are calibrated from each pilot tone, so NTSC machines and tapes running fast or slow read too. The ratios between the pulses come from the platform in the TAP header: 1 : 1.4 : 1.8 for the C64 and VIC-20, 1 : 2 : 4 for the C16 / Plus 4 (whose TAPs, version 2, store half-waves). `--tap-timing=c64|vic20|c16` (anywhere on the command line; `plus4` is `c16`) uses another machine's ratios.
- **Checks:** each byte's parity, each block's checksum, the countdown. A block bad in its first copy is read from its second (the file is *repaired*); bad in both, the file is *damaged*: `list` shows it as not closed (`*PRG`), `info` says why, and `extract` refuses it rather than write wrong data.
- **Files:** a program (header types 1 and 3) is its header and one data block, extracted as a PRG with its load address; a SEQ file (type 4) is its header and its type-2 blocks of 191 bytes, the last one's `$00` padding dropped. An end-of-tape block (type 5) is skipped.
- **Names:** a tape file is found by its name exactly as `list` shows it (`extract x.tap hello h.prg`): unlike the disk formats, the lookup does not fold case.

`src/test/make_tap.py` writes TAPs in this format (C64, VIC-20, C16; a speed factor, jitter, a damaged copy of a block) for `test_disk45.sh`.

### Archives & Containers

| Extension | Format | R/W | Notes |
|-----------|--------|-----|-------|
| `.ark` | Arkive | R/W | Uncompressed archive. |
| `.arc` / `.sda` | ARC | R/W | Reads stored/RLE/Huffman/LZW members. |
| `.lnx` | Lynx | R/W | Block-aligned archive. |
| `.cvt` | GEOS Convert | R | One GEOS file: `info`, `list` (the file, or a VLIR file's records `RECORD_n`), `extract`; `add`/`convert` put it on a disk image. |
| `.p00` | PC64 | R/W | Single-file container; also `.s00`/`.u00`/`.r00` and `.p01`-`.p99` etc. |

### Compression

| Extension | Description |
|-----------|-------------|
| `.gz` | Transparent gzip on any format (e.g. `.d81.gz`). |
| `card.img:/path` | A disk image file on a MEGA65 SD card image (see [MEGA65 SD Card Images](#mega65-sd-card-images)), e.g. `disk45 list card.img:/GAMES/X.D81`; a change writes the file back to the card (contiguously). |
| `.zip` | A disk image inside a zip: `game.d81.zip` (the member `game.d81`; `create` makes the zip), `game.zip` (its one disk image), or `archive.zip:member.d64` to name a member (case-insensitive). The member is read and written through a temporary file; a change replaces that member, deflated, and keeps the other members' data as it is. Stored and deflated members are read; ZIP64 and encrypted archives are not. |

## Filename Handling

- CBM names are matched case-insensitively and stored upper-case, at most 16 characters.
- `rename`, `splat`/`unsplat`, `chain`, `mkdir`/`rmdir`, `dir-shrink`/`dir-ensure` and the `rel-*` commands also accept `@"NAME"` (explicit ASCII, same as plain) and `p"NAME"` (raw PETSCII, no case conversion).
- Wildcards (`*`, `?`) are accepted by `list`, `extract-all`, `copy` and `catalog search`.

### PETSCII Content (-p)

| Direction | Conversion |
|-----------|------------|
| ASCII→PETSCII (`add -p`, `-a2p`) | `a-z`→`$41-$5A`, `A-Z`→`$C1-$DA` (BASIC's `ASC("A")` is 193), LF→CR, CR dropped; everything else unchanged: the MEGA65's ASCII fonts (`FONT A`/`B`) show `\ ^ _ { \| } ~` at their ASCII codes, and cc45 encodes them the same |
| PETSCII→ASCII (`extract -p`, `extract-all -p`, `-p2a`) | `$41-$5A`→`a-z`, `$61-$7A` and `$C1-$DA`→`A-Z` (both forms of the capitals), CR→LF; everything else unchanged (`$00` too) |

## Docker Usage

The repository `Dockerfile` builds an image containing all tools (with FUSE and SQLite):

```bash
docker build -t cc45 .
docker run --rm -v $(pwd):/work cc45 disk45 list /work/game.d81
docker run --rm -v $(pwd):/work -v catalog:/catalog cc45 \
  disk45 catalog build /work --db /catalog/disk45.db
```

## Library API

The image classes live in `lib45-tools.a` (headers in `include/`):

```cpp
#include "DiskImage.hpp"

auto img = DiskImage::create(DiskFormat::D81);   // D64, D71, D81, D65
img->format("MY DISK", "MD");
img->addFile("GAME", CbmFileType::PRG, data);
img->saveToFile("game.d81.gz");

auto disk = DiskImage::load("game.d81.gz");      // any format, by extension
auto files = disk->listFiles();
auto prg = disk->readFile("GAME");
```

`DiskImage::createFromExtension(path)` returns an empty image of the class matching an extension.

| Class | Header | Formats |
|-------|--------|---------|
| `D64Image` | `D64Image.hpp` | D64 |
| `D71Image` | `D71Image.hpp` | D71 |
| `D81Image` | `D81Image.hpp` | D81 |
| `D65Image` | `D65Image.hpp` | D65 |
| `D80Image`, `D82Image` | `D80Image.hpp` | D80, D82 |
| `D90Image` | `D90Image.hpp` | D90, D60 |
| `CmdImage` | `CmdImage.hpp` | D1M, D2M, D4M, DNP |
| `G64Image`, `G71Image` | `G64Image.hpp` (`GcrTracks.hpp`, `Gcr.hpp`) | G64, G71 |
| `X64Image` | `X64Image.hpp` | X64 |
| `NibImage` | `NibImage.hpp` | NIB, NBZ |
| `TapImage` | `TapImage.hpp` | TAP |
| `T64Image` | `T64Image.hpp` | T64 |
| `ArkImage` | `ArkImage.hpp` | ARK |
| `ArcImage` | `ArcImage.hpp` | ARC, SDA |
| `LnxImage` | `LnxImage.hpp` | LNX |
| `GeosCvtImage` | `GeosCvtImage.hpp` | CVT |
| `SdCardImage` | `SdCardImage.hpp` | MEGA65 SD card (MBR, FAT32, system partition; `disk45 sd`) |
| `P00Image` | `P00Image.hpp` | P00/S00/U00/R00 |
| `ZipcodeImage` | `ZipcodeImage.hpp` | Zipcode 4-pack |
| `ZipArchive` | `ZipArchive.hpp` | `.zip` members (read, replaced deflated) |

## Command Summary

| Command | Aliases | Description |
|---------|---------|-------------|
| `create` | — | Create image (`-n`, `-i`, `-t`) |
| `list` | `ls`, `dir` | List directory (wildcards, subdirs) |
| `info` | — | Show disk/tape/GEOS metadata |
| `add` | `write` | Add file (`-t prg\|seq\|usr`, `-p` for SEQ, placement `-s`, `-b`, `-e`, `--track`) |
| `extract` | `read` | Extract file (`-p`) |
| `extract-all` | `extractall` | Extract all files to a directory (`-p`) |
| `copy` | `cp` | Copy files between existing images |
| `convert` | — | Convert between formats |
| `remove` | `delete`, `rm` | Delete file |
| `rename` | `mv` | Rename file or directory |
| `lock` / `unlock` | — | Set/clear locked flag |
| `splat` / `unsplat` | — | Mark file unclosed/closed |
| `label` | — | Change disk name/ID |
| `validate` | `check` | Check BAM consistency |
| `bam` | `map` | Visual sector map |
| `dump` | `hex` | Hex dump sector(s) |
| `bread` / `bwrite` | — | Read/write raw sector |
| `bpeek` / `bpoke` | — | Read/write byte(s) in a sector |
| `bfill` | — | Fill sector |
| `chain` | — | Show file sector chain |
| `rel-create` / `rel-read` / `rel-write` / `rel-list` | — | REL files (sector-based images) |
| `mkdir` / `rmdir` | — | Create/remove subdirectory |
| `repair` | — | Rebuild the BAM from the file chains (`--dry`) |
| `diff` | `compare` | Compare two images' files or sectors |
| `basic` | — | List a BASIC V2 / V7 / 65 program |
| `edit` | — | Full-screen sector hex editor |
| `shell` | — | Interactive commands on an attached image |
| `tree` | — | Directory tree |
| `dir-shrink` | — | Reclaim empty directory sectors |
| `dir-ensure` | — | Ensure min free directory slots |
| `mount` | — | FUSE mount (when built with libfuse3) |
| `sd` | — | MEGA65 SD card images: `create`, `info`, `list`, `add`, `extract`, `rm`, `mkdir`, `mv`, `check`, `config` |
| `catalog` | — | Collection index (when built with SQLite): `build`/`update`, `search`, `list`, `duplicates`, `stats`, `prune` |
| `batch` | `--batch` | Run commands from a file |
| `-a2p` | `--ascii-to-petscii` | ASCII→PETSCII filter |
| `-p2a` | `--petscii-to-ascii` | PETSCII→ASCII filter |
| `--version` | `-V`, `-v` | Print version, anywhere among the arguments (`-v` only as the only argument; with a command it is the log level) |
| `--help` | `-h`, `-?` | The usage summary, anywhere among the arguments (exit status 0) |
| `--tap-timing=c64\|vic20\|c16` | | Anywhere among the arguments: the pulse ratios TAP images are decoded with (default: the TAP header's platform) |
| `-v` … `-vvvv`, `-v0` | | Anywhere else among the arguments: log on stderr as `[disk45:LEVEL] …` (the toolchain's format, `include/Logger.hpp`); cumulative, at most `-vvvv`; `-v0` off: the images opened and written with their name and free sectors (`-v`), the partition, zip or SD card member opened (`-vv`) |

## See Also

- `cc45(1)` — C compiler
- `ca45(1)` — Assembler
- `ln45(1)` — Linker
- `objdump45(1)` — Disassembler

## References

- [Peter Schepers' File Format Specifications](https://ist.uwaterloo.ca/~schepers/formats.html) — the reference for the CBM disk layouts disk45 writes: [D64](https://ist.uwaterloo.ca/~schepers/formats/D64.TXT), [D71](https://ist.uwaterloo.ca/~schepers/formats/D71.TXT), [D81](https://ist.uwaterloo.ca/~schepers/formats/D81.TXT) (also the 1581 super side sector), [D80/D82](https://ist.uwaterloo.ca/~schepers/formats/D80-D82.TXT) (header → BAM 38/0, 38/3, 38/6, 38/9 → directory 39/1; `test_disk45.sh` checks these bytes), [REL files](https://ist.uwaterloo.ca/~schepers/formats/REL.TXT), [G64](https://ist.uwaterloo.ca/~schepers/formats/G64.TXT), [D2M-DNP](https://ist.uwaterloo.ca/~schepers/formats/D2M-DNP.TXT), [T64](https://ist.uwaterloo.ca/~schepers/formats/T64.TXT), [X64](https://ist.uwaterloo.ca/~schepers/formats/X64.TXT)
- MEGA65 SD card layout: mega65-core's `docs/sdcard-and-floppy-drive.md` and `docs/MEGA65_System_Partition.md` (the system partition; the configuration sector has since moved to card sector 1, see `src/hyppo/syspart.asm`), `src/utilities/onboard.c`, and [mega65-fdisk](https://github.com/MEGA65/mega65-fdisk); xemu's `targets/mega65/sdcontent.c`
- [VICE c1541 Manual](https://vice-emu.sourceforge.io/vice_14.html)
- [DirMaster](https://style64.org/dirmaster)
- [cc1541](https://manpages.ubuntu.com/manpages/noble/man1/cc1541.1.html)
