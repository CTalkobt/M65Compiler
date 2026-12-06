# Link-Time Code Generation and the Base-Page Plan (#1026)

**Status:** Design for review. **Not implemented.**
**Issue:** #1026 (from #304's two-pass base-page plan, measured on astrocrash in #1013)
**Date:** 2026-12-06

This document covers two things:

- **Part A, the stopgaps.** Small changes to today's two-pass base-page plan that make it safe to use across several
  programs. These go in a v1.x release.
- **Part B, link-time code generation (LTO).** cc45 stores its IR in the `.o45` file, and ln45 generates the code
  once it sees the whole program. This removes the plan, the second compile and the base-page wrappers, and makes room
  for further whole-program decisions. This is the v2.0 work.

Part A is worth doing first, because it takes days while Part B takes weeks. Part B's first stage (B3) makes Part A
unnecessary for anyone who uses LTO, but the plan stays for anyone who doesn't.

---

## 1. Where things are now

### 1.1 The base-page blocks

- **Blocks.** A static-allocation (SAC) function that makes calls keeps its most-used variables in a base-page block
  of its own, a `.zar` of up to 16 bytes (the library uses 8), so they survive calls.
- **Candidates.** cc45 chooses each block's variables one function at a time (`IRCodeGen.cpp`, pointers first, then
  by use). It records every candidate as `cc45.zc.<storage symbol>`, a value holding the variable's size, whether it
  is a pointer, its uses, and the loads and stores through it.
- **Placement.** ln45 places the blocks in `$80`-`$F1`, above the register pool the program uses
  (`O45Linker::computeZarOverlay`). Two functions share bytes when neither reaches the other through calls.
- **Wrappers.** When a block does not fit, ln45 reaches the function through a **wrapper**
  (`generateZarWrappers`). The wrapper saves the block, calls the function, then restores the block: `11 × size + 50` bytes
  of resident code and save area per entry point, and a slower call.

### 1.2 The two-pass plan (#304)

- **Pass 1** is an ordinary build. ln45 `--zp-plan-out=FILE` picks the variables for the whole program
  (`buildZpPlan`): a greedy pass by value per byte, keeping every candidate whose block still fits wherever
  `computeZarOverlay` would place it. It writes one line per function, `fn <function> <storage symbol>...`.
- **Pass 2** compiles every file again with `cc45 -fzp-plan=FILE`. A function the plan lists takes exactly the plan's
  variables, with no 16-byte cap; a function it doesn't list keeps the local rule. Then ln45 links again.

On astrocrash this cut the wrappers from 2,293 bytes to 679 and TEXT from 10,108 bytes to 8,494. Without the plan,
#1013 step 2 no longer links at all.

### 1.3 What goes wrong

A plan describes the call graph of **one link**. Used for another program built from the same sources, it fails in
two ways:

- **Lost bytes.** The plan's blocks are sized for the first program's call graph. In the second program, functions the
  plan treats as never active together may be active together, so their bigger blocks don't fit and ln45 wraps them.
  On astrocrash, m65keys (`-DKEY_MAIL`) got 2 wrappers (`turns`, `floorf`).
- **Failed links.** When those wrappers push the program past a limit, the link fails. m65bench failed to link with
  astrocrash's plan, which raised its blocks past what its own graph could fit.

Neither cc45 nor ln45 says that the plan doesn't fit the link. astrocrash works around this with a separate pass 1 per
target (`PLAN_PRG`): a full compile and link only to make each target's plan.

Functions the plan doesn't know already fall back to the local rule, and entries for functions not in the link are
already ignored, since cc45 only looks up the functions it compiles. So the "tolerate small differences" direction in
the issue is already half there. What's missing is (a) a warning and (b) a plan that fits more than one program.

### 1.4 What exists for IR in objects

- **No bodies yet.** `O45IRSerializer` writes only summary metadata (`O45IRMetadata`), not function bodies, and its use
  in `O45WriterPhases.cpp` is commented out. It belongs to the dead "phases" code; Part B replaces it.
- **ca45 is a library.** `lib45/libca45.a` (`ca45::assemble`) already exists, for mmsim's dot-assembly.
- **Codegen happens in cc45 only.** cc45 drives `IRCodeGen` from `CodegenStage::generateAssembly`, which also runs:
  - the #607 clobber rounds;
  - SAC slot sharing (`shareSacSlots`);
  - float-copy calls (`callF32Copies`);
  - the loop-rotation trials, which assemble each candidate with ca45.

  ln45 links none of this.
- **Option records are small.** `.o45` option records hold at most 253 bytes of payload each (`lib45.md` 1.5); a
  larger table is spread over several records, as `OPT_SECTIONS` already is.

---

## 2. Part A: the stopgaps

### A1. ln45 warns when the plan doesn't fit the link

**cc45.** With `-fzp-plan`, cc45 records two things in the object:

- `cc45.zpplan` = a 32-bit hash of the plan file's contents, one per object;
- `cc45.zpplanned.<f>` = 1 for each function whose block came from the plan, not from the local rule.

Both are absolute symbols like the other `cc45.*` records, so they need no format change. Older ln45 versions ignore
them.

**ln45.** After `computeZarOverlay`, ln45 checks three things:

1. **Different plans.** Objects compiled with different plans (different `cc45.zpplan` values) get a warning naming
   one object of each.
2. **Wrapped planned functions.** A function marked `cc45.zpplanned` that ln45 still had to wrap gets this warning:
   `ln45: warning: the base-page plan does not fit this link: <f>, <g> (and N more) are wrapped (M bytes); make the
   plan with this link (--zp-plan-out), or one plan for all of them (--zp-plan-in)`.
   This is the m65keys and m65bench case, named.
3. **Stale plan.** A plan that left functions unplanned, i.e. objects compiled with a plan but with candidates
   (`cc45.zc.*`) for functions not marked `cc45.zpplanned`, gets a `-v` note only. It costs bytes, not correctness.

`-Wno-zp-plan` turns the warnings off.

### A2. One plan for several programs

`ln45 --zp-plan-in=FILE --zp-plan-out=FILE` combines the plan from a link with the plans already in the file:

- **The file keeps each program's constraints.** Under a `program <output name>` heading, it lists the call-graph
  reach between that program's planned functions and the fixed block sizes (library functions, functions without a
  plan). The `fn` lines stay as they are, so today's cc45 reads the file unchanged.
- **One greedy pass checks every program.** `buildZpPlan` runs its greedy pass once, with `fits()` checked against
  every program in the file plus the current link. A variable joins its function's block only when every program
  still fits.
- **Usage.** Run pass 1 once for each target, in any order, each adding to the same file. Then pass 2 compiles each
  object **once** for all targets. For astrocrash, the main program, m65keys and m65bench share one `zp.plan`.

Pass 1 for each target is still needed. A2 makes one plan fit them all, so `PLAN_PRG` goes away; it doesn't remove the
first pass. A program's section is replaced when it is linked again under the same output name.

### A3. Documentation

- `ln45.md` gets the new options and warnings, and the A2 workflow.
- `cc45.md` gets `-fzp-plan`'s records.
- The astrocrash Makefile change (one plan file, every target adding to it) is the test case. A small version of it
  goes into `test_linker.sh`: two programs sharing an object, a plan from one of them that wraps in the other (A1
  warns), then a combined plan with no wrapper in either.

---

## 3. Part B: link-time code generation

### B.1 Goal

When `-flto` is on, a `.o45` file also carries the module's optimized IR. ln45 `--lto` generates the code of such
objects itself, knowing the whole program:

- the call graph;
- every function's real register and flag clobbers;
- the overlays;
- the base page.

The machine code compiled with the object stays in it. Everything that doesn't use LTO (`nm45`, `objdump45`, an ln45
without `--lto`, an older ln45) uses that machine code as now.

### B.2 What stays as it is

- **The pipeline up to the IR.** The preprocessor, parser, IRBuilder and the IR optimizer (`-O` passes) run in cc45 as
  now. The IR stored is the one `CodegenStage::generateAssembly` receives.
- **Objects without IR stay machine code**: the library's hand-written `.s45`, asm objects, and objects compiled
  without `-flto`. Generated code reaches them through their attribute records (`$F9`: clobbers, convention, base-page
  use), exactly as now.
- **`c45.lib` stays machine code** at first (§B.8).
- **ln45 after code generation stays as it is.** Generated objects are ordinary in-memory `O45File`s that replace the
  IR inputs before the link begins. Layout, overlays, SAC overlay sharing, thunks, relocations, maps and debug files
  are unchanged.

### B.3 The IR record (`OPT_IR`, `$19`)

**Records.** The IR goes into a sequence of option records of type `$19`. Each record's payload is
`seq (2 bytes, little-endian)` followed by up to 251 bytes of the stream. The reader concatenates them in `seq` order.
Unknown options are already skipped, so existing readers are unaffected.

**Why in the object.** A separate `.ir45` file was considered and rejected:

- archives (`ar45`) and `--gc-inputs` work on objects;
- an object that carries its own IR can't get out of step with it.

**The stream.**

```
header:   "IR45", format version (1), cc45 build hash (the hash cc45.sum is made from), options digest
strings:  count, then each string (varint length + bytes); everything below names strings by index
options:  the codegen inputs (§B.4)
module:   ir::Module's fields (globals, initializers, string literals, sections, overlay, externs,
          zp externs, extern sizes, pure functions, volatile globals, file asm, unpack sites,
          debug globals and types, float flags...)
functions: per ir::Function every field, then its blocks; per block its label, cold, and its
          instructions: op, dest/src1/src2/args operands (kind, type, value, vreg, name), resultType,
          elemOffset, stride, callConv, regparm, tailcall, callSig, phi incoming, asmText, loc, callLoc
```

**Encoding.** Integers are LEB128 varints, with signed values zig-zag encoded. A source location is stored as a delta
from the previous one. `ir::Type` and `ir::Op` are written by their enum values; the format version changes whenever
either enum changes.

**Size.** For `test_tgi_xemu.c` the IR printed as text is 111 KB, against a 39 KB object. In binary with a string table
it should come out roughly the size of the object again. This happens only with `-flto`.

**The serializer.** The new `IRSerializer` (`include/IRSerializer.hpp`) has one function to write and one to read,
next to `IR.hpp`, so a field added to the IR fails the round-trip test (§B.9) until it is serialized.
`O45IRSerializer` and `O45IRMetadata` are deleted.

**Version mismatch.** A record from another cc45 build (a different build hash) or another format version is not
used. ln45 warns once per object (`compiled by another cc45: its machine code is linked`) and links the machine code.
Two builds of cc45 are never assumed to generate the same code from the same IR.

### B.4 What code generation reads besides the IR

`IRCodeGen` currently reads process-wide state, all of which must move into an explicit object written to the record:

- **cc45 options** passed through `CodegenStage`:
  - `zpCallMode`, `staticAlloc`, `relocMode` (always on for objects);
  - function sections, `div1Fix`, float-copy-call and its `always` mode;
  - `-Rcodegen`;
  - the `optOn(...)` switches that act after the IR: `LoopRotation` and its per-function overrides,
    `SacSlotSharing`, `FloatCopyCall`, `ZpArgs`;
  - `sizeTrial`.
- **Environment switches** read by `getenv` in `IRCodeGen.cpp`: `CC45_ZP_LOCALS_MAX`, `CC45_NO_ZP_LOCALS`,
  `CC45_NO_ZP_POINTERS`, `CC45_NO_SELFREC_SAC`, `CC45_ZP_PLAN`, `CC45_MUL_CALL`, the `CC45_NO_*` debugging
  switches, and so on. These become fields of a `CodegenOptions` struct, filled from the environment in cc45 as now.
  The record stores the struct, so an object generates the same way at link time whatever ln45's environment is.
- **Static state.** `IRCodeGen::zpPlan()` is a function-level static, and must become a member set by its caller.

This refactor (stage B1) changes no output. It's a prerequisite, and is useful by itself, because it makes the code
generator callable twice in one process.

### B.5 The back end as a library

**The library.** `lib45/libcc45cg.a` holds:

- `IRCodeGen`;
- the code from `CodegenStage::generateAssembly`: clobber rounds, loop-rotation trials, SAC slot sharing, float-copy
  calls;
- `M65Emitter`;
- the IR printer.

**Entry point.**

```cpp
std::string cc45cg::generate(const ir::Module&, const CodegenOptions&, const ProgramFacts* facts);
```

It returns ca45 assembly text. cc45 calls it with `facts == nullptr`, which is today's behaviour. ln45 calls it with
the whole-program facts (§B.6), then assembles the result with `ca45::assemble` (libca45), with the same `-O` level and
`-ffunction-sections` as cc45 would have passed.

**What ln45 links.** ln45 links both libraries. Its binary grows by about IRCodeGen's size, which is acceptable for a
host tool.

**Speed.** The loop-rotation trials in ln45 use libca45 in-process, with no temporary files or child processes. Code
generation per module is independent once the program facts are fixed, so ln45 runs modules on a thread pool
(`--lto-jobs=N`, default the number of cores).

### B.6 Whole-program facts, in stages

`ProgramFacts` grows one decision at a time. Each stage is its own PR and gets its own measurement.

**B3: base-page blocks (this issue).**

1. ln45 reads the `cc45.zc.*` candidate records it already has; the machine code compiled with the object carries
   them.
2. It runs `buildZpPlan`'s greedy choice in memory for exactly this link.
3. It hands each module its functions' chosen variables, the same `fn` lines that `-fzp-plan` gives cc45, through
   `ProgramFacts`. The code is generated with them, and `computeZarOverlay` places the resulting blocks.

The result: no plan file, no second compile, and no wrappers unless even the planned blocks can't fit.

The machine-code objects' blocks (the library's, asm files') are fixed sizes in the greedy pass, as now. This stage is
the payoff of the whole design for #1026, and needs only B1, B2 and the record.

**B4: real clobbers across files.**

- Today cc45 keeps values in registers across a call to another file's function only as far as that function's
  declared clobbers allow; otherwise it assumes the worst.
- With LTO, ln45 generates callees first (bottom-up over the call graph), then gives callers the clobbers measured.
  The #607 rounds become program-wide.

**B5: cross-module recursion under SAC.**

- #1013's self-call rule (push the static bytes still needed, pull them back) is extended to cycles between files.
  Today ln45 rejects those under SAC, and the user must add `#pragma cc45 recurse`.
- ln45 sees the cycle in the IR call graph and generates those functions with frames, or with #1013's save and
  restore, as cc45 would within a file.

**B6: calling conventions without thunks.**

- When a ZP-convention caller calls a stack-convention callee in another IR object (or the other way round), ln45
  generates the call in the callee's convention directly, instead of bridging it with a thunk.
- Objects without IR keep the thunks.

**B7: inlining across files.**

- This needs the optimizer at link time, not only codegen: the modules are merged into one `ir::Module`, small
  callees from other files are inlined, and the IR passes run again.
- File-static names must be kept apart when modules merge. Each module's statics and string-literal labels get a
  per-module prefix; IRBuilder numbers its string literals `__str_N` per file, so two files' labels collide once merged.
- This is the largest stage, and the last.

### B.7 Options and the user's view

- **cc45 `-flto`.** Writes the IR record, in addition to the machine code. The one-step build `cc45 file.c -o
  file.prg` with `-flto` passes `--lto` to its link.
- **ln45 `--lto`.** Regenerates the code of every input that has a usable IR record; inputs without one are linked as
  they are. `--lto` without any IR inputs gets a note under `-v`, not a warning.
- **`-Wl,--lto`** through cc45, for builds that link with cc45.
- **Errors.** An error raised during link-time codegen names the source file and line (from the IR's `loc`), prefixed
  `ln45: <file>:<line>:`.
- **Maps, debug files and `-g`.** These come from the generated objects, which carry `.loc` like cc45's. `ln45 -M`
  marks regenerated objects with `(lto)`.
- **`--zp-plan-out` and `-fzp-plan`** stay for builds without LTO. With `--lto` the plan from B3 is the one used, and
  objects compiled with `-fzp-plan` are regenerated without it (A1's records tell ln45 which ones).

### B.8 The library

`c45.lib` stays machine code in v2.0:

- its C members use the library's 8-byte cap and are compiled once;
- the greedy pass treats their blocks as fixed, as now.

A later option is to build `c45.lib` with `-flto` as well, so its C members' blocks join the program-wide choice. That
makes every `--lto` link regenerate the library functions it uses. Measure first.

### B.9 Testing

- **Round trip (B2's gate).** For every `src/test-resources/*.c` file and every library C file, in both conventions,
  generate assembly in two ways:
  1. directly, as now;
  2. from the IR after it has been serialized and read back.

  The two assemblies must be byte-identical. This runs in `make test` (`test_lto_roundtrip.sh`) and catches any field
  the serializer misses.
- **The runtime suite with LTO.** `test_xemu.sh` gets `LTO=1`, which builds every case with `-flto` and `--lto`.
  Before B3 the results must be identical to the normal build. From B3 on the programs differ, but must all pass. It
  runs in CI with the base page's effect reported: wrapper bytes, and TEXT size against the normal build.
- **GTE with LTO**, in both conventions.
- **astrocrash.** Its three targets with `--lto` and no plan: no wrappers, and TEXT no larger than the two-pass plan's
  8,494 bytes. This is the acceptance measurement for #1026.
- **Mixed links.** An LTO object, a non-LTO object and the library together, including an object from another cc45
  build hash, which must give the warning and its machine code.

### B.10 Stages and order

| Stage | Content | Changes output? | Size |
|---|---|---|---|
| A1 | plan mismatch warnings | no (warnings) | small |
| A2 | one plan for several programs | plan files only | small |
| B1 | `CodegenOptions`, no globals in IRCodeGen, the back end as `libcc45cg.a` | no | medium |
| B2 | `OPT_IR` record, `IRSerializer`, round-trip test, ln45 `--lto` regenerating with no facts | no | large |
| B3 | base-page blocks chosen at link time | yes (smaller programs) | medium |
| B4 | real clobbers across files | yes | medium |
| B5 | cross-module recursion under SAC | yes (links that failed now succeed) | medium |
| B6 | conventions without thunks | yes | small |
| B7 | inlining across files (merged modules, link-time IR passes) | yes | large |

**What closes #1026.** A1 and A2 can ship in a v1.x release. B1, B2 and B3 close #1026, with astrocrash as the
measurement. B4 to B7 are each a new issue in the v2.0 milestone.

---

## 4. Questions for the review

1. **Should A2 be done at all?** It still needs a pass 1 per target. If B3 is expected soon, A1 alone (the warning)
   may be enough until then.
2. **Should `--lto` be on by default** once the suites pass with it (v2.1?), or always opt-in?
3. **Should B3 take the candidates from the IR instead of from the `cc45.zc.*` records?** The records are already
   there and match what cc45 measured, so B3 can start without new analysis. The IR would let ln45 consider variables
   cc45 never made candidates, such as long-lived temporaries.
4. **What about the 16-byte cap?** Under LTO the greedy pass decides block sizes, with only the `$80`-`$F1` area as the
   limit, as `-fzp-plan` already does. Is `-fzp-locals-max` then a limit on the greedy pass, or ignored with `--lto`?
5. **Where does `ProgramFacts` live?** In `include/`, shared by cc45 and ln45, or in the back-end library's own header?
