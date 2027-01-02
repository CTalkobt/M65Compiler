# Linters: al45 (assembly) and cl45 (C)

Status: the shared core, al45 (phases 1-3; `doc/bin/al45.md`) and cl45
(phases 1-2 and `make lint-lib`; `doc/bin/cl45.md`) are implemented, and the LSP server runs both (`tools/ide/lsp-server`, `m65.lint.enabled`); al45's
style rules and the formatter af45 are implemented too (#611; `doc/bin/al45.md#style-rules`, `doc/bin/af45.md`). The assembly half was planned on 2026-10-31; the C half on
2026-11-12.

Two tools on one core:

| Tool | What it is | Parses with |
|---|---|---|
| `al45` | a symlink to ca45, chosen by program name | ca45's front end (preprocessor, `#include`, macros, pass 1); no code emitted |
| `cl45` | a symlink to cc45, chosen by program name (as `cp45` is) | cc45's front end and IR builder; no assembly emitted |

Both read `.cc45-lint.yml` (#278), report rules by stable `mega65-*` ids,
honour inline suppression and write text, JSON or SARIF.

## Shared core

`include/Lint.hpp`, `src/main/Lint*.cpp` (in `lib45`, linked by ca45 and
cc45):

- `LintRule { id, defaultSeverity, profile, summary, explanation }`, a
  registry the tools fill with their rules; `Diagnostic { file, line, col,
  severity, ruleId, message }`.
- Severities `off` / `info` / `warning` / `error`; a run exits 1 when any
  diagnostic is an error.
- **Configuration**: a YAML subset reader (no dependencies: maps, lists,
  scalars, comments, quoted strings: what #278's schema uses).
  ```yaml
  profile: cc45                      # or standalone
  c_checks:
    enabled: "mega65-*,-mega65-style-*"
    options:
      mega65-stack-frame-limit: 256
  asm_rules:
    - id: mega65-dead-store
      severity: warning
    - id: mega65-dma-trigger-order
      severity: error
      message: "DMA trigger ($D700) must be written last"
  overrides:
    mega65-flag-stale: error
  ```
  `enabled` is a clang-tidy style list: globs, `-` to remove, applied in
  order. `asm_rules` entries configure built-in rules by id (severity, an
  optional message, `options`), or, with a `pattern:`, are user-written rules
  (#765; al45's only): an id of the project's own (not `mega65-`), a message
  (`{name}` filled from the pattern's captures), a severity and a sequence of
  instructions matched by mnemonic (globs, `a|b`) and operand text (`*`,
  `{name}` captures). `Config::patternRule` reads them into `Config::patterns`
  (a malformed one is an error at its line), `Config::addPatternRules` makes them
  the engine's rules (so levels, NOLINT, the outputs are as for built-in rules),
  `asmlint::runPatterns` (`src/main/AsmLint.cpp`) matches them over the straight-line
  runs of instructions; cl45 leaves them alone, and `c_checks.pattern` is an
  error. Syntax: [al45](../bin/al45.md#user-written-rules-pattern). Rule options come
  from a top-level `options:` map, `c_checks.options` and an `asm_rules`
  entry's `options:`, all into one table keyed by option name (`Config::options`,
  read by `Engine::option`; the last read wins): cl45's `mega65-stack-frame-limit`
  and the style rules' six (`asmstyle::optionsFrom`, which checks them for al45 and af45; the list:
  [al45](../bin/al45.md#configuration-cc45-lintyml)). What the configuration names that nothing reads is a
  warning naming the file and line, the rest applied (`Config::warnings`, printed by each tool as
  `<tool>: warning: ...`; #708): an option name not in `lint::knownOptions()`, a value of a number option
  (`mega65-stack-frame-limit`) that is not a whole number (dropped: the default is used), a rule id not in
  `lint::knownRules()` (`overrides`, `asm_rules`, `--severity=`, `--disable=`), a glob matching no rule
  (`c_checks.enabled`, `--checks=`, `--disable=`). Both lists are al45's and cl45's together
  (`src/main/LintRules.cpp`, the rules' registration, in `lib45-common` with the core): one file serves
  both linters. A key the reader does not know (at the top, in
  `c_checks`, in an `asm_rules` entry) is an error naming the file and line
  (`Config::apply`, `src/main/Lint.cpp`).
- **Precedence**: inline suppression > command line (`--checks=LIST`,
  `--disable=ID[,ID]`, `--severity=ID=LEVEL`, `--profile=`; `--config=FILE`
  reads that file instead of the two below) > `./.cc45-lint.yml` (searched upward
  from the source file) > `~/.config/m65/cc45-lint.yml` > built-in defaults.
- **Suppression**: `; NOLINT`, `; NOLINT(id[,id])`, `; NOLINTNEXTLINE(id)` in
  assembly; `// NOLINT(...)`, `/* NOLINT(...) */` and
  `#pragma cc45 lint(ignore, id)` (to the end of the file, or to
  `#pragma cc45 lint(restore, id)`) in C.
- **Output**: `file:line:col: warning: message [mega65-id]` (the format of
  the tools' errors), `--format=json` (an array of diagnostics),
  `--format=sarif` (SARIF 2.1.0, one run, the rules listed with their
  summaries).
- **Fixes** (#1218): a finding's `lint::Fix` (`include/LintFix.hpp`: a description, edits by 1-based line and
  column, the end exclusive), JSON `fix`, SARIF `fixes`. The engine keeps each file's lines (`scanSuppressions`,
  `Engine::lineText`); al45's rules make the edits from them (`asmstyle::removeInstructionFix`, `removeLabelFix`,
  the layout rules' line from `asmstyle::format`); cc45's IRBuilder and constant folder, which have no text,
  pass a `lint::FixHint` (cast to a type, `signed` on a declaration) that `clint::Context::report` turns into
  edits. `src/test/test_lint_fixes.sh`.
- `--list-rules` (id, default severity, profile, summary), `--explain=ID`.

**Profiles**: `cc45` (code linked with c45.lib: the parameter block, the
library temporaries, `__bp_rom` around ROM calls, declared clobbers) or
`standalone` (flat binaries, demos: CPU and hardware rules only). The
default: `cc45` for a relocatable object (`-c`: ln45 links it with crt0
and c45.lib) and for C; `standalone` for a flat binary.

The zero-page ranges the `cc45` profile uses are the ABI's
(`calling-conventions.md` 6.1): `$08`-`$0F` scratch, `$10`-`$2F` the
parameter block, `$30`-`$7F` the register pool, `$80`-`$F1` functions'
base-page blocks, `$F2`-`$F5` the 32-bit temporary, `$F6`-`$FC` the library
temporaries, `$FD`/`$FE` the frame pointer.

## al45: assembly

Primary audience: **hand-written assembly**. cc45's output is a second
corpus, not the design target.

- **No reliance on cc45 metadata.** `proc`/`endproc`, `.func_flags`,
  `.reg_clobbers` / `.flag_clobbers` / `.zp_*`, `.loc`, `.zar`, `cc45.fp`
  enrich the analysis when present. Without `proc`, a function's entry is a
  `jsr` target, an exported label or the file's start / `.org`, and its
  extent what is reachable from the entry.
- **No reliance on ca45's optimizer.** Rules that overlap `-P` passes have
  their own analysis: the passes assume cc45's code shapes and rewrite
  rather than report; hand-written code is often assembled without them.
- **Idioms are not errors.** Falling through between routines, tail jumps,
  `bit $xxxx` to skip bytes, self-modified operands, data inline after
  `jsr`: the analysis stops there (state unknown) instead of reporting.

### Phase 1: foundation: done
`ca45_main.cpp`: program name `al45` → lint mode (`Logger::setTool("al45")`),
ca45's parsing options accepted (`-D`, `-I`, `.cpu`); the Makefile's
`bin/al45` symlink, install, man page; `doc/bin/al45.md`; a
`src/test/test_al45.sh` step with fixtures in `src/test-resources/al45/`
(each with its expected diagnostics).

### Phase 2: local rules (statements and labels, no data flow): done

| Rule | Profile | Default | What |
|---|---|---|---|
| `mega65-unreachable` | all | warning | code after `jmp`/`bra`/`rts`/`rti`/`rtn` with no label |
| `mega65-unused-label` | all | info | a local label never referenced |
| `mega65-no-bp-mode` | all | warning | `ldz $xx`, `lda/sta $xx,y`, `jmp`/`jsr ($xx)` and `($xx,x)`, `phw $xx` (no base-page form: ca45's warning as a rule) |
| `mega65-page1-stack` | all | warning | `$0100,x` stack reads under the 16-bit stack (reported in the cc45 profile, or in a file that does `cle`) |
| `mega65-dma-trigger-order` | all | warning | `$D700`/`$D705` written before the list address bytes in the same straight-line code |
| `mega65-io-personality` | standalone | info | VIC-III/IV registers written with no `$47 $53 → $D02F` knock in the file |
| `mega65-rom-call-bp` | cc45 | warning | `jsr` to `$E000`+ / KERNAL vectors not bracketed by `__bp_rom`/`__bp_prog` or `__rom_call` |
| `mega65-bp-unreserved` | cc45 | warning | a fixed base-page byte in `$80`–`$F1` (ln45's area for the functions' blocks and `__zp` variables) with no `.bpreserve` covering it (#1101) |
| `mega65-unnamed-proc-attrs` | all | warning | function attributes in an unnamed `proc` |
| `mega65-c64-cpu-port`, `mega65-c64-kernal-zp`, `mega65-c64-mega65-io` | all, cc45, all | warning | `--target=c64` (#1425): writes to `$00`/`$01`, writes to the KERNAL's zero page `$90`-`$FA`, a MEGA65 register (`$D02F`-`$D07F`, `$D600`-`$D7FF`); the rules on B, the 16-bit stack, DMA and the knock are not checked there |
| `mega65-style-*` | all | off | columns, comment spacing, naming (regexes in the config): implemented (#611; `src/main/AsmStyle.cpp`, from the source text; [al45](../bin/al45.md#style-rules)) |

### Phase 3: flow analysis: done
`src/main/AsmLintFlow.cpp`. As built: one control-flow graph over the file
(not one per function; a routine's entry matters only to
`mega65-stack-balance`); liveness of registers and flags, base-page bytes
followed in straight-line code only; a callee's attributes when it is a
proc of the file, else a call reads everything and what it changes is not
known (al45 makes no summary of its own); `mega65-flag-stale` is about
comparisons (the stale carry of `adc` / `rol` is not judged);
`--suggest-clobbers` prints registers and flags (not `.zp_clobbers`). The
plan was:

A per-flag effect table for every 45GS02 opcode (Q forms and ca45's
simulated ops included: registers and flags read and written, memory,
stack delta), per-function CFGs, backward liveness (A/X/Y/Z, flags,
base-page bytes), push/pull depth. Calls: a callee's `proc` attributes,
else al45's own summary of a routine in the file, else everything
clobbered. Rules: `mega65-zp-param-block` and `mega65-lib-temps` (cc45 profile: a
value kept in `$10`-`$2F` / `$F6`-`$FC` across a call, which may change
them; a store there alone is legitimate, so these need liveness, not a
pattern), `mega65-flag-stale`, `mega65-stack-balance`,
`mega65-dead-reg-write`, `mega65-redundant-load`, `mega65-dead-store`,
`mega65-clobber-mismatch` (with `--suggest-clobbers`). Unknown control flow
(`jmp (...)`, computed targets, self-modified operands) makes the state
unknown.

## cl45: C

Rules that need what cc45 knows (types, frames, which addresses are I/O,
the call graph of the file) and that the compiler does not already handle.

### How it runs
`cc45_main.cpp`: program name `cl45` → lint mode: cc45's options (`-I`,
`-D`, `-f...`, `-O<n>`), the whole pipeline up to the generated assembly,
nothing assembled or written. As built (`include/CLint.hpp`,
`src/main/CLint.cpp`; `CompilationConfig::lint`):

- **The AST as parsed**, before constant folding (`clint::runAST`, an
  `ASTWalker`): `mega65-io-not-volatile` on constant addresses. The AST
  carries no expression types, only what the parser read: casts keep
  `volatile` (`CastExpression::isVolatile`; a typedef's qualifiers are not
  kept, so a cast to a typedef name counts as volatile), declarations what
  they point at (`VariableDeclaration::pointeeVolatile`).
- **Where the types are known**: the IRBuilder reports the rules that need
  an expression's type itself (`IRBuilder::lintReport`, set in lint mode):
  `mega65-implicit-narrowing`, `mega65-signedness`'s `/ % >>`. The warnings
  cc45 gives that a rule covers go through `IRBuilder::lintOr` (and the
  constant folder's `plainHook`): to the rule in lint mode, to stderr as
  before otherwise.
- **The IR as the IRBuilder wrote it**, no pass run (`clint::runIR`):
  constant addresses followed through a block's temporaries and local
  slots (`mega65-dma-trigger-order`, `mega65-io-personality`), the direct
  calls (`mega65-recursion-frame`, `mega65-sac-interrupt`,
  `mega65-isr-rom-call`), `mega65-wide-arith` as a pattern (widened
  operands, a result only truncated; no known-bits analysis).
- **The frames** the code generator laid out (`IRCodeGen::frameSizes`,
  `clint::runFrames`): `mega65-stack-frame-limit`.

`clint::Context::report` drops findings in the system headers, reads a
file's `NOLINT` comments the first time something is reported in it, and
keeps one of a finding reported twice (a function can be lowered twice).
`#pragma cc45 lint(...)` is recorded by the preprocessor
(`Preprocessor::lintPragmas`) and leaves no trace in the compiled file.

### Rules

The "Needs" column is where the rule is checked, as built (above).

| Rule | Default | Needs | What |
|---|---|---|---|
| `mega65-dma-trigger-order` | warning | IR | a store to `$D700`/`$D705` before the list address bytes (`$D701`/`$D702`/`$D704`) in the same block |
| `mega65-io-not-volatile` | warning | AST | an access to `$D000`-`$DFFF` (a constant address cast to a pointer, or a `mega65.h` register) through a non-`volatile` pointer |
| `mega65-io-personality` | info (standalone) | IR | VIC-III/IV registers written with no knock (crt0 does it for linked programs) |
| `mega65-isr-rom-call` | warning (cc45) | IR call graph | an `__interrupt` handler, or a function only it reaches, calling the ROM / KERNAL (`<cbm.h>` wrappers, `__jsr` to `$E000`+) |
| `mega65-stack-frame-limit` | warning | frames | a stack frame larger than `mega65-stack-frame-limit` (default 256) |
| `mega65-recursion-frame` | info | IR call graph, after code generation | a function on a call cycle that gets a stack frame instead of static allocation (one that only calls itself may keep it, #1013) |
| `mega65-sac-interrupt` | warning (cc45) | IR call graph | a static-allocation function reachable from an `__interrupt` handler in the same file (ln45 rejects it at link time) |
| `mega65-narrow-param` | info | IRBuilder | an `int` parameter that every call passes 0-255 (cc45's note, through `lintOr`) |
| `mega65-wide-arith` | info | IR pattern | `long` arithmetic whose operands and result fit 16 bits |
| `mega65-signedness` | warning | IRBuilder, constant folder | a plain (unsigned) `int`/`char` compared with a negative constant or assigned one (`char c = -1` is 255), a division or `>>` whose result differs from standard C's |
| `mega65-c64-cpu-port`, `mega65-c64-kernal-zp`, `mega65-c64-mega65-io` | warning | IR | `--target=c64` (#1425): as al45's, on constant addresses; `mega65-dma-trigger-order` and `mega65-io-personality` not checked |
| `mega65-c64-far-no-reu` | info (cc45) | IR | `--target=c64`: far memory in main's file with no `reu_init` call |
| `mega65-implicit-narrowing` | info | IRBuilder | a wider value assigned to a narrower integer without a cast |
| `mega65-unpack-format` | warning (cc45) | AST (`UnpackFormats.cpp`), the file's `asm` | in the file with `main()`, a pack45 stream whose format byte is visible (an array initialized in the file, `#embed` too; `load_unpack` of a name whose file is beside the source or in a `-I` directory) unpacked with no decoder of that format named (`UNPACK_FORMAT1` / `UNPACK_FORMAT2`, #666). cc45 records the same streams in the object (`cc45.unpackfmt.*`) and ln45 checks the whole program |

### Not planned
- Calling-convention mismatches: ln45 checks every cross-object `JSR` and
  bridges either direction (`--no-thunks`: an error).
- Register pressure, strength reduction, unrolling, peephole suggestions:
  the optimizer's work; as advice mostly noise.
- ZP save/restore advice: cc45 places base-page variables itself.
- C-to-assembly mapping: `objdump45 --source` / `--html`, `-S` with `.loc`.

### Phases
1. Done: the `cl45` symlink and lint mode on the shared core; the rules
   `dma-trigger-order`, `io-not-volatile`, `signedness` and
   `implicit-narrowing`; `doc/bin/cl45.md`; `src/test/test_cl45.sh` with
   fixtures in `src/test-resources/cl45/`.
2. Done: the IR rules (`stack-frame-limit`, `recursion-frame`, `sac-interrupt`,
   `isr-rom-call`, `narrow-param`, `wide-arith`).
3. Done: `make lint-lib` over the library's C and assembly; the LSP server
   (`tools/ide/lsp-server`) runs both linters on the text being edited
   (`<tool> --format=json <file>`, no other option; `src/diagnostics/runTool.ts`,
   `runLint`): the rule is the diagnostic's code, the source `cl45` / `al45`; a finding's fix is the
   diagnostic's `data` and a quick fix (`textDocument/codeAction`, #1218).
   Settings `m65.lint.enabled` (on by default), `m65.cl45Path`, `m65.al45Path`
   (else the linters beside cc45 and ca45).

## Acceptance
- The library lints clean at default severities; each suppression in it
  has a reason.
- Every rule has a positive and a negative fixture; al45's include a
  hand-written-style fixture without `proc` or attributes.
- Output does not change with `-v` levels (`test_logging.sh`).

## Out of scope
Cross-file analysis (ln45's), value tracking beyond "same as" for redundant
loads. (The formatter, `af45`, was out of scope here; #611 added it, on the style rules' options.)
