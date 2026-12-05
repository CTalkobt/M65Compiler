# asmCvt45 — Assembler Format Converter

`asmCvt45` converts 6502/45GS02 assembly source between assembler syntaxes. Each input format has a parser that builds a common semantic representation (`AsmIR`), and each output format has a writer that prints it.

## Formats

| Name (`-f`/`-t`) | Assembler | Auto-detected extensions | Output extension |
|------------------|-----------|--------------------------|------------------|
| `ca45` | ca45 (this toolchain) | `.s45`, `.s`, `.asm` | `.s45` |
| `ca65` | cc65's ca65 | `.s65`, `.c65` | `.s65` |
| `acme` | ACME | `.a65` | `.a65` |
| `kickassembler` | KickAssembler | `.ka` | `.ka` |
| `merlin64` | Merlin 64 | `.m64`, `.m6502` | `.m64` |
| `oscar` | Oscar (Commodore 6502 assembler) | `.s6502` | `.s6502` |
| `x65` | x65 | `.x65` | `.x65` |
| `bsa` | BSA, the Bit Shift Assembler (6502 / 65C02 / 45GS02) | `.bsa`, `.src` (BSA's BSO mode: the C65 / MEGA65 sources) | `.bsa` (BSA reads any 3-letter extension: `bsa prog.bsa`) |

`asmCvt45 -l` (or `--list-formats`) prints the registered parsers and writers. See [Readers and writers](#readers-and-writers) for what each format's reader takes and [Limitations](#limitations) for what does not convert. The [conversion guide](../architecture/asmCvt45-guide.md) lists what each format keeps, translates and loses, checked against ca65, ACME and KickAssembler, with worked examples (a cc65 module into a MEGA65 program, ACME ↔ KickAssembler, 6502 code ported to the 45GS02).

## Usage

```bash
asmCvt45 [options] <input-file> [<input-file> ...]
```

| Option | Description |
|--------|-------------|
| `-f <format>` | Input format (default: auto-detect, see below). Must be a canonical name from the table |
| `-t <format>` | Target format (default: `ca45`, or `default_format` from `.asmCvt45rc`) |
| `-o <path>` | Output file for one input (unless `<path>` is an existing directory); for several inputs a directory (created if needed) receiving `<basename><target extension>` |
| `-l`, `--list-formats` | List supported formats and exit |
| `-v` … `-vvvv`, `-v0` | Log on stderr as `[asmCvt45:LEVEL] …` (the toolchain's format, `include/Logger.hpp`); cumulative, at most `-vvvv`; `-v0` off: detection, parse/write progress and the batch summaries; with `-v` the performance summary too (stderr) |
| `--stats` | Print conversion statistics (source/target counts, losses, preservation %) instead of the output |
| `--validate` | Convert to the target and back, and report how much was preserved (`LOSSLESS` at ≥95%) instead of the output |
| `--metrics` | Print the performance summary (time, files, include-cache hits) after converting |
| `--parallel` | Convert several files in parallel |
| `--threads <n>` | Worker threads for `--parallel` (0 = number of cores) |
| `--clear-cache` | Clear the include-file cache before the batch |
| `--init-config` | Write a default `.asmCvt45rc` in the current directory and exit |
| `--show-config` | Print the configuration in effect and exit |
| `-?`, `-h`, `--help` | Show usage |
| `-V`, `--version` | Show version |

With one input and no `-o`, the result goes to stdout. With several inputs and no `-o`, each result is written to `<basename><target extension>` in the current directory. `-o -` is stdout too (one input only, #740), and an input named `-` is refused (`Unknown option: -`; there is no reading from stdin). An unknown option prints `Unknown option: X` and the usage, exit status 1. The exit status is 1 if any file failed.

### Input format detection

Without `-f`, asmCvt45 looks for an editor modeline in the first or last five lines — `vim: ft=<name>` / `vim: filetype=<name>` or `-*- mode: <name> -*-` — then falls back to the file extension. Modeline names may also be aliases: `45gs02`/`mega65` (ca45), `cc65`/`c65` (ca65), `a65` (acme), `merlin`/`m64`/`m6502` (merlin64), `commodore` (oscar), `bitshift` (bsa), `kickass`/`ka` (kickassembler). `-f` and `-t` take only the canonical names (`-f cc65` is `Unsupported input format`).

```bash
asmCvt45 input.s45                       # ca45 -> ca45 (normalise) to stdout
asmCvt45 -t kickassembler input.s45 -o out.ka
asmCvt45 -f ca65 -t acme *.s65           # batch: writes <name>.a65 files
asmCvt45 -t ca65 -o converted/ a.s45 b.s45
asmCvt45 --stats -t acme input.s45
asmCvt45 --validate -t ca65 input.s45
```

### `--stats` and `--validate` output

Both print to stdout instead of the converted source, a block per input file after an empty line; exit status 0, or 1 when a file could not be converted. Given together, both are done: the `--stats` blocks, then the `--validate` blocks (exit status 1 when either failed for a file). On `src/test-resources/asmCvt45/native_ca65.s65` (a ca65 program in ca65's idioms: `.proc`, `@` and `:` labels, two `.macro`/`.define`s):

```
$ asmCvt45 --stats -t acme native_ca65.s65

File: native_ca65.s65
Conversion: ca65 → acme

Source Metrics:
  Lines:        54
  Labels:       12
  Instructions: 22
  Directives:   15
  Symbols:      0
  Comments:     1
  Macros:       2

Target Metrics:
  Lines:        58
  Labels:       12
  Instructions: 22
  Directives:   15
  Symbols:      0
  Comments:     6

Loss Analysis:
  ⚠ Macros lost:      2 (always lost in conversion)

Preservation:
  Instructions: 100.0%
  Metadata:     100.0%
  Overall:      100.0%
  Rating:       ✓ GOOD (minimal loss)
```

- **Source / Target Metrics**: the statements of the parsed file and of the converted one, by kind (labels, instructions, directives; symbols: the parsed module's symbol table). Lines and Comments are counted in the text (newlines; `;` characters, so a `;` in a string counts too). Macros are the source's lines starting with `.macro`, `macro` or `.define`.
- **Loss Analysis** (only when something is lost): for each kind, how many fewer the target has (`Labels lost:`, `Instructions lost:`, `Directives lost:`, `Comments lost:`, `Symbols lost:`), and the macros, counted as lost always: a converted file has them expanded. `Unsupported Directives:` lists, a `•` line each, directives the target cannot hold (ACME: `o45`, `func_flags`; KickAssembler: `zp_uses`, `zp_clobbers`; Oscar: `cpu`, `o45`).
- **Preservation**: Instructions, the share of instructions kept; Metadata, of labels, directives, comments and symbols; Overall, of all five. Rating: `✓ GOOD (minimal loss)` from 95%, `⚠ FAIR (some loss)` from 80%, `✗ POOR (significant loss)` below.

`--validate` converts to the target, parses that and writes it back in the source's format, and compares:

```
$ asmCvt45 --validate -t acme native_ca65.s65

Results:
  Labels preserved:    12/12
  Symbols preserved:   0/0
  Directives preserved: 15/15
  Comments preserved:  0/1
  Overall preservation: 96.4%
  Status: ✓ LOSSLESS
```

The block does not name the file (several files: their blocks in order). Labels: the source's label definitions (alone on a line or before an instruction or directive) found again by name when the round-tripped text is parsed; a name defined twice (`@loop` in two scopes) counts twice. A label the target renames is not found: KickAssembler has no `@` labels, so `-t kickassembler` writes `main__loop` for `main`'s `@loop`, and `native_ca65.s65` gives `9/12`; Symbols: the source's symbols in the target's table; Directives: all of them when the source and the target have as many, else 0; Comments: all of them when the two texts have as many `;`, else 0. Overall: the preserved share of the four together; `✓ LOSSLESS` from 95%, else `✗ LOSSY`. These are rough counts, not a check of the bytes: to know that a conversion assembles to the same program, assemble both and compare ([the guide](../architecture/asmCvt45-guide.md#checking-a-conversion)).

## Configuration File (`.asmCvt45rc`)

asmCvt45 looks for `.asmCvt45rc` in the current directory and then in each parent directory, and uses the first one found (a `.cvtasmrc`, the file's name when the tool was `cvt_asm`, is read too). Lines starting with `;` or `#` are comments; settings are `key = value` in sections, the value the rest of the line up to a comment (`;` or `#` at its start or after a space: `default_format = ca45 ; default -t`, #740). Booleans are `true`, `1` or `yes`, anything else false; a `default_threads` that is not a number is a warning (`asmCvt45: warning: .asmCvt45rc: default_threads = 'x' is not a number of threads; 0 (auto) is used`). Unknown keys and sections are ignored. Command-line options override them.

```ini
[general]
; default -t
default_format = ca45
; --threads (0 = auto)
default_threads = 0
; default -o
output_dir =
; act as if --validate were given
validate_round_trip = false
; --clear-cache, --parallel, --metrics
clear_cache_per_batch = false
parallel_default = false
metrics_default = false

[paths]
library_paths = .:./include:./macros

[performance]
enable_profiling = false
show_timing_breakdown = false
```

`library_paths`, `enable_profiling` and `show_timing_breakdown` are read and shown by `--show-config` but not used by the conversion.

## Semantic IR (AsmIR)

Defined in `include/AsmIR.hpp`.

- **Statement types**: `INSTRUCTION`, `DIRECTIVE`, `LABEL`, `COMMENT`, `BLANK`.
- **Addressing modes**: `IMPLIED`, `IMMEDIATE`, `ZERO_PAGE`, `ZERO_PAGE_X`, `ZERO_PAGE_Y`, `ABSOLUTE`, `ABSOLUTE_X`, `ABSOLUTE_Y`, `INDIRECT`, `INDIRECT_X`, `INDIRECT_Y`, `STACK_RELATIVE`, `FRAME_RELATIVE`, `INDEXED_PAIR` (45GS02 `$addr,XY`), `RAW` (an operand kept as written: 45GS02-only syntax, ca45's simulated instructions).
- **Directive types**: `BYTE_DATA`, `WORD_DATA`, `LONG_DATA`, `FILL`, `ALIGN`, `ORG`, `SEGMENT`, `GLOBAL`, `EXTERN`, `WEAK`, `CONST`, `CPU`, `FUNCTION`, `ZP_USES`, `ZP_CLOBBERS`, `REG_CLOBBERS`, `FLAG_CLOBBERS`, `LOC`, `OTHER`.

The ca45 parser runs the real ca45 preprocessor and parser (`Preprocessor`, `AssemblerLexer`, `AssemblerParser::pass1`), so macros and conditionals are expanded and the IR holds the expanded statements. The other parsers are hand-written for their syntax.

## Architecture

Parsers and writers are registered by name in `registerFormats()` in `src/main/asmCvt45_main.cpp`:

```cpp
ParserRegistry::getInstance().registerParser("ca65", []() -> AsmParser* { return new Ca65Parser(); });
WriterRegistry::getInstance().registerWriter("ca65", []() -> AsmWriter* { return new Ca65Writer(); });
```

A parser derives from `AsmParser` (`include/AsmParser.hpp`) and implements `AsmIR::Module parse(const std::string& source)`; a writer derives from `AsmWriter` and implements `std::string write(const AsmIR::Module& module)`. Both collect errors and warnings (`addError`/`addWarning`, `hasErrors`, `getErrors`, `getWarnings`).

To add a format:
1. Add `include/XyzParser.hpp`/`src/main/XyzParser.cpp` and `include/XyzWriter.hpp`/`src/main/XyzWriter.cpp`.
2. Register both in `registerFormats()`.
3. Add `XyzParser.o XyzWriter.o` to `LIB45_TOOLS_OBJS` in the `Makefile` (asmCvt45 links `lib45-tools.a`).
4. Optionally map its extension and aliases in `src/main/FormatDetection.cpp` and its output extension in `getFormatExtension()`.

## Conversion Examples

Output of the current build.

**ca45 → ca45** (normalisation; instructions are re-indented):

```asm
main:
    lda #$42
    sta $d020
    rts
```
becomes
```asm
main:
  lda #$42
  sta $d020
  rts
```

**ca45 → kickassembler / ca65**: the same lines with four-space indentation. **merlin64 / oscar**: labels without a colon, tab-indented instructions.

Every writer but ca45's, Merlin 64's, Oscar's and x65's puts the CPU first (`.cpu _45gs02`, `.setcpu "4510"`, `!cpu m65`, `.CPU 45GS02`); ACME and BSA output of a source without an origin also gets the comment and warning described under [Limitations](#limitations).

**KickAssembler namespaces** are not converted: `.namespace game { … }` is passed on under its own name (its closing `}` kept as written, with a warning) and the labels inside stay unqualified (`main:`, not `game.main:`).

## Readers and writers

The seven non-ca45 readers share one line-based reader (`DialectReader`), set up per dialect, which reads a line as ca45's own reader does: a label, then a constant, an origin, a directive or an instruction, with its comment. An instruction's addressing mode comes from its operand (`#e`, `e,x`, `e,y`, `(e,x)`, `(e),y`, `(e)`, `e`); another operand (and any operand of an instruction that is not a 6502/65C02/45GS02 opcode, such as ca45's simulated `push a` or `add.16`) is kept as written. A directive the dialect's table does not know is passed on under its own name, as the writers pass on ca45-only directives, and macro definitions are read into the module (their calls are expanded, also a macro's use of another macro; a parameter is replaced where its name is a whole word outside literals, and `\1`, `\2`, … by position).

| Reader | Labels | Constants, origin | Data and strings | Symbols, other |
|--------|--------|-------------------|------------------|----------------|
| `ca65` | `name:`, `@local:`, `.proc name` (a label; `.endproc` dropped), unnamed `:` (`:-`, `:+`, `:--`, …) | `n = e`, `n := e`, `.define n e`, `.org` | `.byte`/`.byt` (strings ASCII), `.word`/`.addr`, `.dword`, `.res`, `.align`, `.asciiz`, `.lobytes`/`.hibytes`, `.incbin` | `.import`/`.export` (also `zp`), `.segment`, `.code`/`.data`/`.bss`/`.rodata`, `.setcpu`; `.p02`, `.p4510`, ... dropped; `.scope` dropped with a warning; `.if`/`.ifdef`/`.ifndef`/`.elseif`/`.else` resolved |
| `acme` | `name:` or a word in column 1; zone-local `.name` (→ `<zone>__name`); anonymous `+`/`-` | `n = e`, `*= e` | `!byte`/`!by`/`!8`, `!word`/`!wo`/`!16`, `!32`, `!text`/`!tx` (ASCII), `!pet` (PETSCII), `!scr` (screen codes), `!fill`, `!align m, 0[, f]` (→ `.align m+1`), `!binary` | `!cpu m65` (45GS02); `!to`, `!sl` dropped; `!macro n .a { }` called as `+n`; `!if`/`!ifdef`/`!ifndef { } else { }` resolved |
| `kickassembler` | `name:` | `.const`/`.label n = e`, `.var`, `*=` / `.pc =` | `.byte`, `.word`, `.dword`, `.text` (in the current `.encoding`: screencode_mixed by default, petscii_mixed/upper, screencode_upper, ascii), `.fill`, `.align` | `.cpu _45gs02`; `//` and `/* */` comments; `.macro n(a) { }` called as `n(a)`; multi-labels `!name:` (`!-`, `!name+`, …); `((zp)),z` (→ `[zp],z`); `.import binary`; `.if (e) { } else { }` resolved |
| `merlin64` | column 1, no `:` | `n EQU e`, `n = e`, `ORG` | `DFB`/`DB`, `HEX`, `DW`/`DA`, `ASC` (ASCII), `DS` | `ENT`/`EXT`; `*` comment lines; `LST`, `MX`, `XC`, ... dropped |
| `oscar` | column 1, no `:` | `n = e`, `ORG` | `BYTE`/`DB`, `WORD`/`DW` | `GLOBAL`/`EXTERN` |
| `x65` | `name:` or a word in column 1 | `n = e`, `.org` | `.byte`, `.word`, `.long`, `dc.b`/`dc.w`/`dc.l`, `.text` | `.import`/`.export`, `xref`/`xdef` |
| `bsa` | any word that is no mnemonic or macro (`:` optional, any column); `MODULE` locals `_x`/`.x`; BSO `nn$` labels | `n = e`, `* = e`, `.ORG`, `& = e` with `NAME .BSS n` (constants) | `.BYTE`/`.BYT` (strings as written, `^` / `+$80` on the last), `.PET`, `.DISP`, `.BHEX`, `.WORD`, `.BIGW`, `.QUAD`, `.REAL`, `.REAL4`, `.HEX4`, `.DEC4`, `.BITS`, `.LITS`, `.FILL n (v)`, packed `<"ABC"` / `>"ABC"` / `#"ABC"` | `.CPU`; `MACRO`/`ENDMAC` called as `NAME(args)`; `#if` / `#ifdef` / `#else` / `#endif` resolved; `.LOAD` / `.STORE` / `.BASE` as comments; `LBNE` (always 16-bit) as its bytes |

Strings and character constants keep their bytes: a reader writes a dialect's strings as ca45 `.ascii` (plain ASCII) or `.byte` lists in that dialect's encoding, and `'c'` constants as numbers; the writers write ca45's `.text` (PETSCII), `.screencode` and `.ascii` as `.byte` lists of the bytes ca45 makes (the string in the comment), and its `'c'` (PETSCII: `'a'` is `$41`) as numbers. The Merlin 64 writer uses Merlin's keywords (`DFB`, `DW`, `ASC`, `DS`, `ENT`, `EXT`, directives indented out of the label column); a ca45 directive with no keyword in Merlin or Oscar is written `.name`.

`test_asmCvt45.sh` (in `make test`) converts every test source that ca45 assembles as a flat binary to each dialect and back, and checks that it assembles to the same bytes; converts a program written in each dialect's own syntax (ca65, ACME, Merlin 64, KickAssembler, x65) and checks it against the same program written for ca45; and converts programs in ca65's, ACME's, KickAssembler's and BSA's idioms (`src/test-resources/asmCvt45/native_*`: procedures, zones, macros, conditionals, anonymous labels) to ca45 and checks them against the bytes their own assemblers made.

## Limitations

**BSA input** (#371) is read by BSA's own rules (`bsa.c`, version 03-Mar-2025): its expressions are parsed with its priorities (C-like: comparisons above `&` `^` `|`; `<` and `>` taking only the next operand) and written for ca45 with the parentheses ca45's priorities need, `<x` / `>x` inside an expression as `lo(x)` / `hi(x)`; numbers without leading zeros (BSA picks base page or absolute by value, ca45 reads `$00D0` as absolute); `^x` (a forced 16-bit operand) as ca45's `lda.abs`; BSA's quirks kept (`.BYTE 300` is two bytes, `.QUAD` big-endian); names with `$` or `@` made ca45 names (`_S`, `_A`). Not converted: `?sym` (a `.BYTE` line's length), BSA's packed words after another item on a `.BYTE` line (BSA itself keeps only the last), `.BASE`.

**Forced 16-bit operands** (ca45's `lda.abs $12`) are written in each target's spelling: ACME `lda+2 $12`, ca65 `lda a:$12`, BSA `lda ^$12`, KickAssembler `lda.abs $12`; the ca65 and ACME readers take theirs back. **ca45's functions** `lo()`, `hi()`, `bank()`, `bit()`, `bits()` become operators: a whole operand `<(x)` / `>(x)` (a byte-sized one `<(...)`), inside a larger expression arithmetic (`((x)&255)`), as the dialects' `<` reach differently.

**ca45 input** is read from the (preprocessed) source as written: labels keep their spelling, operands and directive arguments their expressions and commas, constants (`name = expr`) and comments stay in place, and a label and a statement on one line both survive. ca45's own parse supplies the addressing modes. What only ca45 understands — simulated instructions (`add.16`), `proc`/`endproc`, `.repeat`, stack-relative operands — and the 65CE02/45GS02 addressing modes the reader has no IR form for (`(zp),z`, `[zp],z`) are written out as they were, with a warning (`'lda ($20),z' is kept as written: ca45 syntax or an addressing mode only 65CE02/45GS02 assemblers have`); KickAssembler gets `[zp],z` as `((zp)),z`. `#define` macros are expanded by the preprocessor and `.macro` … `.endmacro` as ca45 expands them; their definitions are not reproduced. ca45 → ca45 is lossless: `test_asmCvt45.sh` (in `make test`) converts every test source that ca45 assembles as a flat binary and checks that it assembles to the same bytes.

**Writers**: `.global`/`.extern`/`.weak` are written once, from the symbol table (`.export`/`.import` for ca65 and x65, `GLOBAL`/`EXTERN` for merlin64 and oscar). ACME and KickAssembler assemble one program without a linker, so they get comments (`; global: start`, `; extern: putc (define it before assembling)`), and segment switches become comments too (`; segment: data`, read back as segments); a program without an origin gets a `*= <address>` comment and a warning for ACME. Constants are `name = expr` (`.const name = expr` for KickAssembler). The CPU is written first, from the instructions used: `.setcpu "4510"` (ca65), `!cpu m65` (ACME), `.cpu _45gs02` (KickAssembler), or the 6502/65C02 forms. Data directives get each dialect's spelling (`.dword`/`!32`, `.res`/`!fill`/`.fill n, v`, `.align`/`!align m, 0, f`, `.fillto` as a fill up to the address, `.incbin`/`!binary`/`.import binary`); Merlin 64, Oscar and x65 get numeric `.dword`/`.fill` as byte lists and a warning for what they have no form for. `@local` labels become `<label>__name` where the dialect's `@` names are global (KickAssembler, Merlin 64, Oscar); ca65's `*` in a data list (the item's address) is replaced by a label of the line; instructions the target lacks (45GS02 32-bit and flat-memory ones in ca65, `ldq [zp],z` in ACME) are warned.

Known problems:

- A reader knows the common directives of its assembler, not all of them: ca65 `.scope` (its labels become global), KickAssembler namespaces (passed on as written; their labels are not qualified), KickAssembler's script language (`.for`, `.function`, `.eval`), ACME's `!for`/`!do`/`!set` and `.fill` with an expression of the index are not translated; an unknown directive reaches ca45 under its own name, where ca45 reports it.
- Conditional assembly is resolved from the constants defined above it; a condition on anything else (a label's address) is kept as written, with a warning. ca45 has no conditional assembly of its own.
- Macros are expanded; their definitions are not written to any target.
- Merlin's `ASC` is taken as ASCII as written (the Apple II versions set bit 7 for some delimiters).
- ACME's `!24` has no ca45 equivalent and is passed on unchanged.
- The Merlin 64, Oscar and x65 output follows their documented syntax but has not been checked with their assemblers.

Warnings (unknown directives, constructs kept as written) always go to stderr; `-v`'s and `--metrics`' performance summary goes to stderr too, so it never mixes with converted source on stdout. Use `--validate` and `--stats` to see how much of a file survives a conversion, and check the result by assembling it.

## Error Handling

Parse errors are printed per file and the file counts as failed:

```
$ printf 'main:\n    lda ($20\n' > bad.s45
$ asmCvt45 bad.s45
  Parse error: :2:13: error: Expected )
```

Other errors: `Error: Could not auto-detect input format for 'X'. Specify with -f <format>`, `Error: Unsupported input format 'X'` / `Unsupported target format 'X'`, `Unknown option: X`.

## Build

```bash
make bin/asmCvt45
```

## See Also

- [ca45](ca45.md) — ca45 assembler
- [CONFIGURATION](CONFIGURATION.md) — configuration files of the toolchain
- [lib45](../architecture/lib45.md) — `.o45` relocatable object format
