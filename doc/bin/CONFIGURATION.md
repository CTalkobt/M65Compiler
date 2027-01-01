# MEGA65 Toolchain Configuration

This document describes the configuration files and environment variables the toolchain reads.

## Which Tools Read Configuration

| Tool | Configuration | Format |
|------|---------------|--------|
| `cc45` | `~/.config/m65/cc45.conf` | Command-line arguments, whitespace-separated, quotes allowed |
| `cp45` | `~/.config/m65/cp45.conf` | Same as cc45 (`cp45` is `cc45` under another name; the file is chosen by the program name) |
| `ca45` | `~/.config/m65/ca45.conf`, then `./.ca45rc` | One command-line argument per line |
| `asmCvt45` | `.asmCvt45rc` (or its old name `.cvtasmrc`) in the current directory or the nearest parent directory | INI sections with `key = value` (see [asmCvt45](asmCvt45.md#configuration-file-asmcvt45rc)) |
| `cl45` | `~/.config/m65/cc45-lint.yml`, then the first `.cc45-lint.yml` from the source file's directory upward | YAML subset (see [cl45](cl45.md#configuration-cc45-lintyml)); also `~/.config/m65/cl45.conf` (cc45's options, as `cc45.conf`: cl45 is cc45) |
| `al45` | `~/.config/m65/cc45-lint.yml`, then the first `.cc45-lint.yml` from the source file's directory upward | YAML subset (see [al45](al45.md#configuration-cc45-lintyml)); also `~/.config/m65/ca45.conf` and `./.ca45rc` (al45 is ca45) |
| `af45` | `~/.config/m65/cc45-lint.yml`, then the first `.cc45-lint.yml` from the file's directory upward (`--config=FILE` instead) | The style rules' `options` (see [af45](af45.md#options)); the rest is al45's |

`ln45`, `ar45`, `nm45`, `objdump45`, `basic45`, `disk45`, `pack45`, `font45`, `tune45`, `dbg45` and `deploy45` read no configuration file (`deploy45` takes its hosts, serial port and tool paths from the environment: [deploy45](deploy45.md)).

Files a tool keeps without being asked:

| Tool | File | What |
|------|------|------|
| `disk45 catalog` | `~/.disk45-catalog.db` (`$HOME/.disk45-catalog.db`; `disk45-catalog.db` in the current directory when `HOME` is not set) | The SQLite catalog every `catalog` subcommand uses unless it is given `--db <file>` (see [disk45](disk45.md#catalog-collection-indexing)) |

Configuration arguments are placed in front of the command-line arguments and parsed with them, so for options that set a value (`-O2`, `-fzpcall`/`-fno-zpcall`, ...) the command line wins because it comes later.

## cc45 / cp45: `~/.config/m65/cc45.conf`

- Lines whose first character is `#` are comments; blank lines are ignored.
- Every other line is split at spaces/tabs into arguments; `"..."` and `'...'` group text containing spaces.
- `#` later in a line is **not** a comment: `-O0  # debug` adds the arguments `#` and `debug`.
- An unknown option starting with `-` warns (*"cc45: warning: unknown option '-x' ignored"*). Any other word is taken as the input file name; the file named on the command line comes later and replaces it, so such words are silently ignored.

Example (`$HOME` is read from the environment):

```
# ~/.config/m65/cc45.conf
-O2
-fno-zpcall
-I "/opt/m65 headers"
-DDEBUG=1
```

```bash
cc45 -c main.c            # uses -O2 -fno-zpcall ...
cc45 -fzpcall -c main.c   # ZP convention: the later -fzpcall wins
```

For the options cc45 accepts see [cc45](cc45.md) (`cc45 -?`). Besides the `-O` level, single optimisations are switched with `-f<name>` / `-fno-<name>` (see [optimizations.md](../architecture/optimizations.md#optimization-switches)), e.g. a `-fno-inline-small-functions` line.

## ca45: `~/.config/m65/ca45.conf` and `.ca45rc`

- Each non-blank line, with leading/trailing whitespace removed, is **one** argument (no splitting, no quotes). Lines starting with `#` are comments.
- Order of the merged argument list: global file, `./.ca45rc` (project), environment variables (below), command line.
- `-O<n>` resets all per-pass flags for that level, so a `-P` flag only survives if it comes after the last `-O`. A `-O2` on the command line therefore cancels `-P` lines of a config file.
- Options that take a value (`-o FILE`, `-L FILE`, `-l N`, `--source-map FILE`) work with configuration files and environment variables present: all of them are merged into one argument list before it is read (`src/test/test_config.sh`).

```
# ~/.config/m65/ca45.conf
-O2
-PNoTailCall
-Woverflow
```

### ca45 per-pass flags

`-P<Name>` enables and `-PNo<Name>` disables an assembler optimisation (names are case-sensitive). `-O0` turns all of them off; `-O1`, `-O2` (default) and `-O3` turn all of them on (any other `-O` suffix, `-O4` included, is `-O2`).

| Name | Pass |
|------|------|
| `JSRRelocate` | JSR → BSR where possible |
| `TailCall` | JSR + RTS → JMP |
| `BranchInvert` | Inverted branch instead of branch over BRA |
| `JmpBra` | JMP → BRA |
| `NoOpBra` | Remove BRA to the next instruction (the whole name is tried first: `-PNoOpBra` turns this pass on, `-PNoNoOpBra` off) |
| `CmpElimination` | Remove redundant compares |
| `RedundantLoad` | Remove loads of values already in a register |
| `DeadStore` | Remove dead stores |
| `TailDedup` | Merge identical tails |
| `PreserveXSP` | Keep X holding SP across instructions |
| `SeqExtract` | Sequence extraction (repeated runs → `BSR` routines) |
| `StoreLoadPair` | Store/load pair optimisation |
| `FCmpOpt` | Float compare optimisation |
| `TSXRedundant` | Remove redundant TSX |
| `QuadMove` | Four byte loads/stores (`sta`/`stx`/`sty`/`stz`, `lda`/`ldx`/`ldy`/`ldz`) → one `stq` / `ldq` |
| `LoopRegs` | A loop's byte values (cc45's `.loop_vars`) kept in a free X, Y or Z (#827; cc45 `-fno-loop-registers`) |

ca45 also accepts `StrengthReduction`, `AlgebraicSimplify`, `TypeNarrowing`, `BranchFold`, `CSE`, `LICM`, `CopyChains` and `AddrElemFusion`, but they have no effect in the assembler. Unknown names are ignored silently.

## asmCvt45: `.asmCvt45rc`

See [asmCvt45](asmCvt45.md#configuration-file-asmcvt45rc). `asmCvt45 --init-config` writes a default file and `--show-config` prints the settings in effect.

## Environment Variables

| Variable | Tools | Description |
|----------|-------|-------------|
| `CC45_INCLUDE` | cc45, cp45, ca45 | Colon-separated include directories, searched before cc45's standard headers (`<bin>/../lib/include`, or `<bin>/../include/cc45` when installed): after the `-I` directories for cc45, before them for ca45 |
| `CC45_LIB` | ln45, cc45 | Colon-separated library directories (see [ln45](ln45.md#environment-variables)); cc45's one-step build leaves the search to ln45 when the library is not next to `bin/` |
| `CC45_TARGET` | cc45, cp45, ln45 | The machine when `--target` is not given: `mega65` (the default) or `c64` |
| `CC45_LTO_JOBS` | ln45 | Worker processes for link-time code generation (default one per core; `1`: in ln45 itself) |
| `CA45_OPTIMIZE` | ca45 | Adds `-O<value>` (after the config files, before the command line) |
| `CA45_WARNINGS` | ca45 | Warning names separated by colons or commas, each added as `-W<name>` (e.g. `overflow:underflow`) |
| `CC45_DUMP_IR` | cc45 | Non-empty and not starting with `0`: print the optimized IR module to stderr during code generation |
| `CC45_OPMARK` | cc45 | Set: a `; @op …` comment before each IR instruction's code in the assembly (see [cc45](cc45.md#environment-variables)) |
| `TMPDIR` | cc45 | Where cc45 makes its private directory of temporary files (`cc45-XXXXXX`; default `/tmp`) |
| `HOME` | cc45, cp45, cl45, ca45, al45, af45, disk45, deploy45 | Locates `~/.config/m65/` (ca45 falls back to the password database); disk45: the catalog's default database, `~/.disk45-catalog.db`; deploy45: the mega65-tools programs, looked for in `~/mega65-tools/bin/` and `~/mega65-tools/` after `PATH` |

cc45's options that are environment variables underneath (`CC45_OPT_SIZE`, `CC45_MUL_CALL`, `CC45_NO_ZP_LOCALS`, `CC45_ZP_LOCALS_MAX`, `CC45_ZP_PLAN`, `CC45_HW_STACK_FRAMES`) and the debugging switches (`CC45_NO_*`, `CA45_NO_*`, `AL45_DUMP`, `DBG45_XEMU`, `BASIC45_KEEP_TMP`, …) are listed in [cc45](cc45.md#environment-variables).

## Creating, Checking and Disabling a Configuration

```bash
mkdir -p ~/.config/m65
printf -- '-O2\n' > ~/.config/m65/cc45.conf
```

No tool prints the arguments it loaded (cl45, al45 and af45 with `-v` name the `.cc45-lint.yml` files they read: `[cl45:INFO] configuration …`). To check the effect, compare outputs with and without the file, or run with a different `HOME`:

```bash
HOME=/tmp/empty cc45 -c main.c      # no cc45.conf/ca45.conf
```

To disable a file, rename it (`mv ~/.config/m65/cc45.conf{,.off}`); for ca45 also check for a `.ca45rc` in the current directory.

## See Also

- [cc45.md](cc45.md) — C compiler
- [ca45.md](ca45.md) — Assembler
- [ln45.md](ln45.md) — Linker
- [asmCvt45.md](asmCvt45.md) — Assembler format converter
