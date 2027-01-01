# MEGA65 C Compiler Suite — Codebase Guide

**Version:** 1.8.0.dev (`include/Version.hpp`, `SUITE_VERSION`)
**Maintainer:** Craig Taylor (CTalkobt)

This file is the overview for working in the repository. The validated
reference documentation is in `doc/bin/*.md` (one page per tool) and
`doc/architecture/` (calling conventions, object format, IR, optimizations,
stdlib, opcodes). When this file and those docs disagree, the docs (checked
against the source on 2026-10-11) win — and the source wins over both.

---

## Project Overview

A toolchain for the MEGA65 (45GS02 CPU), written in C++17 with no external
dependencies (zlib for disk45's compressed images is bundled, the git submodule `third_party/zlib`; SQLite and
FUSE, both optional, only for disk45):

- **cc45** — C compiler (one input file per run; `-S`, `-c`, or a one-step build to a `.prg`)
- **cp45** — the C preprocessor (a link to cc45, selected by program name)
- **ca45** — 45GS02 assembler (flat binaries or relocatable `.o45` objects with `-c`); its
  assembler is also a C++ library, `lib45/libca45.a` (`include/ca45/ca45.hpp`: `ca45::assemble`,
  `ca45::assembleLine`, for mmsim's dot-assembly; #117), which ca45 itself links
- **ln45** — linker (`.o45` objects + `.lib` archives → PRG or flat binary)
- **ar45** — archiver for `.lib` static libraries
- **nm45** — symbol/attribute/relocation inspector for `.o45` (and ln45's `.ovd`/`.ov1` overlay files; a `.lib` is listed with `ar45 t`)
- **al45** — the assembly linter (#64, #199): a link to ca45, chosen by program name; ca45's front end, no optimizer, no
  output; rules by `mega65-*` id (`src/main/AsmLint.cpp`; those on data flow — stale flags, stack balance, declared clobbers, wasted loads and stores — `AsmLintFlow.cpp`) over the shared core (`include/Lint.hpp`: `.cc45-lint.yml`,
  `NOLINT`, text / JSON / SARIF); `doc/bin/al45.md`, plan and the C linter's in `doc/architecture/lint.md`; its style rules
  (`mega65-style-*`, off by default; the layout from the source text, `src/main/AsmStyle.cpp`, #611) are on for `make lint-lib`
- **af45** — the assembly formatter (#611): a link to ca45, chosen by program name; lays a file out as the style rules
  describe (labels at column 1, instructions after 4 spaces, trailing comments at column 29), whitespace only (the
  bytes assembled do not change); `-w`, `--check`; options from `.cc45-lint.yml`; `doc/bin/af45.md`
- **cl45** — the C linter (#199): a link to cc45, chosen by program name; cc45's front end and code generator over a
  file as it is compiled (same `-I`/`-D`/`-f`/`-O`), no output; rules on the AST as parsed, in the IRBuilder where types
  are known (`IRBuilder::lintReport`), on the unoptimized IR and on the frames (`src/main/CLint.cpp`,
  `CompilationConfig::lint`); `// NOLINT(id)`, `#pragma cc45 lint(ignore, id)`; `make lint-lib` runs both linters over
  the library (kept clean); the language server (`tools/ide/lsp-server`, `runLint`) runs cl45 and al45 on the text
  being edited (`m65.lint.enabled`); `doc/bin/cl45.md`
- **objdump45** — object/PRG/binary/`.ovd`/`.ov1` inspector and disassembler (45GS02, or 65CE02 / 6502 / 6510 with `--cpu`; a `$0801` PRG is 6510; ROM routines and I/O registers by name from `-S` symbol files, `lib/symbols/c64.sym` / `mega65.sym`; `--source`: ca45 source that assembles back to the same bytes; `--cycles[=MHZ]` (the 45GS02's at 40 MHz measured: `include/CpuCycles.hpp`), `--vice`; `--html` / `--tree` / `--json`: everything in the files as a page, a terminal tree to browse, or data (`objdump45_html.cpp`, `objdump45_tree.cpp`, #201); `-D A B`: two objects / PRGs / binaries compared by symbol (both disassemblies, relocations, moved symbols; exit 0/1/2 as cmp, `--json`; #766); also BASIC listing with `-bas`)
- **basic45** — BASIC 65 program generator (label-based source, PETSCII tokenizer, preprocessor,
  long variable names, block IF / proc, `--link` C functions, `--decompile`, `--disk`, `--emulator`;
  `--compile`: the program to machine code through cc45's IR and code generator, BASIC 65 but for the statements on the program's text (`MERGE`, `SAVE`, `LIST`…),
  `src/main/BasicCompiler.cpp`, run time `lib/stdlib_asm/basic_rt.s45` / `basic_str.s45`, #369;
  integer narrowing of whole-number float variables; `--speed`: the RAM float routines;
  `--bank=N`: arrays and string variables in bank 1, 4 or 5, `lib/stdlib_asm/basic_bank.s45` / `basic_bankx.s45`, #580;
  `proc name(a) compiled`: that proc compiled, the rest interpreted, values crossing by `POINTER`, `call f(x) to v`,
  `return <expr>`, `lib/stdlib_asm/basic_mixed.s45`, #577)
- **disk45** — CBM disk/tape/archive image utility (25 formats, FUSE mount, SQLite catalog)
- **asmCvt45** — assembler source converter between 7 dialects
- **pack45** — packs data into a stream the library's `unpack()` (`<unpack.h>`) unpacks by DMA to any 28-bit
  address, in place if loaded inside the area (`include/Pack45.hpp`, format 1; `--image`: format 2, an image in up to
  16 colours, delta + Huffman coded, decoded by `stdlib_asm/unpack2.s45`; each format's decoder linked only when the program names it, `UNPACK_FORMAT1;` / `UNPACK_FORMAT2;`, format 1 by default unless `UNPACK_EXPLICIT_FORMATS`, #666); `ln45 --pack-overlays` packs the
  overlay files with it (#345); `--best` an optimal parse; `--suggest-rate` / `--sound` turn WAV, AU, MP3
  (minimp3, `third_party/minimp3`) or MP4 (ffmpeg) into 8-bit samples at the lowest rate that keeps them
  (`src/main/PackAudio.cpp`)
- **font45** — fonts (#466): BDF, PSF, C64 charsets or hand-drawn glyphs → 8x8 text-mode charsets or
  `<font.h>` fonts (1/2/4 bpp, proportional; `font_draw_bitmap` into a bitmap anywhere), C / asm / binary
  (`src/main/Font45.cpp`, `lib/stdlib_asm/font.s45`); `make lib` makes the Hershey fonts (`third_party/hershey-fonts`)
  into `<tgi.h>` vector fonts, `lib/build/fonts/*.vfn` (installed in `lib/cc45/fonts/`, their licence's `COPYING` beside, #1286)
- **tune45** — music for the tune player (`<audio_tune.h>`): text (pfest's format) or MIDI → data;
  plays on the PC (reSIDfp, `third_party/libresidfp`), in xemu or on a MEGA65; plays a C64 `.sid` as it is (`play tune.sid`: its player run, #393); composes (`create`); filter, wave
  tables, hard restart; digi voices (`d1:`, samples on the audio DMA, hits together mixed by tune45); plays
  sampled sound as the audio DMA does (`sample`: pack45 streams, raw samples, sound files)
- **deploy45** — a program or disk image to real hardware (#145): `m65ether` / `m65serial` / `m65mount` run
  mega65-tools' `etherload`, `m65` (the JTAG adapter's serial port), `mega65_ftp`; `u64` is the Ultimate 64's
  HTTP API, built in (`src/main/deploy45_main.cpp`; `--dry-run` prints what it would do)
- **dbg45** — source-level debugger in xemu (#202): the program's debug file (`cc45 -g` / `ln45 -g`:
  `<prog>.dbg`, JSON), breakpoints by line / function, stepping, the stack, variables by type; drives
  xemu's monitor socket (needs its `k` breakpoint list: CTalkobt/xemu `cc45-dev`, which the Docker images build);
  `--dap` for VS Code (`tools/ide/vscode-extension`, debug type `cc45`)

## Architecture

### Compilation Pipeline

```
C source
  → cp45 preprocessor (integrated; #pragma cc45 … become asm(".directive"))
  → Parser → AST (constant folding, function analysis)
  → IRBuilder (IR generation, inlining, static allocation, register allocation)
  → IRCodeGen (ca45 assembly: proc/endproc, .loc, per-function metadata)
  → ca45 -c  → .o45
  → ln45 -basic (or -prg -t <base>) with c45.lib / c45_stack.lib → .prg
```

The live compiler path is **IRBuilder → IRCodeGen** (the older AST-level
`CodeGenerator` and the code only it used were removed, #92). Code from
earlier "phases" (field caching, compiler hooks, adaptive tuning,
benchmarking, DWARF output, O45Linker's analysis passes; the cross-module IPO,
bank assignment and link-time coordination classes were deleted, #59) is in
`lib45-phases.a`, which `make all` builds but no tool links — see
`doc/architecture/cross-module-optimization.md`. Code nothing calls belongs
there (a `*Phases.cpp` file for a live class's dead methods), not in the
archives the tools link.

`cc45 file.c -o file.prg` builds in one step: relocatable code, `ca45 -c`,
then `ln45 -basic` with the standard library of the calling convention
(`bin/../lib/build/` or an installed `bin/../lib/cc45/`, else `-l` via
`CC45_LIB`). The library's `crt0` member is the startup code. `-S` alone
writes a standalone assembly form with its own startup stub.

**Link-time code generation** (`doc/architecture/link-time-codegen.md`; #1051–#1056), on by default from `-O1` (`-fno-lto`; the library is built with it): cc45 keeps the
module's IR in the object (`OPT_IR`, `IRSerializer.cpp`); ln45 generates its code again with `libcc45cg.a`
(`LtoRegen.cpp`) and assembles it as `ca45 -c` does (`Ca45Object.cpp`, shared with ca45). Only a record of the same
toolchain build is used (`obj/buildid.h`, a hash of the sources). A field added to `ir::Module` or `CodegenOptions`
goes into the serializer too (`make test`'s `check_ir_serialized.py` names one missing, #1102; `test_lto.sh`: programs built both ways differ; `test_reproducible.sh`: two links, and the library with `-j1` and `-jN`, the same bytes, #1100). B3 (#1052): ln45
chooses the base-page blocks for the program (`buildZpPlan` in memory over the candidates of each object's IR,
`cc45cg::zpCandidates`: what its `cc45.zc.*` records say; `ProgramFacts`, rounds while the register pool grows), so an LTO build is byte for byte the two-pass
`--zp-plan-out` / `-fzp-plan` build; `ln45 --lto-report` (its last lines: the code generated and the time, #1104); the objects generated at once in worker processes, `fork`, and the `-Os` trials too, `CC45_LTO_JOBS=N` (1: in ln45), the base-page plan on indices (#1110: astrocrash's link 3x faster, the same bytes), `nm45 --ir`, `objdump45 --ir`. Rebuild with a full `make`:
`make bin/ln45` alone gives ln45 another build id than cc45 (every record then "from another build").

### Code Overlays (details: `doc/bin/ln45.md#code-overlays`)

A file with `#pragma cc45 overlay(name)` / `-foverlay=name` (ca45 `.overlay`)
has its code in that overlay: ln45 links all overlays to run at one region
below the stack's share (`__ovl_region`; the heap ends there; or at `--overlay-region=ADDR-END` / `SYM+SIZE`, an area
of the program's own, #685; basic45 passes the overlay options to its `--link` / `--compile` build) and writes
them to `<prog>.ov1` (on the disk as `<PROG>.OV1`, `--overlay-name`), which
crt0's `__ovl_init` loads into bank 5 (`--overlay-store`; bank 1 is BASIC's; further
ranges take what does not fit, a file per 64 KB bank: `<prog>.ov2`, …; ranges in attic
RAM `$8000000`+ hold copied overlays, loaded through `--overlay-staging` bank 5 and
copied up by DMA; `far_attic_init` leaves them out).
Calls from outside an overlay (and addresses taken) go through 6-byte
resident stubs (`jsr __ovl_calli` + id + address; 21 bytes with ln45
`--overlay-fast-stubs`) to `__ovl_call` (`lib/stdlib_asm/ovl.s45`; its loader `ovl_load.s45` unless `--overlay-no-load`, mapped parts `ovl_map.s45`, setjmp's `ovl_jmp.s45` linked only when needed; return stack `--overlay-depth`, #689), which copies the
overlay in by DMA and swaps the return address (stack layout unchanged).
Copied by default; `--overlay-map` maps a window of `$4000`-`$7FFF` to each
overlay instead (only the lower half of MAP: the KERNAL is mapped at $E000;
the program's data and BSS are below the window or above it, the heap starts above it; a program reaching the
window keeps there code that never runs while an overlay is mapped, by its relocations: none from overlay code,
the runtime, an `__interrupt` handler or a taken address, #944; `__ovl_ret` unmaps the window on returns to
resident code then, `__ovl_munmap`; the KERNAL's current map at `$011C` is kept in step). Data/BSS stay resident (but
`__noescape` constants and `#pragma cc45 noescape_strings` literals are kept
with the code: in the overlay, or a `__far` function's chunk); no
`__interrupt` in an overlay. `ln45 --far-object=NAME` makes an object's code far as `__far` code is (#914: library code over bank 0, sshterm's
known-hosts file). ln45 describes the overlays and their symbols in
`<prog>.ovd` (`include/O45OverlayFile.hpp`; never loaded), which nm45 and
objdump45 read; the `-M` map shows each overlay's bank and its symbols and
lines per overlay. Examples `examples/mega65/c/overlays` and
`examples/mega65/c/mapped_overlays` (checks MAP really runs the code in bank 5),
test `src/test-resources/overlay/`. **`__far` functions**: cc45 emits them in the
text sub-segment `far`; ln45 packs each object's `far` chunk into automatic
mapped overlays `far1`, `far2`, … (8 KB, 16 KB if a chunk needs it; per-chunk
overlay: `TextRemap::ovl`, `InputObject::ovlAt`); test `src/test-resources/far/`. **`__bank(n)`** (#69): a
variable in bank 4/5 or attic RAM (text sub-segment `bank.n`: a data overlay `bankN`, never run, its symbols
at their far addresses, reached in C as a far object through a hidden `.dword`) or a `__far` function whose
overlay is kept in bank n (`far.n`); placed by `placeOverlayStore`; test `src/test-resources/bank/`.

### Calling Conventions (details: `doc/architecture/calling-conventions.md`)

- **ZP convention** (default, `-fzpcall`, library `c45.lib`): arguments packed
  left to right into the ZP parameter block `$10`–`$2F` (`char`/`_Bool` a
  2-byte slot, `int`/pointer 2, `long` 4, `float` 5). Variadic functions and functions with
  more than 32 bytes of parameters use the stack convention instead.
  `__fastcall__` makes a single function ZP in a stack-mode file.
- **Stack convention** (`-fno-zpcall`, library `c45_stack.lib`): arguments
  pushed right to left (at least 2 bytes each); the caller removes them.
- **Static allocation (SAC)** (default; `-fno-staticalloc` disables):
  functions on no call cycle keep parameters and locals in static BSS
  (`_f__param_x`, `_f__local_N`) and have a second entry `_f__sac`. Variadic
  functions too (their `...` stays on the stack: `va_start` reads `_f__va`, set by
  the entry thunk). A function that calls itself, and is on no other cycle, keeps it when it takes no
  address of its own variables (#1013; a local only given to the self-call is copied to a static buffer for
  it, `<f>__srt_<id>`): each self-call pushes the static bytes still needed after it and
  pulls them back (`IRCodeGen::emitSelfCall`; ln45 accepts the self-call of one marked `cc45.selfrec.<f>`;
  `CC45_NO_SELFREC_SAC=1` turns it off). Functions on another call cycle within the file, `__interrupt`
  and runtime-`alloca` functions get stack frames; `#pragma cc45 recurse` forces a frame for the
  next function. ln45 rejects SAC functions on a cross-module call cycle (with LTO, those with IR get frames, #1054) and
  SAC functions reachable from an `__interrupt` handler, and overlays the
  storage (`_f__ar` blocks) of SAC functions never active at the same time
  (a call through a pointer counts as a call to every address-taken
  function with the pointer's parameter slots: cc45 `cc45.isig.<f>.<sig>` /
  `cc45.fsig.<g>.<sig>`; to every one through an unprototyped pointer, a
  cast or inline asm, `cc45.icall.<f>`; library asm vouches with
  `cc45.icallinfo`).
- **Returns**: `char` A; `int`/pointer A/X; `long` A/X/Y/Z (Q). Structs,
  unions, floats and `long long` are returned through a hidden first parameter
  `__sret` that points into the caller's storage; the callee copies the value
  there before returning, so returning a local struct by value is safe.
- **Frame pointer** `$FD/$FE`: set up only for functions that need a stack frame.
- **Mixing conventions**: ln45 checks every cross-object `JSR` against the
  callee's `.func_flags` record and generates a bridge thunk on a mismatch, in
  **either direction** (`-Wthunk` is accepted; `--no-thunks` makes a mismatch a
  "calling convention mismatch" error). Indirect calls are not bridged.
- **ZP map**: `$06` static chain, `$08`–`$0F` scratch (`__zp_scratch*`),
  `$10`–`$2F` parameters, `$30`–`$7F` register pool, `$80`–`$F1` functions'
  base-page blocks (the most used variables of SAC functions that make calls,
  up to 16 bytes (the library 8), `-fzp-locals-max=N`; ca45 `.zar`, placed by ln45 like the SAC
  overlay; `-fno-zp-locals`; a two-pass build chooses them program-wide:
  `ln45 --zp-plan-out=FILE`, then `cc45 -fzp-plan=FILE`, #304; `__zp` globals take the top of that area; an asm
  module's fixed base-page variables are kept clear with ca45 `.bpreserve lo, hi`: the area ends below it, #1075; the
  area starts at the end of the pool the program uses: ca45 exports
  `cc45.bptop` per object, `.bptop`/`.bpindex` for hand-written asm),
  `$F2`–`$F5` 32-bit temp, `$F6`–`$FC` library temps, `$FD/$FE` frame pointer.

### Relocated Base Page (the program's private zero page)

- crt0 moves the base page register (`TAB`) to `__zp_page`, a page-aligned
  256-byte block ln45 places at the end of BSS, so the program never touches
  the ROM's page 0. `__exit` sets B back to 0.
- **ROM calls** expect B=0: call sites bracket them with `jsr __bp_rom` /
  `jsr __bp_prog` (crt0). Used by `putchar`, `getchar`, `puts`
  and the float runtime (`float_rom.s45`). The KERNAL's **disk** code also
  needs the page-1 stack: `<cbm.h>` wrappers (and so `fopen`/`cbm_*` file
  I/O) call through `__rom_call` (`stdlib_asm/rom_call.s45`, linked only when
  used), which switches base page and stack.
- **Inline asm can't name a parameter portably**: `@_p_x` is a ZP slot in the
  ZP convention, `lda.sp @_p_x` only works for stack frames. `__jsr(addr, .A = v, .X -> x)`
  calls an address with registers (the values through `stdlib_asm/cbm_args.s45`'s bytes;
  a ROM address via `__rom_calli`); `<cbm.h>`'s wrappers are `__jsr` calls.
- **Interrupts**: the ROM IRQ handler saves B and sets it to 0. A C
  `__interrupt` handler saves B and switches to `__zp_page_isr` (allocated only
  when the program has an `__interrupt` function) and increments
  `__isr_depth`, so `__bp_prog` returns to the handler's page after ROM calls. It also pushes the math unit's
  inputs (`$D770`-`$D777`) and writes them back on return: the interrupted code may be in a multiply or divide (#1108).
- **Pitfalls** (ca45 warns "has no base-page mode"): instructions without a
  base-page form ignore B — `ldz $xx` (use `ldq`, or `lda`+`taz`),
  `lda/sta $xx,y`, `jmp`/`jsr ($xx)`, `phw $xx`. `.extern` ZP symbols assemble as
  absolute, so library `.s45` files define ZP temps as constants.
- `#pragma cc45 no_zp_save` / `set_bp <decimal>` affect only `-S` (standalone) output.

### CPU Stack

16-bit CPU stack by default: crt0 does `CLE` and sets SP to `__stack_top`
(`$CFFF`; bank 0 `$C000`–`$CFFF` reads as ROM in C65 mode, and crt0 maps it out for every program: the program may
reach `$CFFF`; ROM calls through `__rom_call` map it in on the page-1 stack, the bell (`CHR$(7)`) through `__chrout`,
`__basic_call` maps it in on each return to BASIC; code that runs with it mapped in is in the `init` sub-segment, below
`$C000`; ln45 warns of an `__interrupt` handler at `$C000`-`$CFFF`; `ram_c000.s45`, `chrout.s45`, #1020, #1090; ln45's
RAM top is `$D000` when crt0's `___ram_c000` is linked). `-fno-stack16` /
`#pragma cc45 no_stack16` keep the 8-bit page-1 stack (the main module then
defines `__stack_top = 0`); `-fstack-top=ADDR` / `#pragma cc45 stack_top(ADDR)`
move the top. Hand-written asm must read the stack through a pointer
(`tsx; tsy; stx $08; sty $09; lda ($08),y`), never `$0100,x`.

### Object Format

`.o45` relocatable objects (`doc/architecture/lib45.md`): segments, exports
(weak bit `$80`), imports, relocations (R_LOW/R_HIGH/R_ADDR16/R_ADDR24…),
function attribute records (`$F9`: ZP-convention, leaf, static-alloc, ISR,
zero-alloc flags; register/flag clobbers; base-page use masks as address ranges, #360; parameter and frame
sizes), line info, debug types and variables (`OPT_DEBUG_TYPES`/`OPT_DEBUG_VARS`, for a debugger) and alignment markers (`cc45.align.data/bss`). A
`.func_flags` record attaches only to the global symbol named by
`proc <name>`; ca45 warns when `.func_flags` is in an unnamed `proc`.

### Key Files and Directories

```
src/main/            all tool sources (cc45_main, Parser, IRBuilder, IRCodeGen,
                     AssemblerParser, O45Emitter, O45Linker, ln45_main, disk45, basic45…)
include/             C++ headers (IR.hpp, IRBuilder.hpp, AST.hpp, Version.hpp…)
lib/include/         C headers (stdio.h, stdlib.h, stdint.h, intwide.h, mega65.h…)
lib/stdlib/*.c       C part of the standard library (built into c45.lib/c45_stack.lib)
lib/stdlib_asm/*.s45 hand-written asm part of the library (malloc, string…)
lib/crt0*.s45        startup code (crt0_zp / crt0 = ZP / stack), crt_bssinit.s45 (never linked)
lib/build/           c45.lib (ZP), c45_zp.lib (copy), c45_stack.lib, crt0*.o45
                     (every lib/ .c/.h/.s45 starts with the SPDX line of the runtime library
                     exception, COPYING.RUNTIME, #1213: a new one too; test_licence.sh checks)
src/test-resources/  test programs (*_xemu.c runtime tests, gte/ GCC torture tests)
src/test/            test drivers (test_xemu.sh, test_cc_interop.sh, run_gte_all.sh,
                     known_failures/, known_ignore/, check_docs.py)
doc/bin/             one reference page per tool
doc/architecture/    reference docs; doc/archive and doc/architecture/bug are history
examples/            the examples: the git submodule CTalkobt/m65compiler-examples (#934)
doc/examples/        the examples with screenshots (examples/capture_screens.py)
doc/guide/           the getting-started tutorials (C, basic45, the other tools, networking; run by src/test/test_guides.py)
```

## Build System

- `make` / `make all` — build all tools (bin/). Needs a C++17 compiler and GNU make (a clear
  error at the start without them). zlib is bundled (#620): the submodule `third_party/zlib` (pinned to a
  release tag, `third_party/zlib.PROVENANCE.md`), nine of its C files built with `$(CC)` into
  `lib45/lib45-zlib.a`, which only disk45 links. An empty `third_party/zlib` (a clone without
  `--recurse-submodules`, a source archive): the system's zlib if there is one, else `make` fetches the
  submodule in a git checkout (`git submodule update --init third_party/zlib`), else an error naming both.
  `make SYSTEM_ZLIB=1` links the system's (`-lz`). What lists the tree with `git ls-files` needs
  `--recurse-submodules` (`test_distro_builds.sh`, `src/release/package.sh`), CI checkouts `submodules: true`.
  SQLite (`disk45 catalog`) and FUSE 3 (`disk45 mount`) are detected and the
  command left out without them (`HAVE_SQLITE`, `HAVE_FUSE3`; `make HAVE_SQLITE=` forces one off), as the
  summary at the start of a build says (#619)
- **`examples/` is a git submodule** (#934): CTalkobt/m65compiler-examples, pinned to the commit this tree builds
  and tests. A change to an example is a commit in that repository (push it there, a PR or straight to its main),
  then the pin moved here (`git -C examples checkout <commit>`, commit `examples`) in the PR that needs it. Each
  example's Makefile includes `examples/tools.mk`: this tree's `bin/` and `lib/` when built, else an installed
  toolchain on `PATH`. Without the submodule (`examples/tools.mk` missing) `test_examples.sh`, the forth case of
  `test_xemu.sh`, `test_debug_info.sh`'s example files, `check_docs.py`'s links into it and
  `test_distro_builds.sh`'s `DISTRO_EXAMPLES` skip, saying so. A worktree needs `git submodule update --init
  examples` (`git worktree add` does not check submodules out). No version of its own: each release `vX.Y.Z` tags
  the examples' pinned commit `vX.Y.Z` too (`doc/ref/RELEASE-STEPS.md` step 9; `v1.7.0` the first)
- `make check-deps` — what the build and the tests need, what is there, and the install command for this
  distribution (`src/deps/check_deps.sh`; the packages are `src/deps/deps_table.sh`'s, which
  `test_distro_builds.sh` installs and README.md repeats: change them there)
- `make lib` — build the standard libraries (lib/build/), a job per core (`LIB_MAKE`: `-j$(nproc)` unless the outer make
  has `-j`); an object is rebuilt when a file it read changes (cc45 / ca45 `-MD`, `-include build/*.d`) or when cc45 /
  ca45 changed what they are (`build/cc45.sum`, `ca45.sum`: hashes, rewritten only when they differ), not for every
  header
- `make test` — compiler/assembler unit tests, validation units and examples: the steps of
  `src/test/test_steps.txt` in parallel (`run_parallel.sh`, `TEST_JOBS`) and at the same time the examples
  (parallel too, `EXAMPLE_JOBS`; their output after the steps', from `build/test/examples.log`)
- `make test-xemu` — the runtime tests in xemu (`test_xemu.sh`, parallel runs: `XEMU_JOBS`)
- `make test-validation` — `bin/test_validation`, the C++ validation tests in one program (#96): a
  category per `src/test/test_validation_<x>.cpp` (and `test_segment_emission`, `test_move_fill`; `alloc`: the allocators on their own, #248),
  their checks from `src/test/test_harness.hpp`; `bin/test_validation parser linker` runs some,
  `-l` lists them, `TV_VERBOSE=1` shows the PASS lines; `make test-validation-<x>` runs one
- `make clean`, `make install` (PREFIX=/usr/local: `bin/`, `lib/cc45/`, `include/cc45/`), `make install_local`, `make man`
- `make coverage`, `make test-o45`, `make docker` (Alpine `src/Docker/Dockerfile`: `make install PREFIX=/app`, entrypoint cc45; `src/Docker/docker-aliases.sh`), `make docker-runtime` (`src/Docker/Dockerfile.runtime`: the toolchain and xemu, `m65run`; #99); the root `Dockerfile` is Ubuntu, with the source tree for `make test` and xemu for `make test-xemu`. The images' xemu is CTalkobt/xemu `cc45-dev` (pinned); the MEGA65 ROM is mounted at `/rom/MEGA65.ROM` (`doc/architecture/DOCKER.md`)
- Release archives (#621): `src/release/package.sh linux-static|native [OUTDIR]` builds and packs the `make install`
  tree as `m65compiler-<version>-<os>-<arch>.tar.gz` (`linux-static`: in an Alpine container, `-static` with musl,
  SQLite and libfuse 3 linked in) and checks it (the unpacked cc45 builds a program; its `share/cc45/lsp-server` answers an LSP
  initialize with Node.js 18+, #1210: without node a warning, under CI an error); `.github/workflows/release.yml` runs it for a tag `v*`
  (Linux x86_64 and arm64, macOS arm64) and attaches the archives and `SHA256SUMS` to the tag's release (a draft when
  new); by hand (`workflow_dispatch`) it only builds
- `make bench` — the 6502 C compiler benchmarks (c-bench-64, downloaded into `build/bench/`) in xemu, beside cc65's, llvm-mos's, Oscar64's… published results (`src/bench/run_bench.py`, `BENCH_ARGS`; `doc/architecture/benchmarks.md`, #129)
- `make bench-optimizer` — code size at `-O2` and `-O0`, both programs' results checked in xemu; `make bench-stdlib` — the
  library's critical-path functions timed in xemu with `clock_us()` (`bench_stdlib_critical.c`; #982). **Runtime tests are
  run on xemu-xmega65, never mmemu.**

The tools find headers and libraries relative to their own location, in the
build tree and in an installed one: headers `-I`, then `CC45_INCLUDE`, then
`bin/../lib/include` or `bin/../include/cc45` (#977); libraries (cc45, ln45 `-l`)
`bin/../lib/build` or `bin/../lib/cc45` (ln45 after `CC45_LIB` and `-L`).
`src/test/test_install.sh` (`make test`) installs into `build/tmp` and builds with it.

## Testing

Every test script and the library build pass an explicit `-O2` (cc45's
default level), so a personal `~/.config/m65/cc45.conf` (e.g. `-O1`) does
not change what is tested; a test's own later `-O` still wins. Use an
explicit `-O<n>` in ad-hoc test commands too.

- `make test` — unit tests; its example and library steps (`test_examples.sh`, `test_stdlib_new.sh`) run in xemu when it is there and are skipped without.
- `bash src/test/test_xemu.sh` (`make test-xemu`) — runtime tests on xemu (about 1750 pass, both conventions): each
  `*_xemu.c` writes results to `$C0C0` (01 = pass, `$AA` sentinel), built in
  both conventions. New runtime tests follow this pattern and are registered
  in `test_xemu.sh`, most as one line: `xemu_case "FAIL message" <compile_link_test
  args> -- <run_xemu_test args>` (compiled, linked and run as a background job).
  Runs go in the background (`XEMU_JOBS`) on copies of the program and its `-8`
  disk, each with an xemu preferences directory of its own (`src/test/xemu_pref.sh`:
  instances starting together race on rewriting its template file), one
  disk-using run at a time (`flock`: xemu instances using disks at once
  interfere); `XEMU_SYNC=1 run_xemu_test` for a test that reads what the program
  wrote to its disk afterwards. A new test script step (`test_steps.txt`) must
  not glob files other steps may write.
- GCC torture tests: `src/test/run_gte_all.sh` — 550 pass with the ZP
  convention, 550 with `-fno-zpcall` (GTE uses `-fsigned-default`), none
  failing. Failures that could be fixed go in `src/test/known_failures/gte.txt`
  (empty); tests not reasonable on the platform (a 32-bit `int`, too large,
  stack frames over 64 KB, `mmap`, frames ordered by depth) or of features cc45 will not implement
  (`long long` bitfields, `-finstrument-functions`) are skipped with their
  reason from `src/test/known_ignore/gte.txt`.
- `SPLIT=1` (#1095) for `test_xemu.sh` and `run_gte_all.sh` (with `LTO=0` too): each test built one function per
  file (`src/test/split_tu.py`), the results the one-file build's; `build/test/split.log` says which stayed whole and
  why (`split_tu: whole: <reason>` in a test's comment). `src/test/bench_lto.sh` (#1096): sizes with and without
  LTO; `make sanitize-test` (#1098): the tools under ASan/UBSan; `src/test/fuzz/run_csmith.sh` (#1097);
  `make fuzz-run` (#1099): the file readers fuzzed (`src/test/fuzz/fuzz.sh`), regression files in
  `src/test-resources/fuzz/<target>/` replayed by `make test`.
- `bash src/test/test_cc_interop.sh` — calling-convention interop (13 checks).
- **The C64 target** (`--target=c64`, `lib/build/c64/c64.lib`): `make test` runs it on mmemu (`mmemu-cli` on the
  `PATH`, skipped without): `test_target.sh` (the target's own checks, e.g. `test_c64_fmul.c`, the float multiply
  against the BASIC ROM's bit for bit), `test_c64.sh` (the xemu suite's programs on mmemu's C64, with a known-failures
  list), and the C64 Ultimate's dbg45, DOS and `<net.h>` steps on mmemu's `c64u`. Benchmarks:
  `python3 src/bench/run_bench.py --target c64`; compare with Oscar64 only on the same cycle harness (c-bench-64's
  published times are 5/6 of real time: its TOD runs in 60 Hz mode on a PAL C64).
- **On a real MEGA65** (optional, #782): `src/test/hw/run_xemu_hw.sh [NAME_REGEX]` runs `make test-xemu`'s cases on
  a MEGA65 over Ethernet (etherload; each test's results sent back by UDP from crt0's `___exit_hook`) and checks them
  as xemu's; `src/test/hw/README.md`. A MEGA65 differs from xemu: RAM not zero at boot, PHP pushes bit 5 as 1,
  `$D67D` reads `$00`, the raster's frame, the hardware divider's rounding, the audio DMA's `sample_valid` bit.
- **xemu runs**: `timeout 15 xemu-xmega65 -headless -besure -sleepless -prgmode 65 -prgexit -dumpmem out.mem -prg file.prg`.
  xemu exits at BASIC's `READY.`; the exit status is at `$FD/$FE` in the dump
  (0 = pass; `$FFFE` after `abort()`; `$FFFF` = `__exit` never reached).
  xemu's RAM is zero at boot: `test_bss_fill_xemu.c` uses `-fbss-fill=$FF`
  to show the BSS fill runs. So a status of 0 is also a program that never ran: `test_xemu.sh`
  and `run_gte_all.sh` also want crt0's return address from `main` at `$CFF0`-`$CFFF` or `$BFF0`-`$BFFF` (zero
  otherwise). A run that times out (never back at `READY.`) fails in `test_xemu.sh` even with its
  results written (unless named in `XEMU_TIMEOUT_OK`): a test program ends with the screen and
  channels as BASIC wants them (`SCREEN CLOSE`, `DCLOSE`).

## Configuration

Only these read configuration (`doc/bin/CONFIGURATION.md`):
- cc45/cp45: `~/.config/m65/cc45.conf` / `cp45.conf` (options before the command line; `#` comment lines)
- ca45: `~/.config/m65/ca45.conf`, `./.ca45rc`, `CA45_OPTIMIZE`, `CA45_WARNINGS`
- asmCvt45: `.asmCvt45rc` (or its old name `.cvtasmrc`)
- al45 and cl45: `~/.config/m65/cc45-lint.yml`, then `.cc45-lint.yml` searched upward from the source

ln45, ar45, nm45, objdump45, disk45, tune45 and deploy45 have no config files (deploy45: `M65_HOST`,
`M65_DEVICE`, `M65_SPEED`, `U64_HOST`, `U64_PASSWORD`, `ETHERLOAD`, `M65`, `MEGA65_FTP`). Environment:
`CC45_INCLUDE`, `CC45_LIB` (ln45 library search), `CC45_LTO_JOBS` (ln45's LTO workers), `CC45_DUMP_IR=1` (IR to stderr),
`CC45_OPMARK=1` (IR operation markers in the assembly; `src/test/opsize.py`
totals code bytes by IR operation).

## Language (details: `doc/bin/cc45.md`)

- **Types**: `char`(1), `short`/`int`(2), `long`(4), `float`/`double`/`long double`
  (CBM 40-bit, 5 bytes, computed by the BASIC 65 ROM; `+ - * /` and comparisons by RAM routines with
  `-ffast-float=1` / `-Ospeed`, `stdlib_asm/float_fast.s45`; the ROM's routines called by the library's own map switch,
  `stdlib_asm/float_map.s45`, #614), `_Bool`, `__bit` (file-scope booleans packed 8 to a byte;
  `__zp __bit` in the base page: smb/rmb/bbs), `__fixed(I, F)` (fixed point, I + F = 16 or 32; `__fixed8_8`, `__fixed16_16`; #72), pointers (2), far pointers (`T __far *p`, 4 bytes, a 28-bit address read and
  written with `[bp],z`; cc45's scalar type `"__farp T"`, `IRBuilderFar.cpp`, IR `far_load`/`far_store`; #68), near
  pointers (`T __near *p`, 1 byte, a base-page offset, `$00,x`; `"__nearp T"`, IR `near_load`/`near_store`/`near_addr`),
  structs/unions/enums/bitfields, `_Complex`, GCC vectors, `long long` /
  `int64_t` / `uint64_t` = `struct __int64`, `__int128`, `__int(N)` (64 and 128 defined;
  `__int(8/16/32)` are the native char/int/long).
- **Signedness**: plain `char`/`short`/`int`/`long` are **unsigned** unless
  declared `signed` (deliberate). `-fsigned-default` / `#pragma cc45 signed_default`
  give standard C. `<stdint.h>`'s signed types are declared `signed`.
- **Structs are packed** (`_Alignof(int) == 1`); `_Alignas` / `aligned(N)` work
  for globals, statics, SAC locals, members and struct types (not stack locals).
- **Wide integers** (`<intwide.h>`, auto-included when a unit's code names a
  64-bit or `__int(N)` type): operator-overloaded `struct __intN { char bytes[N]; }`
  with the `__intN_*` runtime; implicit conversion from/to integers, signed
  comparisons (`__intN_cmp_s`), `>>`/`/`/`%` signed too, `LL` literals keep 64
  bits. Struct methods are emitted weak so several units can include the same
  struct, and only those the unit calls.
- **Extensions**: struct methods, single inheritance, `virtual`/`final`,
  operator overloading, GCC nested functions (static chain, trampolines),
  statement expressions, computed goto, case ranges, `continue <value>` in a switch, `break N`, `repeat(N)`, `__likely`/`__unlikely`, `__noescape`, `__pure`, `__inline_var` (a local or parameter kept in instruction operands, #776), `__cpu`/`__flags`, `__bit`/`__bits`, `__jsr`/`__jsr_raw`/`__jmp`, `__section` (`#pragma section("NAME", addr)`: variables and functions placed by ln45, `--section`, cc45 `-Wl,`),
  `__dma_copy`/`__dma_fill`, `__interrupt`, `__naked`, `__regparm`, `__zp` globals
  (in the private base page, placed by ln45 at the top of `$80`–`$F1`, with ca45 `.segment "zp"` variables below them), file-scope
  `asm("...")` (module-level assembly), string encodings
  (`@"…"`, `p"…"`, `s"…"`, `a"…"`, `#pragma encoding`), GCC vector extension (`-fmax-unroll-bytes`, default 128).
- **Optimization** (`doc/architecture/optimizations.md`): `-O1`+ runs the twelve
  IR passes of `IROptimizer.cpp` (parameter narrowing, strength reduction, algebraic simplification,
  type narrowing, branch folding, CSE, LICM, loop strength reduction, copy propagation, address fusion,
  post-increment sinking, block reordering;
  `CodegenStage::optimizeIR`), then loop rotation in `generateAssembly` (#138:
  kept per function only when no larger, the file assembled both ways;
  `-frotate-loops` forces it, `-Os` turns it off); `-O2`+ adds automatic inlining
  (`-fmax-inline-ir-size`, default 11); `-O4`+ adds loop interchange (an AST
  pass, `LoopInterchange.cpp`, run by `OptimizeStage`) and loop unrolling
  (`optimizeLoopUnroll`, limited by `-fmax-unroll-bytes`). Every entry of `OptimizationCatalog`
  has `-f<name>`/`-fno-<name>`: IR passes (also per function with
  `#pragma cc45 optimize(...)`), IRBuilder switches (inline-small-functions,
  devirtualization), ca45 passes forwarded as `-P` (tail calls, branch
  inversion, jump optimization, redundant loads, dead stores, sequence
  extraction), always-on ones
  (`-fno-` warns); unimplemented names are ignored, `--future` warns.
  `-Roptir` traces the IR passes. The IR is not SSA (slot vregs are assigned
  by `store`, temps can have several definitions): passes must treat a vreg
  as constant/fixed only with exactly one definition. Validation:
  `test_iropt_xemu.c` (xemu) and `src/test/test_optimizations.sh` (`make test`).
  The `CC45_IPO`/`CC45_LTCO`/`CC45_BANK_ANALYSIS` variables do not exist.
- **Working pragmas**: `once`, `push_macro`/`pop_macro`, `weak`, `cc45 recurse`, `net_frames(n)` / `net_frames_at(n, addr)` / `net_frames_bss(n)` (`<net.h>`'s frame buffers), `net_irq_ring(n)` (`net_irq`'s ring), `http_buffers_at(addr)`, `tls_buffer_at(addr)`, `net_sockets(n, buf)` (`<net.h>`'s sockets and ring size, #883),
  `signed_default`/`unsigned_default`, `no_stack16`, `stack_top`, `stack_size`,
  `max_inline_ir_size`, `max_unroll_bytes`, `optimize(...)` (`optimize(off)` / `optimize(on)`: functions compiled as written, ca45 `.noopt_start`/`.noopt_end`), `encoding`, `overlay(name)`, `section("NAME", addr)`; `no_zp_save`/`set_bp`
  (only `-S`). Accepted without effect: `exit_rts`/`exit_halt`/`exit_brk`,
  `no_bssinit`, `heap`, `stdio`, `no_0100_stack`, `unroll`, `no_static_alloc`
  (use `recurse`), `no_striped`.
- **`__far` functions**: kept in far memory (see Code Overlays); `__far`
  on a pointer makes a far pointer; on another variable it is still reserved.
- **Reserved keywords** (parsed, no effect yet; kept for future expansion):
  `__far` on non-pointer variables (plain 16-bit access). `__striped` arrays are implemented (#767: one byte plane
  per byte of the element, `IRBuilderStriped.cpp`, IR `striped_load`/`striped_store`; no element address).
  `__attribute__((weak))` is ignored (use `#pragma weak`).

## Program Startup and Exit (crt0)

1. Save the caller's SP and flags; enable MEGA65 I/O (`$47 $53` → `$D02F`).
   Then `jsr __ramc_init` (`ram_c000.s45`: the ROM at `$C000`-`$CFFF` mapped out, RAM there, #1020, #1090).
2. Exit status at ROM `$FD/$FE` := `$FFFF`.
3. Base page → `__zp_page`; 16-bit stack at `__stack_top` (unless disabled);
   BSS filled with `__bss_fill` (DMA).
4. `jsr _init_features` (weak `rts`), then `main(argc, argv)`: crt0's weak
   `__mainargs` gives 0/NULL; when `main` takes parameters cc45 links
   `stdlib_asm/mainargs.s45`, which parses the BASIC line at `$0200`
   (`RUN ["NAME"] : [REM] a, b`; keywords need `:REM`).
5. `__exit` (from `main`'s return or `exit()`): crt0's weak `___exit_hook` (status in A:X; empty unless a
   hardware test run links `src/test/hw/xemu_hw/hw_save.s45`, #782), B = 0, status → `$FD/$FE`
   (`$FFFE` after `abort()`), restore the caller's stack, `__ramc_exit` (the ROM at `$C000` back), flags, `rts`.
   A BASIC caller reads `PEEK(253)+256*PEEK(254)`.

`__basic_call` (`stdlib_asm/basic_call.s45` with crt0's start-up; linked
only when used) runs one C function from a BASIC `SYS` (basic45
`--link` thunks set `___bc_target`): same base page / stack setup, SYS A/X/Y
as the first three parameters (`$10`, `$12`, `$14`), result A/X back to
BASIC (`RREG`); BSS is filled on the first call only.

crt0 fills BSS (with the private base page) with `__bss_fill` by a DMA fill
job after the stack setup: 0, or cc45 `-fbss-fill=V` / ln45 `--bss-fill=V`
(`$FF` finds code relying on zeroed globals). `exit()` and a return from
`main` run the `atexit` handlers (`abort`/`_exit` do not). Heap: `__bss_end` to `__stack_size` bytes below the stack top
(default 4096, so `$C000`; cc45 `-fstack-size=N` / `#pragma cc45 stack_size(N)`,
ln45 `--stack-size=N`; `__heap_start`/`__heap_end` override), initialized on
the first `malloc`. ln45 warns when a program using `malloc` leaves no room
for it (a program ending above `$C000` needs a smaller stack share).

## Standard Library (details: `doc/architecture/stdlib.md`)

stdio (printf family; `%f`/`%e`/`%g` through the weak/strong float printf, digits from the
BASIC 65 ROM's FOUT, full float range), stdlib,
string, ctype, math (ROM-backed float functions; domain/range errors set
`errno` instead of reaching the ROM), time (frame clock, RTC calendar, `strftime`, `clock_gettime`), errno, setjmp,
`inttypes.h`, `signal.h`, `locale.h`, `zlib.h` (`crc32`, `adler32`), `unistd.h` (`sleep`, `getopt`), `joystick.h` (cc65's, over `input_joy`), `mouse.h` (cc65's: a 1351 or Amiga mouse, updated from the IRQ vector or `mouse_poll`, an arrow sprite; #851), cc65's `cbm_k_` functions, `serial.h` (cc65's API on the buffered UART at `$D0E0`),
assert, alloca, conio (all of cc65's, in assembly), CBM file I/O (`cbm_load_far`: a file to any chip RAM bank), `palette.h` (all 256
entries), `seam.h` (two-byte cell screens: full-colour characters among text), stepped DMA
(`dma_copy_far_step`), a tune (song) player (`audio_tune.h`, assembly, callable
from an `__interrupt` handler; `tune45` makes its data), `intwide.h`, `mega65.h` register
overlays, `dma.h` (16-bit builtins; `dma_copy_far`/`dma_fill_far` at 28-bit
addresses), and on those far pointers (`far_ptr.h`/`far_ops.h`, an allocator
in banks 4-5 with `far_reserve`d ranges (its core assembly, `stdlib_asm/far_heap.s45`); attic RAM when the program enables
it, `far_attic_init`/`far_attic_enable`: a buddy allocator in `far_attic.c`,
power-of-two blocks aligned to their size, `far_malloc_long` over 64 KB) and
`dma_controller.h`, `rom_ram.h` (the unused C64 ROM space, `$2A000`-`$2BFFF` and `$2E000`-`$2FFFF`, as RAM: the hypervisor's `$D641` write protection lifted; `__exit` protects it again). `conio.h` has a full-colour mode (a background colour per character:
glyphs made from the font, cached in bank 4/5). `tgi.h` is cc65's TGI (320x200, 256 colours, one or two
pages of VIC-IV full-colour characters in bank 4/5; 640x200, 16 colours, nibble-colour characters; the VIC-II bitmaps (`mega65-hires`, `mega65-mcm`); the VIC-III's bitplanes (`mega65-bp320`, `bp640`, `bp320i`, `bp640i`: up to 256 colours, laid out and registered as BASIC 65's graphics kernel does, `tgi_bp.s45`, `tgi_bpsetup.c`, #656) and the
KERNAL's 40x25 / 80x50 text screens with block characters (`mega65-text-*`: the generic drivers, `tgi_gen.s45`;
`tgi_toggle_case`, `tgi_copyrect`, #645);
`stdlib/tgi*.c`, `stdlib_asm/tgi_*.s45`; images: `tgi_getimage` / `tgi_putimage` / `tgi_putimage_scaled`, vertical stripes drawn a DMA job a column, `tgi_image.s45`, #756). `sprites.h` is the VIC-IV's 8 hardware sprites
(`stdlib_asm/sprites.s45`). `bob.h` is software sprites (bobs, #756): drawn into the TGI page (`bob_blit`: DMA,
save-under or a clean copy, depth order), on the raster rewrite buffer (`bob_rrb`: GOTOX tokens and characters in
cells after the TGI screen's rows, `TGI_IOCTL_RRB`; the Y offset places them) or on the hardware sprites (`bob_hw`),
animation, collisions (`stdlib/bob*.c`, `stdlib_asm/bob_core.s45`, `bob_blit.s45`). `particle.h` is particle emitters (#757): a pool the program gives, styles as data (presets `particle_fire`, `particle_smoke`, `particle_sparks`, `particle_rain`, `particle_explosion`), a pixel each on the TGI draw page with what is under it saved, on every driver (the full-colour and 640x200 ones in `stdlib_asm/particle_core.s45`, the generic ones through `tgi_setpixel`, `stdlib/particle_draw.c`), or the program's drawing (`particle_draw_with`). `hw_raster.h` (raster interrupts: the program's `__interrupt` functions or plain
callbacks at lines beside the KERNAL's, `stdlib_asm/hw_raster.s45`), `hw_scroll.h` (fine and coarse scrolling of the
text screen, `hw_scroll.s45`), `mega65_version.h` (`$D629`-`$D635`), `event_system.h`, `mem_pool.h`, `hw_audio_mixer.h`
(the SIDs on the audio mixer), `hw_io.h` (SD card, F011 floppy, Ethernet, RTC, hypervisor DOS calls), `net.h` (TCP/IP on the Ethernet port, a socket API: UDP, TCP, DHCP, DNS, ARP, ICMP (errors to sockets and `net_ping`, `net_ping_ttl`: traceroute #881), SNTP `net_sntp` #879; receiving by interrupt into a far ring, `net_irq` #882; DHCP host name and release, the last DNS answer kept #884; #855), `vt100.h` (a VT100 / xterm terminal on the text screen through conio: characters, the cursor, erasing, bold / underline / blink / reverse and the colours; keys as a terminal sends them; #913), `crypto.h` (X25519, ChaCha20-Poly1305, SHA-256, HMAC, HKDF, SHA-512, Ed25519 verification and signing (`ed25519_public`, `ed25519_sign`, #938), random bytes from the hardware generator; #877, #912), `tls.h` (a TLS 1.3 client over a TCP socket, no certificate check; #878), `ssh.h` (an SSH-2 client: Ed25519 host keys, curve25519, chacha20-poly1305, password or Ed25519 key login (`ssh_auth_publickey`, #939), OpenSSH key files (`ssh_key_*`, #938, #1019), a shell; #912), `http.h` (an HTTP/1.1 client: redirects, chunked; https with `HTTP_HTTPS`; #880), `hw_peripherals.h`
(CPU speed, debug output; the joystick ports' detection is `input.h`'s), `rrb.h` (16-bit character rows, GOTOX tokens)
(#645). The headers once kept for the future (`#ifdef CC45_FUTURE`, no library behind them) are gone (#850).

## Known Bugs (found in the 2026-10-11 doc audit; not yet fixed unless noted)

- **ca45**: fixed (2026-10-12): expressions/literals, data directives,
  `#include`, `.org` expressions, the simulated ops (`test_ca45_simops_xemu.s45`).
- **cc45**: none known (2026-10-12).
- **ln45**: none known (2026-10-12).
- **The MEGA65's hardware divider** (mega65-core #987, every core to date; xemu models it): one low for
  a divisor of 1 and a dividend over `$88000000`. cc45 reads the dividend for a constant 1; a run-time 1
  is checked only with `-fdiv1-fix` (ca45 `.div1_fix`, the library's `__divu32_fix` …), off by default
  (#795; `test_div1_default_xemu.c`, `test_divmod_sweep_xemu.c` with the switch).
- **basic45**: fixed (2026-10-12): line links, numbering, labels, operator tokens,
  escapes, `--minify` (`test_basic45_xemu.bas`); see its Known Problems for
  the placeholder options.
- **disk45**: fixed (2026-10-12): REL files on D81/D65 (super side sector) and
  D71, a new entry in a directory sector's first slot cut the directory, D80
  remove; NIB/Zipcode are read-only (changes refused); G71
  side 2 and real (headered) NIB files decode; CMD images use the real
  D2M-DNP.TXT layout.

## Development Guidelines

- C++17, no external dependencies (except disk45's SQLite/FUSE).
- Language feature: lexer/parser (`Parser.cpp`, `AST.hpp`) → IR (`IRBuilder.cpp`,
  `IR.hpp`) → codegen (`IRCodeGen.cpp`, `M65Emitter`) → a runtime test
  `src/test-resources/test_<feature>_xemu.c` registered in `src/test/test_xemu.sh`
  (both conventions) → `doc/bin/cc45.md`.
- Constant expressions: `ConstEval` (`ConstEval.hpp`) is the one evaluator
  (the folder's literal arithmetic, static initializers, case labels, array
  sizes, enum values, bit-field widths, `_Static_assert`, `_Alignas`); a
  caller gives it a `ConstEvalContext` (sizes, alignments, enum constants).
  A folded literal's value is `ConstValue::ofLiteral(l).intValue()` (its type
  applied), not `l.value`. Unit test `src/test/test_const_eval.cpp`.
- AST passes: derive from `ASTWalker` (`AST.hpp`), which walks into every
  child node, and override only the nodes the pass acts on (call
  `ASTWalker::visit(node)` to keep walking below one); a new node type gets
  its children walked there (`src/test/test_ast_walker.cpp`).
- Stdlib function: `lib/stdlib/<f>.c` or `lib/stdlib_asm/<f>.s45`, declare in
  `lib/include/<header>.h`, rebuild with `make lib`, document in
  `doc/architecture/stdlib.md`.
- Diagnostics: every tool logs through `include/Logger.hpp` (`LOG_INFO("cc45", …)`,
  `Logger::stream(LogLevel::DEBUG)`; `-v` … `-vvvv` on stderr as `[tool:LEVEL] …`; tools
  with positional arguments `Logger::takeFlags`), never `std::cout`; the level must not
  change the output (`src/test/test_logging.sh`).
- Docs: `python3 src/test/check_docs.py` validates the doc tree layout. The tutorials in `doc/guide/` are run as
  written by `src/test/test_guides.py` (`make test`): `<!-- guide: ... -->` comments mark the files, the commands
  (their output as shown) and the xemu screens to check (`doc/guide/README.md`); a change to a tool's output can
  fail a tutorial.

## Debugging Tips

```bash
./bin/cc45 -S input.c -o input.s45       # standalone assembly (inspection)
./bin/cc45 -c input.c -o input.o45       # relocatable object
CC45_DUMP_IR=1 ./bin/cc45 -c input.c     # optimized IR on stderr
./bin/cc45 -Rcodegen -S input.c -o x.s45 # why each instruction ("; [CONST → v2(...)]")
./bin/cc45 -Ralloc -c input.c            # where each variable is placed, and why (stderr)
./bin/ca45 -c input.s45 -o input.o45
./bin/nm45 -f input.o45                  # symbols + function attributes
./bin/nm45 -r input.o45                  # relocations
./bin/objdump45 -d input.o45             # disassemble
./bin/ln45 -basic -m -o p.prg a.o45 lib/build/c45.lib   # link with a map
```

## Disk Image Utility (disk45)

25 formats chosen by extension (`doc/bin/disk45.md`; layouts per
https://ist.uwaterloo.ca/~schepers/formats.html): read/write D64, D71,
D81 (recommended), D65, D80, D82, D90/D60 (VICE's layout), X64, G64/G71 (unchanged tracks keep their
GCR), T64, ARK, ARC/SDA, LNX, P00, transparent `.gz` and `.zip` (`x.d81.zip`,
`archive.zip:member.d64`), CMD D1M/D2M/D4M/DNP (`disk.d2m:N` opens partition N, native or emulated 1541/1571/1581; native `DIR` subdirectories; `create --partitions`);
read-only NIB/NBZ, Zipcode, TAP, CVT. CBM subdirectories (`DIR/NAME` paths; disk45's own layout, not 1581 partitions), FUSE mount (subdirectories too; GEOS files as `<name>.cvt`), SQLite catalog, batch
scripts, PETSCII/ASCII filters (`-a2p`, `-p2a`). GEOS files (VLIR and
sequential) on disk images: `extract` writes and `add` takes the Convert
(CVT) form, `copy`/`convert` keep them, `create --geos`.

`disk45 sd` handles MEGA65 SD card images (`SdCardImage`): `create` lays out
MBR + FAT32 + system partition ($41) as the MEGA65's FDISK does; files are
stored contiguously (the MEGA65 mounts only unfragmented D81s), with VFAT
long names. The hypervisor reads its configuration sector from **card sector
1** (not the system partition, despite `MEGA65_System_Partition.md`);
`--onboarded` skips the first-boot onboarding. xemu needs `-defd81fromsd` to
mount the card's `MEGA65.D81`. Any disk45 command opens a disk image on a card as
`card.img:/DIR/X.D81`; `disk45 catalog build` indexes the disk images in
zips and on SD card images as `<container>:<member>`.

## References

- MEGA65 hardware: https://github.com/MEGA65/mega65-core
- CBM file and disk formats (D64, D71, D81, D80/D82, REL, G64, T64...):
  https://ist.uwaterloo.ca/~schepers/formats.html — the layouts disk45 writes
- The MEGA65 Book (BASIC 65, DOS, PETSCII/escape codes; a local copy is in
  `../refs/mega65-book.txt`, outside the repository)
- `doc/architecture/calling-conventions.md`, `lib45.md`, `ir.md`, `optimizations.md`, `opcodes.md`, `stdlib.md`
- CHANGELOG.md; the plan is the GitHub issues and their milestones (v1.8.0, v1.9.0, v1.10.0, v2.0, v2.1.0, v2.2.0, Future); ROADMAP.md is deprecated (2026-11-24)
