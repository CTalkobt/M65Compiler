# objdump45 — Object File Inspector and Disassembler

`objdump45` displays information from `.o45` relocatable object files, `.prg` executables and raw binaries: file headers, section layouts, symbol tables, relocation entries, hex dumps and 45GS02 disassembly with symbol labels. It also dumps the BASIC lines of a PRG and compares two binaries. Its options follow GNU `objdump`.

Supported inputs:
- **`.o45`** — relocatable objects (`ca45 -c`, `cc45 -c`): header, sections, symbols, relocations, contents, disassembly.
- **`.prg`** — 2-byte load address + image: header summary, hex dump, disassembly (BASIC `SYS` stub recognised, `ln45 -M` map used for symbols), BASIC listing.
- **raw binaries** — `.bin` extension or any file with `-b`: header summary, hex dump, disassembly.
- **`.ovd`, `.ov1`** — ln45's code overlay files, the description and the code (see [ln45 Code Overlays](ln45.md#code-overlays)); either one, with the other next to it: one section per overlay at the address it runs at (VMA) and where it is kept in far memory (LMA); `-f`, `-h`, `-t`, `-s` and `-d` (with the overlays' symbols as labels).
- **`.lib`** — ar45 archives, each member, in `--html`, `--tree` and `--json` only (see [Format Detection](#format-detection)).

The disassembly shows the 45GS02's 32-bit instructions as such: `NEG NEG` ($42 $42) before an instruction with a Q form is `ldq`, `stq`, `adcq`, `sbcq`, `andq`, `orq`, `eorq`, `cmpq`, `bitq`, `aslq`, `lsrq`, `rolq`, `rorq`, `asrq`, `inq` or `deq` (the MEGA65 Book's names), in the modes the book lists for it; `NEG NEG` before the instruction in another mode (`lda $1234,x`) stays `neg`, `neg` and the instruction.

## Usage

```bash
objdump45 [options] <file> [...]
```

At least one display option (`-f`, `-h`, `-t`, `-r`, `-s`, `-d`, `-g`, `-a`, `-bas`, `--ir`, `--html`, `--tree` or `--json`) is required, or `-D` with two files (`objdump45 -D a.prg b.prg`). `--source`, `--cycles`, `--vice` and `--compare` are display options too (the first three imply `-d`).

## Options

| Flag | Description |
|------|-------------|
| `-f` | File header (format, CPU, mode flags, options; for PRG/binaries the base address and size) |
| `-h` | Section headers (name, size, VMA, type, relocation count); for a sectioned object also its link sections (segment, offset, size, alignment, name) |
| `-t` | Symbol table (imports and exports, with function attributes) |
| `-r` | Relocation entries per section |
| `-s` | Full contents of all sections (hex dump) |
| `-d` | Disassemble (an object's TEXT and DATA sections; the code of a PRG/binary) |
| `-g` | An object's debug information: its source files and line table, the struct / union layouts and the variables (kind, scope, name, type, location; lib45.md 1.12) |
| `-a` | All of `-f -h -t -r -s -d -g` |
| `-b ADDR` | Base address for raw binaries (default `$0000`); overrides the load address of a `.prg`. `$C000` and `0xC000` are hex; a plain number is decimal (`2048`), and a leading `0` makes it octal; anything else is an error (`objdump45: -b: 'zz' is not an address ...`, exit status 1) |
| `-m FILE` | Load symbols and source lines from an `ln45 -M` map file for PRG/binary disassembly. For `foo.prg`, `foo.map` is used automatically when it exists, else `foo.dbg` (ln45 `-g`: function names and source lines). With code overlays, a call into an overlay is labelled with the function's name at its stub; the overlays' own symbols are in the `.ovd` file |
| `-S FILE` | Name ROM routines and I/O registers from a symbol file (again for more; see [Symbol files](#symbol-files)): `jsr CHROUT ; $ffd2`. `-S c64` and `-S mega65` are the shipped sets, the CPU's by default; `-S none` uses none |
| `--source` | A PRG or binary as ca45 source that assembles back to its bytes (see [Assemblable source](#assemblable-source)); `--entry ADDR` (again for more) code a pointer reaches, `--data A-B` a range that is data |
| `--cycles[=MHZ]` | `-d` with each instruction's cycle count (see [Cycle counts](#cycle-counts)): the 45GS02's at `40` MHz (the default), `3.5`, `2` or `1`; the 65CE02's or the 6502's with `--cpu` |
| `--vice` | `-d` as VICE's monitor shows it: `.C:0801  A9 00       LDA #$00` (see [VICE format](#vice-format)) |
| `--html FILE` | (`--html=FILE` too) One self-contained page (no other files) that shows everything there is in the files, to browse in any browser (`-` writes it to the standard output); see [HTML view](#html-view) |
| `--tree` | The same as a tree in the terminal: arrow keys to move, open and close; not on a terminal, the whole tree as indented text; see [Tree view](#tree-view) |
| `--json` | The files as one JSON document (what `--html` and `--tree` show); see [JSON model](#json-model) |
| `--ir` | An object's IR record (link-time code generation): its header and its IR, as [`nm45 --ir`](nm45.md) prints it |
| `--compare A B` | What changed from A to B: sizes, symbols, function attributes, relocations, each function's instructions; as text, or in `--html` / `--tree` / `--json`; see [Comparing two files](#comparing-two-files) |
| `--cpu=CPU` | The CPU to decode for (`--cpu CPU` too): `45gs02` (the default; `4510`), `65ce02`, `6502` or `6510` (see [CPU modes](#cpu-modes)). Without it a `.prg` loading at `$0801` (a C64 program) is decoded as `6510`, with a note |
| `-bas` | List the BASIC program of a `.prg` (line numbers, detokenised text) |
| `-x` | With `-bas`: also show each line's bytes in hex |
| `-D` | Compare two files of a kind — two objects, two PRGs or two binaries — by symbol, with the relocations; exit status 0 identical, 1 different, 2 an error ([Binary diff](#binary-diff--d)) |
| `-v` … `-vvvv`, `-v0` | Log on stderr as `[objdump45:LEVEL] …` (the toolchain's format, `include/Logger.hpp`); cumulative, at most `-vvvv`; `-v0` off: each file's format (object, PRG, raw binary, overlay file) and the map or debug file the disassembly takes symbols from (`-v`); why a file is not an object (`-vv`) |
| `-V` / `--version` | Display version and exit |
| `-?` / `--help` | Display help |

Single-letter flags can be combined: `-fdh` is `-f -d -h`, `-rt` is `-r -t`.

## Output Sections

### File Header (`-f`)

```
amain.o45:     file format o45-32
architecture: 45GS02, flags $8800 (SIZE32, CPUEXT)
  option: OS
  option: ASM "ca45"
```

Options are named `FNAME`, `OS`, `ASM`, `AUTHOR`, `CREATED`, `LINEINFO` (`$11`), `DEBUG_SYMBOLS` (`$12`), `DEBUG_TYPES` (`$17`), `DEBUG_VARS` (`$18`); others (e.g. `$10` sub-segment) show as `USER`. For a PRG:

```
program.prg:     file format prg
base address: $2001, size: 10590 bytes
```

### Section Headers (`-h`)

```
amain.o45:
Sections:
Idx Name     Size       VMA        Type       Relocs
  0 TEXT     00000007   00000000   CODE       3
  1 DATA     00000003   00000000   DATA       0
```

BSS and ZP sections appear with type `NOBITS`; empty sections are omitted.

An object compiled with `-ffunction-sections` (ca45 `.function_sections`, `.split`) also lists its link sections, the units [ln45](ln45.md#1-library-resolution) keeps or drops:

```
$ cc45 -O2 -ffunction-sections -c util.c -o util.o45
$ objdump45 -h util.o45
util.o45:
Sections:
Idx Name     Size       VMA        Type       Relocs
  0 TEXT     0000003A   00000000   CODE       0
  1 BSS      0000000C   00000000   NOBITS     0
Link sections (6; the rest of each segment is kept with any of them):
Idx Seg   Offset     Size       Align Name
  0 TEXT  00000000   0000000F   1     _twice
  1 TEXT  0000000F   0000001C   1     _thrice
  2 TEXT  0000002B   0000000F   1     _unused_helper
  3 BSS   00000000   00000004   1     _twice__ar
  4 BSS   00000004   00000004   1     _thrice__ar
  5 BSS   00000008   00000004   1     _unused_helper__ar
```

`Seg` is the segment the section is in, `Offset` and `Size` its bytes there (hex), `Align` its alignment, `Name` the symbol it is named by (a function; `_f__ar` its static storage), then `[keep]` for a section ln45 always keeps and `[linkif name]` for one kept only when a strong definition of `name` is linked (ca45 `.linkif`, #1264). Bytes no section covers (the object's residual) are kept whenever anything of the object is.

### Symbol Table (`-t`)

```
SYMBOL TABLE (math.o45):
         U __bp_rom
         U __bp_prog
00000101 W __sp_base
...
00000000 T _add  [zp_call leaf static_alloc uses:- clobbers:- releases:- regs:AXY flags:CNZV]
00000000 B _add__ar
00000000 B _add__param_a
```

Imports, then exports in file order. Letters as in [nm45](nm45.md): `U`, `T`, `D`, `B`, `Z`, `A`, `W` (weak); functions with an attribute record show it in brackets (as `nm45 -f`: the convention, the `leaf`, `reentrant`, `static_alloc`, `zeroalloc`, `isr`, `ret_carry` (`__carry`) and `ret_regs` (`__regs`) flags, the base-page bytes used, clobbered and released as hex address ranges, the registers and flags clobbered).

### Relocation Entries (`-r`)

```
RELOCATION RECORDS FOR [TEXT] (amain.o45):
OFFSET     TYPE         SEGMENT  SYMBOL
00000001   R_LOWX       DATA      extra=$00
00000003   R_HIGH       DATA      extra=$00
00000005   R_WORD       EXTERN   print
```

### Section Contents (`-s`)

```
Contents of section TEXT:
 0000 a900a200 4c0000                      ....L..

Contents of section DATA:
 0000 484900                               HI.
```

### Disassembly (`-d`)

All 45GS02 addressing modes are decoded (including `($nn,SP),Y`, `[zp],Z`, 16-bit branches, `PHW #imm16`). Export symbols become labels, branch targets inside the section are resolved, and `; file:line` comments come from the object's line info (or the map's Source Lines), followed by the line's text when the source file can be read from where objdump45 runs. Addresses a [symbol file](#symbol-files) names are shown by name (by default the MEGA65 set: `jsr CHROUT ; $ffd2`; `-S none` leaves the numbers).

```
Disassembly of section TEXT (autil.o45):

00000000 <print>:
    0000:	85 fb       	sta	$fb
    0002:	86 fc       	stx	$fc
    0004:	a0 00       	ldy	#$00
    0006:	b1 fb       	lda	($fb),y
    0008:	f0 06       	beq	$0010
    000a:	20 d2 ff    	jsr	CHROUT	; $ffd2
    000d:	c8          	iny
    000e:	d0 f6       	bne	$0006
    0010:	60          	rts
```

In an object, a section's labels are its own exports (not the other sections' or absolute symbols), and an operand is named from its relocation, not from its bytes: an import (`; <__divu16>`, with the addend: `; <_x+2>`), or the export of the target segment at or before the address (`; <_pl+18>`; a static has no symbol of its own, so it shows as the export before it plus an offset, or `BSS+$4` with none before it); a byte of an address is `; <_pl> lo` / `; <_pl> hi`. Operands without a relocation (base-page bytes, I/O addresses) are not named.

```
    0016:	20 00 00    	jsr	$0000	; <__modu16>
    0019:	8d 00 00    	sta	$0000	; <_a>
    0020:	a9 00       	lda	#$00	; <_pl> lo
```

#### CPU modes

The 45GS02 uses the opcodes that are undocumented on the 6510 for its own instructions. A C64 program's `LAX $10` (`$A7 $10`) would be decoded as `smb2 $10`. `--cpu` selects the instruction set:

| CPU | Decodes |
|-----|---------|
| `45gs02` | The 45GS02 (the default): all 256 opcodes; `NEG NEG` before an instruction with a Q form is that form (`ldq`); `$5C` is `map`, `$EA` is `eom` |
| `65ce02` | As the 45GS02 without the quad (`$42 $42`) prefix: `$5C` is `aug` (four bytes), `$EA` is `nop` |
| `6502` | The 151 documented NMOS opcodes (those `ca45 --cpu 6502` accepts); any other byte is `.byte` |
| `6510` | The documented opcodes and the 105 undocumented ones, each marked `; undocumented`: `slo`, `rla`, `sre`, `rra`, `dcp`, `isc` (7 modes each), `sax`, `lax`, `anc`, `alr`, `arr`, `sbx`, `sbc #` (`$EB`), `ane`, `lxa`, `sha`, `shx`, `shy`, `tas`, `las`, `jam`, and the `nop`s with an operand |

With `--source`, `6510` code starts with `.cpu 6510x`, and the undocumented instructions ca45 assembles under it (`lax`, `sax`, `slo` … `isc`, `anc #` at `$0B`, `alr`, `arr`, `sbx`, the `nop`s at `$80`, `$04`, `$14`, `$0C`, `$1C`) are written by name; the others stay `.byte` with the instruction in a comment. `ca45` assembles the result back to the same bytes (see ca45's *The undocumented instructions*).

A `.prg` that loads at `$0801` is decoded as `6510` code when `--cpu` (and `-b`) are not given. The disassembly says so: `; loaded at $0801: decoded as 6510 (C64) code; --cpu=45gs02 for MEGA65 code`.

```
$ objdump45 -d c64.prg
Disassembly of section PRG (c64.prg):
; loaded at $0801: decoded as 6510 (C64) code; --cpu=45gs02 for MEGA65 code
    0801:	a7 10       	lax	$10	; undocumented
    0803:	60          	rts
```

#### Symbol files

An operand that names an address a symbol file names is shown by that name, the address after it (`jsr CHROUT ; $ffd2`, `sta VIC_SPR0COL,x ; $d027`, `jmp (CINV) ; $0314`; not an immediate), and a disassembled address with a name is labelled with it. The program's own symbols (an object's, a map's or a debug file's) come first.

| `-S` | Symbols |
|------|---------|
| `c64` | `lib/symbols/c64.sym` (603): the KERNAL jump table under the names of Commodore's *Programmer's Reference Guide* (`CHROUT`, `CHKOUT` ...), the BASIC V2 and KERNAL routines a `JSR` or `JMP` in Commodore's ROM source reaches (its names, upper case; a routine a jump table entry reaches as `KRN_CINT`, BASIC's own `STOP` and `RESTOR` as `BAS_`), the RAM vectors `$0300`-`$0333` (`CINV` ...), the hardware vectors, the 6510's port (`D6510`, `R6510`) and the I/O registers: VIC-II (`VIC_BORDERCOL`, `VIC_SPR0X` ...), SID (`SID_V1FREQLO` ...), CIA 1 and 2 (`CIA1_PRA` ...), `COLORRAM`. The default for `--cpu=6502`/`6510` and a `$0801` PRG |
| `mega65` | `lib/symbols/mega65.sym` (469): the KERNAL jump table (the C65 KERNAL keeps the C64's: `CHROUT` ...) and the I/O registers as `<mega65.h>` names them, its struct overlays' fields (`VIC4_BORDER`, `SID1_VOICE0_FREQ_LO`, `DMA_ADDR_LSB_TRIG`, `CIA1_PRA`, `HYPER_TRAP0`, array elements numbered) and its register `#define`s (`ASCII_KEY_QUEUE`). The default for the 45GS02 and 65CE02 |
| a file | Lines of `$addr NAME [comment]` (also `0xaddr`, or plain hex), VICE's `al C:addr .name`, or `NAME = $addr`; `#` and `;` start comment lines. A line that is none of them is an error |

Several `-S` add up (a later name for an address wins). The shipped sets are in `lib/symbols` (installed in `lib/cc45/symbols`), made by `tools/symbols/gen_symbols.py`: the C64's from Commodore's source (github.com/mist64/c64rom), converted with asmCvt45 and assembled with `ca45 --cpu 6502`, written only when the bytes are the ROMs' (901226-01, 901227-03); the MEGA65's from `<mega65.h>`. BASIC 65's entry points are not in the MEGA65 set (no documented list).

#### Assemblable source

`objdump45 --source prog.prg > prog.s45` writes the PRG (or a binary, `-b ADDR`) as ca45 source; `ca45 prog.s45 -o same.prg` gives back its bytes (at any `-O`: the code is between `.noopt_start` and `.noopt_end`).

- **Code** is what the entry points reach: a BASIC stub's `SYS` target (else the start), and `--entry ADDR`, following branches, jumps and calls to the end of each path (`rts`, `rti`, `jmp`, `bra`, `brk`). Everything else, and `--data A-B` ranges, is `.byte` (8 a line), the BASIC stub too: code reached only through a pointer needs its `--entry`.
- **Labels** at the targets inside the file: the program's names (an object's, the map's `foo.map`, `-m`, or the debug file's), a symbol file's (`-S`), else `L_xxxx`; an operand into the middle of an instruction (self-modifying code) is `L_xxxx+n`. Names outside the file are equates before the code (`CHROUT = $FFD2`).
- **Exact bytes**: an absolute operand below `$100` is `lda.abs $0012` (ca45 would pick the base-page form); the 45GS02's NEG NEG before an instruction with a Q form is that instruction (`ldq $12`, ca45's names `cmpq`, `oraq`; not BITQ, ASRQ, which ca45 has not); written as `.byte` with the instruction in a comment: a 16-bit branch whose target an 8-bit one reaches (ca45 would shorten it), the 6510's undocumented opcodes (`; lax $10 (undocumented)`), the 65CE02's `aug`; the 65CE02's `nop` is `eom` (its byte, `$EA`). 6502/6510 code is under `.cpu 6502`.
- Not for objects (link them first) or overlay files.

Tested by `test_objdump45.sh`: every opcode of each CPU (and the 45GS02's after NEG NEG), random operands, each an entry, assembled back with `CA45_OPTIMIZE=0`; programs cc45 made, in both conventions; a C64 program with a BASIC stub, `--data` and `--entry`.

```
$ objdump45 --source c64.prg
; c64.prg as ca45 source (objdump45 --source, 6510): ca45 <this> -o <out>.prg assembles it back
        .cpu 6502
CHROUT = $FFD2
        * = $0801
        .noopt_start
        .byte $0b, $08, $0a, $00, $9e, $32, $30, $36
        .byte $31, $00, $00, $00
L_080D:
        ldx #$00
L_080F:
        lda L_081D,x            ; $081d
        beq L_081A              ; $081a
        jsr CHROUT              ; $ffd2
        inx
        bne L_080F              ; $080f
L_081A:
        .byte $a7, $10          ; lax $10 (undocumented)
        rts
L_081D:
        .byte $48, $49, $00
        .noopt_end
```

#### Cycle counts

`--cycles` adds a column with each instruction's cycles, in the units of the CPU's clock:

```
$ objdump45 --cycles -b '$2000' code.bin
; cycles: the 45GS02 at 40 MHz; n/m: a branch not taken / taken; *: one more when a page is crossed
    2005:	bd 34 12    	5	lda	$1234,x
    200b:	f0 f3       	2/4	beq	$2000
    2012:	42 42 a5 10	10	ldq	$10
    2016:	ea b2 10    	13	lda	[$10],z
```

| CPU / speed | Counts | Page crossing (`*`) | Taken branch |
|---|---|---|---|
| 45GS02, 40 MHz (`--cycles`, `--cycles=40`) | measured on a MEGA65 by LGB's [MEGAcyc](https://github.com/lgblgblgb/megacyc) (as xemu uses them), the prefixed instructions (`ldq`, `[$nn],z`) with their prefix bytes | none | 8-bit +2, 16-bit and `bbr`/`bbs` +1 |
| 45GS02, 3.5 MHz (`--cycles=3.5`); `--cpu 65ce02` | the 65CE02's | none | +1 |
| 45GS02, 1 or 2 MHz (`--cycles=1`, `=2`) | a 6502 instruction the 6502's (the dead cycles are put back), the 45GS02's own the 65CE02's, at least 2 | reads (`lda $nnnn,x`, `($nn),y` ...) | +1 |
| 6502 / 6510 (`--cpu`, a `$0801` PRG) | the NMOS 6502's (the undocumented opcodes too; `JAM` `?`) | reads | +1 |

`BRA` and `BSR` count as taken. The quad and flat-memory instructions have only the 40 MHz measurements, which are shown at every speed. Not counted: the extra cycle of a read-modify-write instruction on `$D019` (its dummy write), DMA, and the badlines and other waits of the slower speeds. The MEGA65 Book's own 40 MHz table has no counts for `$80`-`$FF` and is, where it has them, often a cycle below MEGAcyc's measurements (and has slips, such as `JMP $nnnn` at 3); the measurements are used.

`-d` decodes a NOP (`$EA`) before a `($nn),z` instruction as the flat-memory form it makes, `lda [$nn],z` (also after NEG NEG: `ldq [$nn],z`), one line, with or without `--cycles`.

#### VICE format

`--vice` writes the disassembly as VICE's monitor (`d`) does, to compare the two: `.C:addr`, its byte columns, upper-case mnemonics and operands, `*` before an undocumented opcode; no headers, labels or source lines, and a BASIC stub disassembled like the rest. Addresses stay numbers unless `-S` names a symbol file (as VICE with its labels loaded). With `--cycles` the count follows as `; 4`.

```
$ objdump45 --vice c64.prg
.C:080d  A2 00       LDX #$00
.C:080f  BD 1D 08    LDA $081D,X
.C:0814  20 D2 FF    JSR $FFD2
.C:081a  A7 10       *LAX $10
```

The undocumented opcodes have the names objdump45 uses (groepaz's), which VICE spells differently for some (`ISC`).

Limitations for objects: addresses are object-relative (the not yet relocated operand bytes are shown, usually `$0000` for external references), and the DATA section is disassembled as if it were code. Disassemble the linked PRG with its map for real addresses.

### Debug Information (`-g`)

```c
/* pt.c */
struct pt { int x, y; unsigned flag : 1; };

struct pt origin;

int sum(struct pt *p) {
    int s = p->x + p->y;
    return s;
}
```

```
$ cc45 -O2 -c pt.c -o pt.o45
$ objdump45 -g pt.o45
pt.o45:
Debug information:
  Source files:
    0  pt.c
  Lines (text offset  file:line):
    0000  pt.c:6
    0000  pt.c:7
    0002  pt.c:7
    …
    001c  pt.c:8
    001d  pt.c:8
    001f  pt.c:8
  Types:
    struct pt (6 bytes)
      x                +0        u16
      y                +2        u16
      flag             +4.0.1    u16
  Functions (label  location  length):
    _sum                       seg:text+0       32
  Variables (kind  scope  name  type  location):
    global  -                  origin         struct:pt        seg:bss+0
    local   _sum               s              u16              zp:$30
    param   _sum               p              *struct:pt       zp:$10
```

- **Lines**: the line table (`OPT_LINEINFO`) as recorded, hex text offsets (cc45 writes an entry per instruction of a line, so a line repeats; the first entry for an address is the one the disassembly and ln45 use).
- **Types**: struct and union layouts; a member is `+offset`, a bit-field `+offset.bit.width`; its type descriptor as in lib45.md 1.12 (`u16`, `*struct:pt`, `struct:pt`).
- **Functions**: each function's label, its segment and offset, and its length in bytes.
- **Variables**: kind (`global`, `static`, `local`, `param`), scope (the function's label; `-` for file scope), C name, type and location as the record has them ([lib45.md 1.12](../architecture/lib45.md#112-debug-types-and-variables-opt_debug_types-opt_debug_vars): `seg:bss+0` in the object, `zp:$30` a base-page byte, `imp:`, `abs:`, `frame:n`, `reg:AX`, `none`).

cc45 writes these records whatever its options (`-g` matters only to a one-step build); `ln45 -g` collects them at the program's addresses ([ln45 Debug File](ln45.md#debug-file)). For a PRG `-g` prints nothing.

### HTML view

`objdump45 --html out.html FILE...` writes one page with all the files given: objects, `.lib` archives (each
member), PRGs (their `.map` or `.dbg` for names), raw binaries (`-b`) and overlay files. The other display options
do not matter: it holds everything. On the left a tree: each file, then

- **Header**: format, CPU, mode, the object's options; the segments drawn to scale
- **Segments**, **Link sections** (the per-function sections ln45 keeps or drops), **Overlays**
- **Symbols**: imports, exports (weak ones marked), with each function's convention; how often it is called
- **Functions**: the attribute records: ZP or stack convention, leaf, static allocation, ISR; the registers and
  flags they clobber; parameter and frame sizes; the base-page bytes used, clobbered and released; what they call
- **Relocations**, linked to the instruction holding each
- **Disassembly** per section, its labels below it in the tree: source lines, branches, jumps and calls with their
  target a link (and its name), each label's callers; **Back** (Alt+Left) returns
- **Data**: the bytes, with the labels and the relocated words
- **Call graph**: `jsr`/`jmp`/`bsr` out of each function (in an object a relocated call by its symbol), who calls
  it, the functions on a call cycle (recursion)

The filter box narrows the table shown or marks the matching lines; a column heading sorts. The tree follows the
arrow keys. Light or dark as the system is (the Theme button switches).

```bash
$ objdump45 --html hello.html hello.o45 hello.prg lib/build/c45.lib
```

### Tree view

`objdump45 --tree FILE...` shows the same as a tree on the terminal (it switches to the alternate screen and
back):

| Key | |
|---|---|
| Up / Down, PgUp / PgDn, Home / End (also `k` `j` `g` `G`) | Move |
| Right (`l`) | Open; on an open node, to its first child |
| Left (`h`) | Close; on a closed one, to its parent |
| Space | Open or close |
| Enter | On an instruction marked `->` (a branch, jump or call) or a symbol: go to its target; else open or close |
| Backspace (`b`) | Back to where Enter came from |
| `/` text, `n`, `N` | Find the next line (anywhere in the tree, closed nodes too) holding the text; again; backwards |
| `*`, `c` | Open, close everything below the node |
| `q` | Quit |

The bottom line shows the position and the path to the node. Not on a terminal (`objdump45 --tree x.o45 | less`,
a file) the whole tree is written as indented text. The terminal is driven with standard (ANSI/VT100) sequences;
there is no curses library to install.

The text form, two spaces a level (the object of [Section Headers](#section-headers--h); trailing blanks removed):

```
$ objdump45 --tree util.o45 | cat
util.o45  (object, o45-32, 45GS02)
  Header
    Format: o45-32
    CPU: 45GS02
    Mode: $8800
    Option OS: 1 bytes
    Option ASM: ca45
    Option USER: 133 bytes
    Option LINEINFO: 215 bytes
    Option DEBUG_SYMBOLS: 83 bytes
    Option DEBUG_VARS: 176 bytes
  Segments (2)
    TEXT  code  $0000  58 bytes    0 relocations
    BSS   bss   $0000  12 bytes    0 relocations
  Link sections (6)
    TEXT  $0000  15    align 1   _twice
    TEXT  $000f  28    align 1   _thrice
    …
  Symbols (30)
          U     __bp_rom
          U     __bp_prog
    $0101  ABS   __sp_base [weak]
    …
    $0000  TEXT  _twice
      Convention: zp_call leaf static_alloc  regs:AXY flags:CNZV
      Parameters: 2 bytes, frame 0
      Base page: uses -, clobbers -, releases -
    $0001  BSS   _twice__ar
    …
  Functions (3)
    _thrice                     zp_call leaf static_alloc  regs:AXY flags:CNZV
    _twice                      zp_call leaf static_alloc  regs:AXY flags:CNZV
    _unused_helper              zp_call leaf static_alloc  regs:AXY flags:CNZV
  Relocations (0)
  Checks (0 warnings, 0 notes)
  Disassembly: TEXT  (45gs02, 58 bytes at $0000)
    $0000 <_twice>
      ; util.c:1
        0000:  a5 10           lda   $10
        0002:  18              clc
        0003:  65 10           adc   $10
        …
        000e:  60              rts
    $000f <_thrice>
    …
```

Every node is written open; sizes and offsets in the tree are decimal unless shown with `$`.

### Checks

Each file in `--html`, `--tree` and `--json` has a list of checks: what may be wrong, found in its code and
records.

| Kind | |
|---|---|
| `self-modifying` | A store, `inc`/`dec`, shift or `tsb`/`trb` into the code itself (in an object: into a `TEXT` symbol through a relocation) — a note: often meant (crt0 keeps the caller's stack pointer in an operand) |
| `mid-instruction` | A branch, jump or call into the middle of an instruction: overlapping code, or data decoded as code (objects, overlay files and PRGs with their map only: without one a PRG is decoded to its end, its data too) |
| `undecodable` | Bytes in code that are no instruction (data among the code) — a note |
| `relocation` | A relocation of a type the format does not have |
| `isr-sac` | An `__interrupt` handler calling a function with static allocation: ln45 will reject the program (`#pragma cc45 recurse` before the function gives it a frame) |
| `convention` | A call between the ZP and stack conventions: ln45 bridges it with a thunk — a note |
| `unresolved` | In a library, a member's import that no member defines (names starting `__` and `cc45.` left out: the linker or crt0 defines them) — a note |

The functions' attributes are taken from all the files given, so a call into another object is checked too.

### Comparing two files

`objdump45 --compare A B` writes what changed from A to B: each segment's size, the symbols added, removed and
changed (segment, weak, the function's attribute record), the relocations against each symbol, and for each
function its instructions in A against those in B (a diff that leaves out the addresses: an operand that is the
code's own address shows as `<label>`, a relocated one by its symbol). As text, the comparison is followed by the two files as `--tree` writes them. With `--html FILE` the comparison is the first
entry of the page, before the two files; with `--tree` the first node; with `--json` the first entry
(`kind: comparison`).

```bash
$ objdump45 --compare build-O1/game.o45 build-O2/game.o45
$ objdump45 --html diff.html --compare old.o45 new.o45
```

### Binary diff (-D)

`objdump45 -D A B` compares two files of a kind (#766): two objects, two PRGs or two binaries (a `.prg` and a `.o45`
together are an error). Where `--compare` sets out what changed between two objects as instructions, `-D` is
`cmp` with names: the bytes that differ, by symbol, and the relocations behind them.

- **Two objects**: the TEXT and DATA segments are cut at their exports (each symbol's bytes up to the next one; the
  bytes before the first are `(start of TEXT)`), and each symbol in both is compared offset by offset from its own
  start, so a symbol that moved is compared with itself. The relocations are compared the same way: a relocation
  at the same offset with another type or target (another import, another segment, another `extra`), or one that
  only one file has, is a difference even when the placeholder bytes are equal (an import resolved to another symbol:
  `__sp_base` in one build and `__zp_scratch` in the other).
- **Two PRGs**: the same, by the symbols of their maps: `-m A.map -m B.map` (one `-m`: the map of both), else
  `<prog>.map` next to each, else `<prog>.dbg` (function names). The map's code end (`TEXT $XXXX - $YYYY`) starts the
  data, shown as hex. Without symbols for both, the bytes are compared by address.
- **Two binaries** (or PRGs without symbols): by address (`-b ADDR` the base of both), runs of differences within 16
  bytes of each other as one range, the bytes past the end of the shorter file as `only in a` / `only in b`.

The output is the files, `Files are identical` for identical ones, else the load addresses and segment sizes that
differ, the symbols that moved (same name, another address), those only in a or b and an object's imports only in
one (`-name` only in a, `+name` only in b); then each symbol whose bytes or relocations differ: its address (both,
when it moved), its sizes, each differing relocation, and the instructions that hold a differing byte (or the
relocated operand) of each, side by side, labelled a and b (data: the differing runs in hex, `--` a byte past the
end). A region shows at most 40 lines (`--json` has them all). A summary line ends it:

```
$ objdump45 -D a.prg b.prg
Binary diff of two PRGs: a = a.prg (347 bytes), b = b.prg (391 bytes)
Symbols: a from a.map, b from b.map
PRG: a $2001, 345 bytes; b $2001, 389 bytes

Symbols moved (5):
  _helper__sac                 $2132 -> $2130 (-2)
  _main__sac                   $213b -> $2139 (-2)
  _count                       $2158 -> $2184 (+44)
  ...

Symbols only in b (3):
  _extra__sac                  $2155
  ...

_helper__sac  (PRG a $2132, b $2130, 9 bytes): 2 bytes differ
    a a.prg                                   | b b.prg
    2132  ee 58 21       inc $2158 ; <_count> | 2130  ee 84 21       inc $2184 ; <_count>
    2137  ee 59 21       inc $2159            | 2135  ee 85 21       inc $2185
...
Summary: 4 symbols differ (15 bytes, 0 relocations), 5 moved, 0 only in a, 3 only in b

$ objdump45 -D ra.o45 rb.o45
Binary diff of two objects: a = ra.o45 (114 bytes), b = rb.o45 (114 bytes)

Imports: -_sp_lo +_sp_hi  (- only in a, + only in b)

_f  (TEXT $0000, 4 bytes): 0 bytes differ, 1 relocation
    reloc +$0001: a R_WORD _sp_lo | b R_WORD _sp_hi
    a ra.o45                                  | b rb.o45
    0000  ad 00 00       lda $0000 ; <_sp_lo> | 0000  ad 00 00       lda $0000 ; <_sp_hi>

Summary: 1 symbol differs (0 bytes, 1 relocation), 0 moved, 0 only in a, 0 only in b
```

The exit status is `cmp`'s: 0 when the files are identical (byte for byte), 1 when they differ (also when only
something else differs, such as an object's line information: the summary then says so), 2 for an error (a file
missing or a directory, files of two kinds, not exactly two files, a `-m` map that cannot be opened). `-D` takes
`--json`, `-m`, `-b` and `--cpu`; the other display options are an error with it.

With `--json`, one object: `a`, `b` (the files), `kind` (`object`, `prg`, `binary`), `identical`, a PRG's `load_a` /
`load_b` and `symbols_a` / `symbols_b` (the map or debug file), `segments` (`name`, `base_a`, `size_a`, `base_b`,
`size_b`), `moved` (`name`, `a`, `b`, an object's `segment_a` / `segment_b`), `only_a` / `only_b` (`name`, `addr`, an
object's `segment`), an object's `imports_only_a` / `imports_only_b` (names), `by` (`symbol` or `address`),
`symbols` (by symbol: `name`, `segment`, `a`, `b` its addresses, `size_a`, `size_b`, `bytes_differ`, `ranges` —
`off` from the symbol's start, `len`, `a`, `b` the bytes in hex, `--` past an end —, `relocs` — `off`, `a`, `b`, a
relocation as `R_WORD _printf` or `null` —, and for code `lines_a` / `lines_b`: `a`, `bytes`, `text`), `ranges` (by
address: `segment`, `addr`, `len`, `a`, `b`) and `totals` (`bytes`, `relocs`, `symbols`, `moved`, `only_a`,
`only_b`). Identical files give `identical: true` and the lists empty.

### JSON model

`--json` writes a list, one entry per file: `kind` (`object`, `library`, `prg`, `binary`, `overlays`), `file`, and
by kind `format`, `cpu`, `mode`, `options`, `segments` (`name`, `type`, `base`, `size`, `relocs`), `sections`,
`symbols` (`name`, `value`, `seg` — `U` for an import —, `weak`, `attr`: `conv`, `flags`, `regs`, `cflags`, `zpUses`,
`zpClobbers`, `zpRelease`, `params`, `frame`), `relocs` (`seg`, `offset`, `type`, `symbol` or `target`, `extra`),
`disasm` (sections: `name`, `base`, `size`, `cpu`, `lines`), `data` (`name`, `base`, `hex`, `labels`, `relocNames`); a library's
`members` (each an object entry) and `index` (`name`, `member`); a PRG's `base`, `size`, `stub` (`size`, `line`, `sys`, `hex`) and `map`; an overlay file's
`mapped`, `region`, `loadAddress` and `overlays` (`name`, `size`, `at`); each file's `checks` (`severity`, `kind`, `message`, `a`). A comparison (`--compare`) has `a`, `b`,
`segments` (`name`, `a`, `b`, `delta`), `added`, `removed`, `changed`, `relocs` and `functions` (`name`, `a`, `b`,
`added`, `removed`, `lines`: `+ `, `- ` or two spaces before each instruction) and `unchanged`. A line in `lines` has `t` — `L` a label (`name`), `S` a source line (`file`, `line`, `text`), `I` an
instruction (`b` its bytes, `m`, `o` the operand, `n` the note, `g` the address it branches, jumps or calls to,
`c` the cycles with `--cycles`, `u` undocumented), `B` a byte — and `a`, its address.

## Examples

### Inspect an object

```bash
objdump45 -a main.o45        # everything
objdump45 -rt main.o45       # relocations and symbols
objdump45 -d main.o45        # code
objdump45 -f lib/build/*.o45 # headers of many objects
```

### Disassemble a linked PRG

```bash
ln45 -basic -M program.map -o program.prg main.o45 -l c45.lib
objdump45 -d program.prg            # program.map is found automatically
objdump45 -d -m other.map program.prg
```

```
Disassembly of section PRG (program.prg):

00002001 <BASIC stub>:
    2001:	0b 20 0a 00 9e 38 32 30 35 00 00 00 	; 10 SYS 8205 ($200d)

Disassembly of section code (program.prg):

0000200d <__init>:
    200d:	a9 00       	lda	#$00
    200f:	8d fe 20    	sta	$20fe	; <__bc_mode>

00002012 <__start>:
    2012:	ba          	tsx
    ...
```

With a map, disassembly stops at the end of TEXT (data is not decoded).

### Raw binary

```bash
ln45 -t 0800 -o prog.bin main.o45 utils.o45
objdump45 -d -b '$0800' prog.bin
objdump45 -d -b '$0000' program.prg    # override the PRG load address
```

### BASIC listing

```
$ objdump45 -bas program.prg

BASIC Program: program.prg (1 lines)
─────────────────────────────────
Format: LineNum [TOKENS...]

   10  SYS 8205
```

### Compare two builds

```bash
cc45 -O2 -Wl,-M,a.map a.c -o a.prg
cc45 -O2 -Wl,-M,b.map b.c -o b.prg
objdump45 -D a.prg b.prg          # by symbol (a.map, b.map); see "Binary diff (-D)"
objdump45 -D old.o45 new.o45      # an object's bytes and relocations, symbol by symbol
```

### Compare optimisation levels

```bash
cc45 -O0 -c main.c -o main_o0.o45
cc45 -O2 -c main.c -o main_o2.o45
objdump45 -h main_o0.o45 main_o2.o45          # section sizes
objdump45 -d main_o0.o45 > o0.asm; objdump45 -d main_o2.o45 > o2.asm; diff o0.asm o2.asm
```

## Format Detection

ln45's overlay description (a file that starts and ends with `OVL45`) and a file named `.ov1`–`.ov9` are read as code overlay files (the code needs the `.ovd` next to it; the description without its code files gives the sections and symbols, not `-s`/`-d`). Otherwise `objdump45` tries to read each file as `.o45`. If that fails, a `.prg` extension selects PRG mode, a `.bin` extension or `-b` selects raw-binary mode; otherwise the read error is reported. For PRG/binaries `-h`, `-t`, `-r` and `-g` print nothing. A `.lib` archive is read only by `--html`, `--tree` and `--json` (each member); the other options report it as an unrecognized format (list it with `ar45 t`, extract with `ar45 x`). An overlay kept in attic RAM shows its attic address as LMA (`08000000`); in a description written before #638 (version 2, 24 bits of the far address) only the low 24 bits. `.o65` files (magic `"o65"`) are not accepted as objects (see [nm45](nm45.md#supported-formats)).

## See Also

- [nm45](nm45.md) — Symbol lister for `.o45` object files
- [ln45](ln45.md) — Linker (map files with `-M`)
- [ar45](ar45.md) — Archiver for `.lib` archives
- [ca45](ca45.md) — Assembler (produces `.o45` with `-c`)
- [cc45](cc45.md) — C compiler (produces `.o45` with `-c`)
- [lib45](../architecture/lib45.md) — `.o45` format specification
