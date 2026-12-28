# `.o45` Relocatable Object Format Specification

The `.o45` format is a 32-bit extension of Andre Fachat's `.o65` relocatable object format for 6502-family systems. It reuses the `.o65` header structure, mode flags, segment IDs and relocation encoding, and adds 32-bit address fields, an extended CPU byte, extra relocation types, option records and function attribute records for the MEGA65's 45GS02. The magic bytes are `"o45"` instead of `"o65"`.

Writers: `ca45 -c` / `cc45 -c` (`src/main/O45Emitter.cpp` → `O45Writer`). Readers: `O45Reader` (ln45, nm45, objdump45, ar45). Constants: `include/O45Types.hpp`. Archives (`.lib`) are described in [ar45](../bin/ar45.md#archive-format-lib).

References: [Andre Fachat o65 file format](http://www.6502.org/users/andre/o65/fileformat.html)

---

## 1. Header

When mode bit 15 (`SIZE32`) is set, all address and length fields are 32-bit instead of 16-bit. The tools always write `SIZE32`.

### 1.1 Fixed Header Fields

| Offset | Field        | Size    | Value / Description                          |
|--------|--------------|---------|----------------------------------------------|
| 0      | marker       | 1       | `$01` (non-C64 marker, per `.o65` spec)      |
| 1      | marker2      | 1       | `$00`                                        |
| 2-4    | magic        | 3       | `$6F $34 $35` ("o45")                        |
| 5      | version      | 1       | `$00`                                        |
| 6-7    | mode         | 2 (LE)  | Mode bit field (see 1.2)                     |

The reader rejects any other magic (including the standard `"o65"`) and any other version. A cc65 object (`"uz\0\0"`) gets a specific error.

### 1.2 Mode Word (16-bit, little-endian)

| Bit(s) | Name          | Mask        | Meaning |
|--------|---------------|-------------|---------|
| 0      | `PAGED`       | `$0001`     | Segments are page-aligned |
| 1-2    | `OBJ_TYPE`    | `$0006`     | 00 = object, 01 = executable, 10 = library |
| 3      | `SIMPLE`      | `$0008`     | Simple load |
| 4      | `CHAIN`       | `$0010`     | Another file follows |
| 5      | `BSSZERO`     | `$0020`     | BSS must be zeroed |
| 8-10   | `CPU_BITS`    | `$0700`     | `.o65` CPU class (used only when `CPU_EXT` is clear) |
| 11     | `CPU_EXT`     | `$0800`     | An extended CPU ID byte follows the address fields |
| 15     | `SIZE32`      | `$8000`     | Address/length fields, counts and symbol indices are 32-bit |

ca45 writes `$8800` (`SIZE32 | CPU_EXT`, object, `CPU_BITS` = 0). The other bits are displayed by nm45/objdump45 but not acted upon. With `SIZE32` clear the reader uses 16-bit fields, counts and symbol indices (widened internally); no tool writes such files.

### 1.3 Extended CPU ID Byte (`CPU_EXT`)

| Value  | CPU |
|--------|-----|
| `$01`  | 6502 |
| `$02`  | 65C02 |
| `$03`  | 65CE02 |
| `$04`  | 65816 |
| `$45`  | **45GS02 (MEGA65)** — always written by ca45 |

Without `CPU_EXT`, the reader takes the CPU from `CPU_BITS` (the `.o65` classes: 0 = 6502, 1 = 65C02, 2 = 65SC02, 3 = 65CE02, 5 = 65816).

### 1.4 Address / Length Fields (32-bit mode)

| Offset | Field     | Size | Description |
|--------|-----------|------|-------------|
| 8-11   | `tbase`   | 4    | Text base address used when assembling |
| 12-15  | `tlen`    | 4    | Text length |
| 16-19  | `dbase`   | 4    | Data base address |
| 20-23  | `dlen`    | 4    | Data length |
| 24-27  | `bbase`   | 4    | BSS base address |
| 28-31  | `blen`    | 4    | BSS length |
| 32-35  | `zbase`   | 4    | Zero-page base address |
| 36-39  | `zlen`    | 4    | Zero-page length |
| 40     | `cpu_id`  | 1    | `$45` (present because `CPU_EXT` is set) |

**Total fixed header**: 41 bytes. ca45 writes the segment start addresses of the assembly (normally 0); the linker subtracts them from internal relocation values (Section 3).

### 1.5 Option Records

After the header come zero or more option records, terminated by a `$00` byte:

```
option_length (1 byte)   ; total length including this byte and the type; 0 = end of options
option_type   (1 byte)
option_data   (option_length - 2 bytes)   ; at most 253 bytes
```

| Type   | Name               | Written by ca45 | Read by | Description |
|--------|--------------------|-----------------|---------|-------------|
| `$01`  | `OPT_FNAME`        | no | displayed | File name (NUL-terminated) |
| `$02`  | `OPT_OS`           | yes, `[$05]` | displayed | Target OS; `$05` = MEGA65/C65 (outside the `.o65` range) |
| `$03`  | `OPT_ASM`          | yes, `"ca45\0"` | displayed | Assembler name |
| `$04`  | `OPT_AUTHOR`       | no | displayed | Author (NUL-terminated) |
| `$05`  | `OPT_CREATED`      | no | displayed | Creation time (NUL-terminated) |
| `$10`  | `OPT_SEGATTR`      | yes | ln45 | Text sub-segment (1.6) |
| `$11`  | `OPT_LINEINFO`     | yes, with `.loc` info | ln45, objdump45 | Source line table (1.7) |
| `$12`  | `OPT_DEBUG_SYMBOLS`| yes, for `proc`s | displayed | Procedure parameter names/offsets (1.8) |
| `$13`  | `OPT_SAC_PARAMS`   | no | no | Reserved for SAC parameter metadata |
| `$14`  | `OPT_SECTIONS`     | with `.function_sections` / `-ffunction-sections` | ln45 (drops unreachable sections), nm45 `-S`, objdump45 `-h` | Section table for per-function linking (1.10) |
| `$15`  | `OPT_SECTREF`      | with `.function_sections` (relocations and `.ref` imports; not exports yet) | ln45, reader (checked), nm45 `-S` | Section of a relocation target or an export (1.10) |
| `$16`  | `OPT_WEAKUSE`      | when the code uses a weak absolute symbol it defines | ln45 | Weak absolute symbols used at their value (1.11) |
| `$17`  | `OPT_DEBUG_TYPES`  | with `.dbg_type` (cc45: always) | ln45 `-g`, objdump45 `-g` | Struct / union layouts (1.12) |
| `$18`  | `OPT_DEBUG_VARS`   | with `.dbg_var` or line info (cc45: always) | ln45 `-g`, objdump45 `-g` | Variables: kind, scope, C name, type, location (1.12) |
| `$19`  | `OPT_IR`           | cc45 from `-O1` (not `-fno-lto`) | ln45 (generates the object's code again) | The module's IR and the code generator's options (1.13) |
| `$1A`  | `OPT_BUDGET`       | ca45, for a `.budget` it leaves to the link | ln45 (checks it on the program linked) | `__budget` limits and the line map of their code (1.14) |
| `$1B`  | `OPT_CALLTIME`     | ca45, for the routines its text exports | ca45 `--call-times` (`exact`'s padding), ln45's link-time code generation | Each exported routine's time, or why it is not known (1.15) |
| `$1C`  | `OPT_SECTCOND`     | with `.linkif` | ln45, reader (checked), nm45 `-S`, objdump45 `-h` | Sections kept only when another object defines a name (1.10) |
| `$50`  | (retired)          | never | skipped | Once the cross-module optimisation hints (1.9) |

Unknown options are skipped.

### 1.6 Sub-Segment Attributes (`OPT_SEGATTR`)

ca45 maps every assembler segment except `data`, `bss` and `zp` to TEXT, concatenating them into one text body. Each part gets a record so the linker can reorder them:

```
seg_id   (1 byte)   ; $02 = SEG_TEXT
offset   (4 bytes)  ; LE offset within the text body
length   (4 bytes)  ; LE byte count
name     (N+1)      ; NUL-terminated assembler segment name
```

Records are written when the text body has more than one part, or one part not named `code`, `text` or `default`. The linker places all `init` parts first (CRT startup), then `code`, then the other names alphabetically. Text not covered by a record, and objects without records, count as `code`.

### 1.7 Debug Line Info (`OPT_LINEINFO`)

The first record:

```
fileCount   (2 bytes LE)
fileNames   fileCount NUL-terminated strings
entryCount  (2 bytes LE)   ; total entries of all records (readers ignore it)
entries     N × 6 bytes    ; as many as fit in the record
```

Further records hold only entries. Each entry:

```
textOffset  (2 bytes LE)   ; offset within the text body
fileIndex   (2 bytes LE)   ; index into fileNames
line        (2 bytes LE)   ; 1-based line number
```

The file table is limited to about 220 bytes; longer paths are shortened to their base name, and files that still do not fit are mapped to entry 0. The linker merges the tables into the `Source Lines` section of its map.

### 1.8 Debug Symbols (`OPT_DEBUG_SYMBOLS`)

```
procCount   (2 bytes LE)   ; number of procedures in the object (repeated in every record)
records:
  name      NUL-terminated procedure name
  count     (1 byte)       ; parameters in this record
  count × { name NUL-terminated, offset (2 bytes LE, signed frame offset) }
  $FF
```

Records are kept under ~240 bytes; a procedure with more parameters than fit is split into several records with the same name.

### 1.9 `$50` (retired)

Once `OPT_IPO_HINTS`, cross-module optimisation hints. No tool ever wrote it, and the reader's parser and the
writer's serializer are gone (#1051); a `$50` option is skipped as an unknown one. Link-time code generation keeps the
module's IR in `OPT_IR` instead (1.13).

---

### 1.10 Sections (`OPT_SECTIONS`, `OPT_SECTREF`)

A sectioned object divides its segment bodies into **sections** — a function, a variable, a string literal, a static-allocation block — that the linker can keep or drop as a whole (per-function linking: ln45 drops the sections of library members nothing live reaches, see [ln45](../bin/ln45.md)). Bytes no section covers are the segment's **residual**, kept whenever anything of the object is kept. An object without these records is unsectioned: it is kept or dropped as a whole (`ln45` drops whole library members nothing live references).

`OPT_SECTIONS` payload — `count (1)` followed by `count` entries:

```
segflags   (1 byte)   ; bits 0-4: segment ($02 TEXT, $03 DATA, $04 BSS, $05 ZP)
                      ; bit 7: KEEP (always kept: a root); bits 5-6: 0
offset     (4 bytes)  ; LE start within the segment body
length     (4 bytes)  ; LE byte count
align_log2 (1 byte)   ; required start alignment: 1 << align_log2
name       (N+1)      ; NUL-terminated (function or symbol name; may be empty)
```

Sections are numbered 0..n-1 in entry order over all `OPT_SECTIONS` records (a record's payload is at most 253 bytes, so a table spans several). Within a segment, sections are sorted by offset and do not overlap; each lies inside its segment. A text section lies inside one sub-segment (1.6).

`OPT_SECTREF` payload — 7-byte entries:

```
kind     (1 byte)   ; 0: text relocation, 1: data relocation, 2: export, 3: import needed
key      (4 bytes)  ; LE: the relocation's site offset (kinds 0/1), or the export index (kind 2)
section  (2 bytes)  ; LE: the section; $FFFF = the residual of the target segment
```

An internal relocation's target section is the one containing the value stored at its site (less the segment base) — except where an `OPT_SECTREF` entry says otherwise: a pointer one past the end of a section, an address with a negative addend, a low byte (`R_LOW`) whose full value is not stored. An export at a section boundary that belongs to the earlier section would get a kind 2 entry (the reader takes it; ca45 does not write it yet).

Kind 3 (`key` = an import index; ca45 `.ref`): the section needs that import's definition although no relocation uses it — ln45 links the definition only while the section is kept.

`OPT_SECTCOND` payload — entries of `section (2 bytes LE)`, `before (2 bytes LE)`, `after (2 bytes LE)` and `name (N+1, NUL-terminated)` (ca45 `.linkif name` … `.endlinkif`, #1264): the text section is kept only when `name`'s definition is a strong one (a weak default does nothing the call needs; no definition keeps it; `__zp_init`: when ln45 will generate it) and the section `before` it — the code that runs into it; `$FFFF` the residual — is kept. `before` and `after` (the code it runs on into) are kept or dropped together: the parts of a function around it; with nothing running into it, `before` is `after`. A reference to the section keeps `before`. Dropped, the code after it moves up: an export or an internal relocation's target at its start is the first byte kept from there on. A linker that does not know the record keeps the section (the object links as before, whole).

The reader rejects a malformed record, a section outside its segment, overlapping or unsorted sections, and references to a missing section or export, or references (or `OPT_SECTCOND` entries) without a section table.

### 1.11 Weak Absolute Uses (`OPT_WEAKUSE`)

A weak absolute symbol (`.weak x` / `x = value`) is assembled at its value
in the object that defines it (base-page addressing stays possible). The
object lists the ones its code used: entries of the symbol name
(NUL-terminated) and the value it was assembled with (4 bytes,
little-endian), several records when they do not fit in one. ln45 fails the
link when the program's value of such a symbol differs from the one
recorded (another, strong definition): the object would go on using its
own.

### 1.12 Debug Types and Variables (`OPT_DEBUG_TYPES`, `OPT_DEBUG_VARS`)

The C variables and their types, for a debugger (#202). Both records hold
text entries, each NUL-terminated, as many as fit in one record (under 240
bytes); more records follow as needed. cc45 writes them for every object
(ca45's `.dbg_type` / `.dbg_var`); they never change the code.

A **type descriptor** is `[N]` (an array of N) and `*` (a pointer to), any
number of times, then the base type: `char` (plain char: unsigned in cc45),
`u8` `s8` `u16` `s16` `u32` `s32` `u64` `s64` `u128` `s128` (an integer by
size and signedness), `bool`, `f40` (the CBM 5-byte float), `void`, or
`struct:NAME` / `union:NAME` (a layout entry). A leading `&` says the
location holds the address of the value (a struct parameter passed by copy).
Enums are integers.

`OPT_DEBUG_TYPES` entry:
```
struct|union NAME SIZE member@offset:type ...      ; a bit-field: member@offset.bit.width:type
+ NAME member@offset:type ...                       ; NAME's layout goes on (a long one)
```

`OPT_DEBUG_VARS` entry: `kind scope name type location`, and for each named
procedure a `func LABEL seg:text+OFFSET LENGTH` entry (its code; static
functions too, which have no export; in every object with debug
information: variables, types or line info), which ln45 `-g` turns into the
debug file's functions. A `srcfunc NAME FIRST LAST FILE` entry (basic45 `-g`'s procs, #1201) is a function
given by its source lines: the code of lines FIRST..LAST of FILE (the rest of the entry, spaces and all) in this
object, which ln45 `-g` makes a function of each run of (to the next line of other code, or the end of the
function it is in), marked `"entry": "gosub"`. Compiled BASIC's variables use descriptors of their own:
`bstr` (a 2-byte pointer to a length byte and the characters), `barr:T` (a 2-byte pointer to an array block:
the dimensions' count, each one's size as a word, then the elements of type T), and `bstr@N` / `barr@N:T` for a
2-byte offset in bank N (basic45.md, Debugging Compiled Code)
- **kind**: `global`, `static` (a file's static, or a function's static
  local), `local`, `param`.
- **scope**: the function's label (`_main`, a static function's renamed one)
  for `local`, `param` and a static local; `-` otherwise.
- **location**:

  | Form | Meaning |
  |------|---------|
  | `seg:SEGMENT+offset` | In this object's `text`, `data`, `bss` or `zp` body, at the offset (ln45 places it like an export) |
  | `imp:NAME[+n]` | At the import NAME (+ n): a function's base-page block (`<f>__zar`), an `__zp` variable, an `.extern` |
  | `abs:$XXXX` | At a fixed address (an equate) |
  | `zp:$XX` | A byte of the base page: the program's (`__zp_page` + $XX), or an interrupt handler's own (`__zp_page_isr`) in one |
  | `frame:n` | n bytes from the frame pointer at `$FD/$FE` (a function with a stack frame) |
  | `reg:AX`, `reg:X`, `reg:Y`, `reg:Z` | In registers |
  | `none` | Nowhere: optimised away |

  A local in static storage (`_f__local_N`) shares it with others the
  function never has live at the same time, and ln45 overlays the storage
  of functions never active together: the location holds the variable
  while its function runs and it is live.

### 1.13 The IR Record (`OPT_IR`)

cc45 keeps the module's IR in the object (from `-O1`; not with `-fno-lto`), for
ln45 to generate its code again at link time ([link-time code generation](link-time-codegen.md),
#1051, #1052). `nm45 --ir` / `objdump45 --ir` print it.
The object's machine code is there as without it, so every tool reads the object
as before; only ln45 uses the record.

The record is one stream (`include/IRSerializer.hpp`) in as many `OPT_IR`
records as it takes: each payload is a sequence number (2 bytes, little-endian:
0, 1, ...) and up to 251 bytes of the stream; ln45 joins them in order.

The stream: `IR45`, the format (a varint, now 1), the string table (a count, then
each string as its length and bytes), then the body, where a string is its index
in the table and every integer a LEB128 varint (signed ones zig-zag coded). The
body holds the toolchain build that wrote it (a hash of the sources, made by the
Makefile: ln45 uses a record only from its own build, and links the machine code
of another's with a warning), ca45's arguments for the object (`-P` passes,
`-ffunction-sections`), the code generator's options (`CodegenOptions`) and the
module (`ir::Module`: every field of its functions, blocks, instructions, globals
and literals). An object with the record is about 3 times the size of one without.

### 1.14 Budgets (`OPT_BUDGET`)

cc45's `__budget` limits (`.budget` / `.endbudget`, #773) that ca45 leaves to ln45: those whose
paths call or jump into another object, and all of them with `ca45 --budget-at-link` (cc45 with
link-time code generation); and, in any object that has them, its loops' counts (`.loopbound`) and
the instructions it stores into, for the budgets of other objects whose paths come into its code.
Each record's payload (at most 253 bytes) is a kind byte and its data;
offsets are in the object's text (its sub-segments merged), numbers 4 bytes little-endian:

| Kind | Data |
|------|------|
| `F` | The C source file of the budgets that follow (NUL-terminated) |
| `B` | A budget: its start, cycles, bytes (0: no limit), flags (1 byte; bit 0 `exact`), line, column (2 bytes), a count (1 byte) and that many ends (a block's `.endbudget` offsets; none for a function, whose paths end at a return) |
| `E` | More ends of the last `B` |
| `Z` | The last `B`'s `stack`, `zp` and `total_bytes` limits (4 bytes each, 0: none), when one is set |
| `L` | The line map: offset and C line pairs (the line signed; 0 a function's entry), where the line changes |
| `S` | The offsets of instructions the code stores into (`sta lbl+1`: a call through a pointer) |
| `N` | The loops' counts: offset (a loop's first instruction) and count pairs (`.loopbound N`; the count's top bit set: its exact number of times, `.loopbound N, exact`) |
| `P` | `exact`'s filler: offset and count pairs (bytes after a routine's last instruction, or skipped by a `bra`, that count in the budget's bytes) |

ln45 places each offset in the program (`--gc-inputs`, compacting an object, moves them with its
code), follows the paths through the linked code
(`O45Linker::checkBudgets`, `BudgetCheck.hpp`) and reports at the line and column given.

### 1.15 Routines' times (`OPT_CALLTIME`)

The time of each routine the object's text exports (#1185), for `exact` budgets in other objects
whose code calls it: ca45 follows the routine's paths from its first instruction to its return as
it follows a budget's (`BudgetCheck.hpp`; an unknown page crossing counted, so a routine whose
branches may cross a page has a shortest and a longest). ca45 `--call-times=FILE` reads them, and
so does ln45's link-time code generation from its inputs. Each record's payload (at most 253 bytes)
is a run of entries, each a kind byte and its data (numbers 4 bytes little-endian):

| Kind | Data |
|------|------|
| `T` | A routine's time: its name (NUL-terminated), the shortest and the longest path's cycles (at 40 MHz, the `rts` included, not the caller's `jsr`) |
| `U` | A routine whose time is not known: its name, then why (each NUL-terminated; *"a loop whose number of iterations is not known"*) |

## 2. Segment Bodies

After the option list, in fixed order:

1. Text body (`tlen` bytes)
2. Text relocation table (Section 3)
3. Data body (`dlen` bytes)
4. Data relocation table

BSS and ZP have no body; only base and length are recorded.

---

## 3. Relocation Tables

Each table is a stream of entries terminated by `$00`:

```
offset_delta   1 byte (or $FF escapes, 3.1)
type_and_seg   1 byte: type (bits 7-5) | segment (bits 4-0)
[extra]        1 byte, R_HIGH: low byte of the full target value;
                       R_LOWX: high byte of the full target value
[symbol_id]    4 bytes LE (2 without SIZE32), external references only
```

### 3.1 Offset Encoding

The offset is a delta from the previous relocation site (the first from segment offset 0):

| Byte Value | Meaning |
|------------|---------|
| `$00`      | End of table |
| `$01-$FE`  | Add this value to the current offset; an entry follows |
| `$FF`      | Add 254 and read another delta byte |
| `$FF $00`  | An entry at the current offset (a relocation at offset 0) |

A relocation at segment offset 0 (no delta from the start) is written `$FF $00`: an escape followed by `$00` adds nothing, and the entry follows. The writer never puts `$00` after an escape otherwise (a delta after escapes is 1–254), so objects without such a relocation are written and read as before; a reader older than #635 misreads `$FF $00`. (Before #635 such a relocation, `.byte <lbl` as a segment's first byte, was dropped.)

### 3.2 Segment IDs (bits 4-0)

| ID   | Constant       | Description |
|------|----------------|-------------|
| `0`  | `SEG_EXTERNAL` | Imported symbol; symbol index follows |
| `1`  | `SEG_ABSOLUTE` | Absolute (no relocation) |
| `2`  | `SEG_TEXT`     | Text |
| `3`  | `SEG_DATA`     | Data |
| `4`  | `SEG_BSS`      | BSS |
| `5`  | `SEG_ZP`       | Zero page |

### 3.3 Relocation Types (bits 7-5)

| Bits 7-5 | Value  | Constant      | Patch | Description |
|----------|--------|---------------|-------|-------------|
| `001`    | `$20`  | `R_LOW`       | 1 | Low byte of the address |
| `010`    | `$40`  | `R_HIGH`      | 1 | High byte; the extra byte holds the low byte so the full value (addend) can be rebuilt |
| `011`    | `$60`  | `R_LINEAR24`  | 3 | **(ext)** 24-bit linear address |
| `100`    | `$80`  | `R_WORD`      | 2 | 16-bit address, little-endian |
| `101`    | `$A0`  | `R_LINEAR32`  | 4 | **(ext)** 32-bit linear address (`.o65` uses `$A0` for SEG) |
| `110`    | `$C0`  | `R_SEGADR`    | 3 | 24-bit address (patched like `R_LINEAR24`) |
| `000`    | `$00`  | `R_IMM8`      | 1 | **(ext)** 8-bit immediate operand (self-modifying-code parameters) |
| —        | `$01`  | `R_IMM16`     | 2 | **(ext)** 16-bit immediate. Its value lies in the segment bits, so it cannot be represented in this encoding |
| `111`    | `$E0`  | `R_LOWX`      | 1 | **(ext)** Low byte; the extra byte holds the high byte so the full value can be rebuilt. ca45 writes it for `#<sym` and its simulated ops (`R_LOW` is still read: the linker needs the full value only to move SAC storage, see [ln45](../bin/ln45.md#sac-overlay)) |

### 3.4 Patch Values

- **Internal** (segment 2-5): the bytes at the patch site hold the assembly-time address. The linker subtracts the object's base for that segment (`tbase`/`dbase`/`bbase`/`zbase`) and adds the segment's final address plus the object's offset in the merged segment.
- **External** (segment 0): the bytes at the patch site are an addend (sign-extended) added to the symbol's address, e.g. `jsr _f+3`. An import named `X__ar_N` resolves to `X__ar` + `N`.

### 3.5 Examples

`JSR external_func` with the address bytes at text offset `$0012`, first relocation:

```
$12                 ; delta 18
$80                 ; R_WORD | SEG_EXTERNAL
$03 $00 $00 $00     ; import #3
```

`lda #<msg` / `ldx #>msg` / `jmp print` (ca45 output, `msg` in DATA at offset 0, `print` external):

```
$01 $E3 $00         ; offset 1: R_LOWX | SEG_DATA, high byte $00
$02 $43 $00         ; offset 3: R_HIGH | SEG_DATA, low byte $00
$02 $80 $00 $00 $00 $00   ; offset 5: R_WORD | SEG_EXTERNAL, import #0
$00                 ; end
```

---

## 4. Symbol Tables

After the data relocation table: the import table, then the export table. Each starts with a count (4 bytes LE; 2 without `SIZE32`).

### 4.1 Import Entry

```
name $00            ; NUL-terminated
```

Relocations refer to imports by zero-based index. Imports come from `.extern` (an undefined symbol that is not declared `.extern` is an assembly error).

### 4.2 Export Entry

```
name $00            ; NUL-terminated
segment   (1 byte)  ; bits 6-0: SEG_TEXT/DATA/BSS/ZP/ABSOLUTE; bit 7 ($80): weak
value     (4 bytes LE, 2 without SIZE32)   ; offset within the segment, or the value if absolute
[function attribute record, 4.3]
```

Exports come from `.global` and `.weak` (weak bit set).

### 4.3 Function Attribute Record (optional)

Follows an export when the function's `proc` carries metadata (`.func_flags`, `.zp_uses`, `.zp_clobbers`, `.zp_release`, `.reg_clobbers`, `.flag_clobbers`). cc45 emits it for every function.

```
$F9                         ; marker
flags         (1 byte)      ; FUNC_FLAG_* below
regClobbers   (1 byte)      ; bit 0=A, 1=X, 2=Y, 3=Z
flagClobbers  (1 byte)      ; bit 0=C, 1=N, 2=Z, 3=V
zpUses        (1 + 2n bytes); base-page bytes read as parameters: n, then n (first, last) address ranges
zpClobbers    (1 + 2n bytes); base-page bytes written, the same way
zpRelease     (1 + 2n bytes); base-page bytes consumed (caller need not restore), the same way
paramSize     (1 byte)      ; parameter bytes (used for thunks)
frameSize     (2 bytes LE)  ; activation record / frame size
```

The masks are the base-page addresses themselves (`$00`–`$FF`, #360), as ranges: 10 bytes with the marker, plus 2 a range. ca45 writes this record. The older `$FA` record (19 bytes) had three 32-bit masks, bit *n* = `cc45.zeroPageStart + 1 + n`, with the base not recorded (ln45 assumed `$09`, nm45 `$03`) and only 32 bytes of the page; it is still read, with ca45's default base `$03`.

| Bit | Constant | Meaning |
|-----|----------|---------|
| 0 | `FUNC_FLAG_LEAF` (`$01`) | Makes no calls |
| 1 | `FUNC_FLAG_REENTRANT` (`$02`) | Re-entrant |
| 2 | `FUNC_FLAG_ZP_CONV` (`$04`) | ZP calling convention (clear = stack) |
| 3 | `FUNC_FLAG_STATIC_ALLOC` (`$08`) | Uses a static activation record (SAC) |
| 4 | `FUNC_FLAG_ISR` (`$10`) | `__interrupt` handler |
| 5 | `FUNC_FLAG_ZERO_ALLOC` (`$20`) | SAC leaf with no locals and all-constant parameters |
| 6 | `FUNC_FLAG_RET_CARRY` (`$40`) | `__carry`: its `bool` result is the carry flag, not A (#770; `.func_flags ret_carry`) |
| 7 | `FUNC_FLAG_RET_REGS` (`$80`) | `__regs`: its struct result (1, 2 or 4 bytes) is in A, X, Y, Z, not through `__sret` (#770; `.func_flags ret_regs`) |

A record means the convention is known; exports without one are never convention-checked by the linker. The linker bridges ZP/stack mismatches in **both** directions with thunks (an error with `ln45 --no-thunks`), and rejects SAC functions that are recursive or reachable from an ISR — see [ln45](../bin/ln45.md#calling-convention-thunks).

(`$FB` was a content-flag record, flags byte, before the attribute record; no tool wrote it, the reader never understood it, and the writer no longer can. The byte stays reserved.)

---

## 5. Complete File Layout

```
+-------------------------------+
| Fixed header (41 bytes)       |  marker $01 $00, "o45", version $00, mode,
|                               |  tbase/tlen dbase/dlen bbase/blen zbase/zlen, cpu $45
+-------------------------------+
| Option records                |  terminated by $00
+-------------------------------+
| Text body                     |  tlen bytes
| Text relocation table         |  terminated by $00
+-------------------------------+
| Data body                     |  dlen bytes
| Data relocation table         |  terminated by $00
+-------------------------------+
| Import table                  |  count + NUL-terminated names
| Export table                  |  count + (name, segment, value [, $F9 record])
+-------------------------------+
| [debug sections]              |  writer API only: .debug_info/.debug_line/.debug_str,
|                               |  each as size (4 LE, incl. itself) + data; not written
|                               |  by the tools, ignored by the reader
+-------------------------------+
```

---

## 6. C++ Constants

`include/O45Types.hpp` defines the format: file markers (`O45_MARKER1/2`, `O45_MAGIC`, `O45_VERSION`, `O45_HEADER_SIZE` = 41), mode bits (`O45_MODE_*`, `O45_MODE_DEFAULT` = `SIZE32 | CPUEXT`), CPU IDs (`O45_CPU_*`), `O45Segment`, `O45_EXPORT_WEAK`, `O45RelocType` (including `R_IMM8`/`R_IMM16`), `O45_RTYPE_MASK`/`O45_RSEG_MASK`, `O45_RELOC_END`/`ESCAPE`/`SKIP`, option types (`OPT_*`, `OPT_OS_MEGA65`), `O45_FUNCATTR2_MARKER` (`$F9`, the record written), `O45_FUNCATTR_MARKER`/`O45_FUNCATTR_SIZE` (`$FA`, 19: the older record), `O45_CONTENTFLAG_MARKER`, `ZpMask` (a set of base-page addresses), `O45FuncAttr` with the `FUNC_FLAG_*` bits, `O45Section`/`O45SectRef`, `o45RelocPatchSize()`, and the IPO hint structures. `include/O45Writer.hpp` has `O45Writer`, `O45Reloc` and `O45RelocEncoder`; `include/O45Reader.hpp` has `O45File` and `O45Reader`; `include/O45Linker.hpp` has `O45RelocDecoder`.

---

## 7. Assembler Segments

| ca45 segment | `.o45` segment |
|--------------|----------------|
| `code`, `text`, `init`, any other name | `SEG_TEXT` (parts described by `OPT_SEGATTR`) |
| `data` | `SEG_DATA` |
| `bss` | `SEG_BSS` |
| `zp` | `SEG_ZP` |

Export offsets are relative to their segment (for TEXT, to the merged text body).

---

## 8. Symbol Naming (C Linkage)

C symbols carry a leading underscore: function `main` → `_main`, global `count` → `_count`. Hand-written assembly symbols are stored as written (`print`), so C code calling them must use the underscored name in the assembly (`_print`).

cc45 objects also contain:

| Symbol | Kind | Meaning |
|--------|------|---------|
| `_f__sac` | TEXT | Body of SAC function `f` after its parameter copy |
| `_f__param_x` | BSS | Static parameter slot `x` of SAC function `f` |
| `_f__ar`, `cc45.sacsize._f` | BSS, absolute | SAC function `f`'s static storage block and its size (ln45's [SAC overlay](../bin/ln45.md#sac-overlay)) |
| `cc45.zarsize.<f>`, import `<f>__zar` | absolute | Size of `f`'s base-page block; its operands are relocated against `<f>__zar` (an import ca45's `.zar` declares, #716), which ln45 defines; without the size ln45 reserves no bytes for the block and warns ([base-page blocks](../bin/ln45.md#base-page-blocks)) |
| `cc45.zc.<storage symbol>` | absolute | A candidate for the program-wide base-page plan (`ln45 --zp-plan-out`) |
| `cc45.zpvar.<sym>`, `cc45.zpinit.<sym>` | absolute, DATA | A `__zp` variable's size (ln45 defines `<sym>`) and its initial value ([`__zp` variables](../bin/ln45.md#__zp-variables)) |
| `cc45.sectsize.NAME`, `cc45.section.NAME`, `cc45.sectvar.NAME.<sym>`, `cc45.sectinit.<sym>` | weak absolute, weak absolute, absolute, DATA | A `__section`: this object's bytes of it, its address when declared, a variable's offset in the object's part, a variable's initial value ([`__section` variables](../bin/ln45.md#__section-variables)) |
| `cc45.overlay.<name>` | absolute | The object's code is in code overlay `<name>` ([Code Overlays](../bin/ln45.md#code-overlays)) |
| `cc45.unpackfmt.<N>.<line>.<file in hex>` | weak absolute (1) | A pack45 stream of format N that the file unpacks at that line (`<unpack.h>`); ln45 warns when no linked object defines `___unpack_formatN` (#666, [ln45 Diagnostics](../bin/ln45.md#diagnostics)) |
| `cc45.zpcall.<callee>` | weak absolute | A stack-mode object calls `<callee>` with the ZP convention (`__fastcall__`) |
| `cc45.stackcall.<callee>` | weak absolute | A ZP-mode object calls `<callee>` with the stack convention (a variadic function, or over 32 bytes of parameters; #1060) |
| `cc45.carrycall.<callee>` | weak absolute | The object's calls of `<callee>` read its result from the carry (its declaration is `__carry`, #770); ln45 checks them against the callee's `FUNC_FLAG_RET_CARRY` |
| `cc45.regscall.<callee>` | weak absolute | The object's calls of `<callee>` read its struct result from A, X, Y, Z (its declaration is `__regs`, #770); ln45 checks them against the callee's `FUNC_FLAG_RET_REGS` |
| `cc45.noescape.<sym>`, `cc45.nesc.<caller>.<callee>` | — | `__noescape` data kept with an overlay's code, and where its address is passed to a function (ln45's checks) |
| `cc45.mode_zp` / `cc45.mode_stack` | weak absolute (1) | Calling convention of the object (used by ln45) |
| `cc45.zeroPageStart` | weak absolute | First ZP address of the code generator (`$08`). It was the base of the older `$FA` record's masks; the `$F9` record holds addresses (4.3) |
| `cc45.align.text` / `.data` / `.bss` | weak absolute | Largest alignment in that segment (only when > 1): cc45's `_Alignas` / `aligned(N)`, ca45's `.align` |
| `cc45.icallinfo` | weak absolute | The object marks its functions' calls through pointers (below); an object without it: each label calls through any pointer |
| `cc45.icall.<f>` | absolute | `f` calls through a pointer of unknown type, or has inline asm |
| `cc45.isig.<f>.<sig>` | weak absolute | `f` calls through a prototyped pointer with parameter slots `<sig>` (`s2_4`, `v` variadic) |
| `cc45.fsig.<f>.<sig>` | weak absolute | `f`'s parameter slots, or `any` (asm callable through any pointer) |
| `cc45.bptop` | weak absolute | End of the register pool (`$30`-`$7F`) the object's instructions name (ca45, every object; `.bptop` sets it): ln45 starts the base-page blocks' area at the largest |
| `__zp_scratch`..`__zp_scratch4`, `__static_chain`, `__sp_base` | weak absolute | ZP temporaries and stack base used by the code |

---

## 9. Differences from Standard `.o65`

| Feature | `.o65` | `.o45` |
|---------|--------|--------|
| Magic | `"o65"` | `"o45"` |
| Address width | 16-bit (32-bit optional) | 32-bit (`SIZE32` always set) |
| CPU identification | `CPU_BITS` | `CPU_EXT` byte = `$45` |
| `R_LINEAR24` | — | `$60` |
| `R_LINEAR32` | `$A0` is SEG | `$A0` — 32-bit patch |
| `R_IMM8` | — | type bits `000` |
| Symbol index / counts | 2 bytes | 4 bytes |
| Weak exports | — | bit 7 of the export segment byte |
| Function attributes | — | `$F9` record after an export (`$FA`: the older one, still read) |
| Extra options | — | `$10`–`$18`, `$50` (1.5) |
| Fixed header size | 26 bytes (16-bit mode) | 41 bytes |
