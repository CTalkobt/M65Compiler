# Link-Time Code Generation and the Base-Page Plan (#1026)

**Status:** Design, approved 2026-12-06 (the review's decisions in section 4). **Implemented**: A1 (#1026), B1, B2
(#1051), B3 (#1052: LTO on by default from `-O1`), B5 (#1054), B6 (#1055), B7 (#1056); B4 (#1053) closed as won't do
for now (it changed no program's code).
**Issue:** #1026 (from #304's two-pass base-page plan, measured on astrocrash in #1013)
**Date:** 2026-12-06

This document covers two things:

- **Part A, the stopgap.** ln45 warns, naming the functions, when a two-pass base-page plan doesn't fit the link it is
  used in. This goes in a v1.x release.
- **Part B, link-time code generation (LTO).** cc45 stores its IR in the `.o45` file, and ln45 generates the code
  once it sees the whole program. This removes the plan, the second compile and the base-page wrappers, and makes room
  for further whole-program decisions. This is the v2.0 work.

Part A is worth doing first, because it takes days while Part B takes weeks. Once B3 makes LTO the default, the plan
is only for builds without it (`-O0`, `-fno-lto`), and Part A's warning is what keeps those honest.

---

## 1. Where things are now

### 1.1 The base-page blocks

- **Blocks.** A static-allocation (SAC) function that makes calls keeps its most-used variables in a base-page block
  of its own, a `.zar` of up to 16 bytes (the library uses 8), so they survive calls.
- **Candidates.** cc45 chooses each block's variables one function at a time (`IRCodeGen.cpp`, pointers first, then
  by use). It records every candidate as `cc45.zc.<storage symbol>`, a value holding the variable's size, whether it
  is a pointer, its uses, and the loads and stores through it.
- **Placement.** ln45 places the blocks in `$80`-`$F1`, above the register pool the program uses and below any range
  an asm object reserves with ca45 `.bpreserve` (#1075: its variables at fixed addresses, which ln45 cannot otherwise
  see) (`O45Linker::computeZarOverlay`). Two functions share bytes when neither reaches the other through calls.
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
the issue is already half there. What's missing is a warning. (A plan that fits more than one program was considered, as "A2"; it still
needed a first pass per target and was dropped in the review: LTO replaces it.)

### 1.4 What exists for IR in objects

- **No bodies yet.** `O45IRSerializer` wrote only summary metadata (`O45IRMetadata`), not function bodies, and its use
  in `O45Writer` was commented out. It belonged to the dead "phases" code; Part B replaced it (deleted in B2's follow-up).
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
   plan with this link (--zp-plan-out), or link with LTO`.
   This is the m65keys and m65bench case, named.
3. **Stale plan.** A plan that left functions unplanned, i.e. objects compiled with a plan but with candidates
   (`cc45.zc.*`) for functions not marked `cc45.zpplanned`, gets a `-v` note only. It costs bytes, not correctness.

### A1's documentation and test

- `ln45.md` gets the new warnings (no switch to turn them off: each names a real mismatch, fixed by making the plan
  from the link or by LTO).
- `cc45.md` gets `-fzp-plan`'s records.
- `test_linker.sh`: two programs sharing an object; a plan made from one of them, used in the other, wraps a function
  there, and A1's warning names it. A plan made from the same link gives no warning.

---

## 3. Part B: link-time code generation

### B.1 Goal

A `.o45` file compiled at `-O1` or above also carries the module's optimized IR (LTO is on by default, §B.7). ln45
generates the code of such objects itself, knowing the whole program:

- the call graph;
- every function's real register and flag clobbers;
- the overlays;
- the base page.

The machine code compiled with the object stays in it. Everything that doesn't use LTO (`nm45`, `objdump45`, ln45 with
`--no-lto`, an older ln45) uses that machine code as now.

### B.2 What stays as it is

- **The pipeline up to the IR.** The preprocessor, parser, IRBuilder and the IR optimizer (`-O` passes) run in cc45 as
  now. The IR stored is the one `CodegenStage::generateAssembly` receives.
- **Objects without IR stay machine code**: the library's hand-written `.s45`, asm objects, and objects compiled
  at `-O0` or with `-fno-lto`. Generated code reaches them through their attribute records (`$F9`: clobbers, convention, base-page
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
header:   "IR45", format version (`IRSerializer.hpp`'s `FORMAT`: 9), cc45 build hash (the hash cc45.sum is made from), options digest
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
it should come out roughly the size of the object again. With LTO on by default, this is every object compiled at
`-O1` or above: objects and archives about double in size on the host. The program's size on the MEGA65 is not
affected (the record is never linked into it).

**The serializer.** The new `IRSerializer` (`include/IRSerializer.hpp`) has one function to write and one to read,
next to `IR.hpp`, so a field added to the IR fails the round-trip test (§B.9) until it is serialized. `make test` also
checks it by name (#1102): `src/test/check_ir_serialized.py` reads the members of the IR structs and of
`CodegenOptions` from their headers and wants each written and read in `IRSerializer.cpp`, or listed there as not
needed, with the reason; a test program that happens to use the field is not needed for it.
`O45IRSerializer` and `O45IRMetadata` are deleted (done, with the IPO hints they fed).

**Version mismatch.** A record from another cc45 build (a different build hash) or another format version is not
used, and the object's machine code is linked. Two builds of cc45 are never assumed to generate the same code from the
same IR. With LTO on by default this happens to anyone who rebuilds cc45 and not their objects, so it is one warning
per link, with a count (`ln45: warning: 3 objects compiled by another cc45: their machine code is linked, without
LTO`); `-v` names them.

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
the whole-program facts (§B.6), then assembles the result as `ca45 -c` does: ca45's object path is a function both
call (`ca45obj::assemble`, `src/main/Ca45Object.cpp`; libca45's public `ca45::assemble` writes only flat binaries),
with the arguments cc45 gave ca45 for the object, which the IR record keeps (as built in B2, #1051).

**What ln45 links.** ln45 links both libraries. Its binary grows by about IRCodeGen's size, which is acceptable for a
host tool.

**Speed.** The loop-rotation trials in ln45 use libca45 in-process, with no temporary files or child processes. Code
generation per module is independent once the program facts are fixed, so ln45 runs modules on a thread pool
(`--lto-jobs=N`, default the number of cores).

### B.6 Whole-program facts, in stages

`ProgramFacts` grows one decision at a time. Each stage is its own PR and gets its own measurement.

**B3: base-page blocks (this issue).**

*Status:* done (#1066, then step 1). LTO is the default. astrocrash: its three targets link with no plan and no
wrappers, each byte-identical to its own two-pass build (TEXT 9,393 bytes for the main program: the 8,494 below is
from before the game grew; without the plan it does not link).

*Step 1, as built:* the analysis is `IRCodeGen::zpCandidatesOf`, which cc45's local rule and the `cc45.zc.*` records
use; `cc45cg::zpCandidates(module, opts, rotated)` runs it over a module's IR and is what ln45 chooses from for the
objects it generates again. It needs IRCodeGen's preparation of each function (the addresses taken, the parameters
used in the parameter block, the static-allocation decision), so it runs the generator over the module, without the
program's facts. The IR record keeps the loop rotations cc45's trials kept (`Record::rotated`, format 2), so it sees
the IR the records were counted on without the trial assemblies: an LTO build stays byte for byte the two-pass plan's
(`test_lto.sh`), and a link costs one more generation of each object (astrocrash's build: 27.0 s, then 28.1 s).
Of the three improvements:
- **every value live across a call** is in: any `char`, `int` or pointer temporary live across a call is a candidate,
  not only the pointers dereferenced. The test programs are 5,966 bytes smaller (1,607,676 to 1,601,710 over 366;
  126 smaller, none larger; with the library, which is built with the rule too); astrocrash is unchanged (its area
  is full).
- **loop depth from the CFG** is not done: the choice is by bytes saved (size), and loop weights would trade size for
  speed. It would change only cc45's own rule (builds without LTO), which weighs loop blocks by their labels.
- **the value in bytes saved** already is ln45's value (uses times size, plus 10 per load or store through a
  pointer).

1. **Candidates from the IR** (decided in the review). The candidate analysis moves out of `IRCodeGen::generate` into
   a back-end function, `cc45cg::zpCandidates(const ir::Function&, const CodegenOptions&)`, which cc45's local rule
   also calls, so the two can't drift apart. ln45 runs it over the IR of every function. Compared with the
   `cc45.zc.*` records, it can:
   - consider every value live across a call, not only named locals, parameters and pointer temporaries;
   - weigh uses by the loop depth in the IR's control-flow graph, instead of guessing loops from block labels
     (`while_`, `for_`);
   - estimate each candidate's value as the bytes it saves in the code generated (an absolute access is a byte longer
     than a base-page one; a pointer in the base page saves the copy to `__zp_scratch` at each load or store through
     it).

   The `cc45.zc.*` records stay, for `--zp-plan-out` in builds without LTO.
2. **The greedy choice** of `buildZpPlan`, run in memory for exactly this link. The area is the only limit: no
   per-function cap (§4.1).
3. **Code generation with the choice.** Each module gets its functions' chosen variables through `ProgramFacts`. Its
   code is generated with them, and `computeZarOverlay` places the resulting blocks.
4. **The area, checked after generation.** The area starts where the register pool the program uses ends
   (`cc45.bptop`), which is known only once the code exists. ln45 assumes the pool's top from the objects as compiled;
   when the generated code uses more of the pool, ln45 repeats steps 2 and 3 with the real area (rounds, as the #607
   clobber rounds are). It settles because each round can only shrink the area.

The result: no plan file, no second compile, and no wrappers unless even the planned blocks can't fit.

The machine-code objects' blocks (the library's, asm files') are fixed sizes in the greedy pass, as now. This stage is
the payoff of the whole design for #1026, and needs only B1, B2 and the record.

**B4: real clobbers across files.**

*Status:* not done (#1053, closed 2027-01-01: alone it left every xemu test program and astrocrash byte-identical;
worth it only with a code-generation change that uses the clobbers).

- Today cc45 keeps values in registers across a call to another file's function only as far as that function's
  declared clobbers allow; otherwise it assumes the worst.
- With LTO, ln45 generates callees first (bottom-up over the call graph), then gives callers the clobbers measured.
  The #607 rounds become program-wide.

**B5: cross-module recursion under SAC.**

*Status:* done (#1054). After the inlining (B7) and before the base-page rounds, ln45 links the code as made once
(`O45Linker::recursiveSacFunctions`: the SAC functions `verifyStaticAllocSafety` finds on a cycle, by the call graph
it already builds, pointers counted). Those defined in an object with IR go into `ProgramFacts::frameFns`;
`cc45cg::generate` sets their `isRecurse` (a stack frame, as cc45 gives a function on a cycle within a file), their
base-page candidates are dropped, and the rounds start from that code. A function of the cycle without IR keeps the
error. Frames, not #1013's save and restore: cc45 itself uses the save and restore only for a function on no cycle but
its own, and a cycle through several functions would need each one's live bytes saved around each call in it. Test:
`test_lto.sh` (`lto_cycle`, both conventions, with and without inlining, in xemu; without IR the error, and with one
object's IR the other's functions still the error).

- #1013's self-call rule (push the static bytes still needed, pull them back) is extended to cycles between files.
  Today ln45 rejects those under SAC, and the user must add `#pragma cc45 recurse`.
- ln45 sees the cycle in the IR call graph and generates those functions with frames, or with #1013's save and
  restore, as cc45 would within a file.

**B6: calling conventions without thunks.**

*Status:* done (#1055). `ProgramFacts::zpConv` holds every function's convention (its `.func_flags`, from every input,
with IR or not), filled by ln45 after the probe link; `cc45cg::generate` sets each direct call's `callConv` from it
before the code is generated (the IR of a call is the same in both conventions; `__regparm` calls keep theirs). The
call markers (`cc45.zpcall.<f>`, `cc45.stackcall.<f>`, #1060) then tell `callNeedsThunk` the call already follows the
callee. Code is generated again when the probe link bridges a call, as well as when there are base-page blocks.
`ProgramFacts::convCalls` (the report) lists the calls the machine code bridged that the generated code makes
directly. Tests: `test_lto.sh` (`lto_conv`, both objects with IR and one without; the test programs whose plan build
has a thunk differ from it only there), `test_cc_interop.sh` Test 2c.

- When a ZP-convention caller calls a stack-convention callee in another IR object (or the other way round), ln45
  generates the call in the callee's convention directly, instead of bridging it with a thunk.
- Objects without IR keep the thunks.

**B7: inlining across files.**

*Status:* done (#1056), as **per-unit inlining** (a decision of 2026-12-07, in place of the merged module first
planned: each object keeps its own ca45 settings, overlay, sections and `-O` / `-f` options, which one merged object
could not). cc45 inlines by lowering the callee's syntax tree again (IRBuilder); ln45 has only IR, so it has an
inliner of its own on the IR (`IRInline.cpp`):

- *Which callees:* those cc45 would inline in their own file. IRBuilder records its decision in the IR
  (`Function::inlineCandidate`: `-fmax-inline-ir-size`, no inline asm, labels, static locals, weak, ...), and
  `ir::crossInlinable` adds what only another file's code cannot have: no file-static symbol or string literal of
  the callee's module, no call of itself, nothing tied to its frame (a far, banked or placed object of its file). A
  name two objects define, a weak function and a struct method are left alone. Code stays in its overlay: a callee is
  inlined only into an object of the same overlay (or resident into resident), and never out of a `--far-object`
  object. The names the copied code uses that the caller's module does not define become its externs (with what the
  callee's module knew of them: a `__zp` variable, a known size, `volatile`).
- *Into which callers:* those of an object whose record allows inlining (`CodegenOptions::linkInlineSize`: cc45's
  inlining on, `-O2`; `-fno-inline-small-functions` turns it off for the file's calls). In an `-Os` object
  (`CodegenOptions::linkInlineNoGrow`, #1086) a callee is inlined only where the object's code is no larger with it:
  ln45 generates and assembles the object's code with and without it (one callee at a time, on what those before it
  kept) and keeps the smaller. The function itself stays in the program, so a callee called from many places is
  usually not inlined there (`--lto-report`: `keep the calls of _f in main.o45 (-Os: inlined, 153 bytes more)`).
- *How:* `ir::inlineCalls` copies the callee's blocks into the caller with vregs and labels of its own. A parameter
  the callee never assigns is a copy of the argument; one it assigns is a local, stored into. Each return becomes a
  copy to the call's result and a branch to the code after the call. The new blocks are joined to the block before
  them where that is their only way in, as IRBuilder's inlining leaves the code. The copied instructions keep their
  source lines (the callee's file), with the call's line as their `callLoc`, as cc45's inlined code has.
- *Then:* the IR passes run again on the functions that took code (`ir::runPasses`, the pipeline cc45's
  `CodegenStage` runs, now shared), with the passes the caller's file had on (`CodegenOptions::irPassesOn`,
  `irUnrollBytes`). They run in a module holding only those functions, so a pass that changes a static function from
  its calls (`ConstArgs`, `ParamNarrowing`) and purity inference are left out.
- The callee stays in the program: other calls, its address, another object without IR may still need it.

`ln45 --lto-report` lists the calls inlined (`inline _f into _main`); `CC45_NO_LTO_INLINE=1` turns it off, for
comparing. Calls in the inlined code are not inlined in turn. Tests: `test_lto.sh` (`lto_inline`: what is inlined
and what is not, results in xemu in both conventions and mixed, `-fno-inline-small-functions`).

### B.7 Options and the user's view

**On by default, except at `-O0`** (decided in the review), once B3 lands; B2 lands opt-in (`-flto`), so the suites
can run both ways before the default changes.

- **cc45.** At `-O1` and above it writes the IR record, in addition to the machine code. At `-O0` it writes none:
  `-O0` means code as written, and a build that wants to debug the code it compiled gets exactly that code.
  `-fno-lto` turns the record off at any level; `-flto` at `-O0` is accepted and ignored with a warning.
- **ln45.** Regenerates the code of every input that has a usable IR record; inputs without one are linked as they
  are. `--no-lto` links every input's machine code. There is no `-O` level in ln45: whether an object carries IR is
  what decides, so a program mixing `-O0` and `-O2` objects regenerates only the `-O2` ones.
- **The one-step build** (`cc45 file.c -o file.prg`) passes `--no-lto` to its link when given `-fno-lto` (one file and
  the library gain little from it either way, but the behaviour should match the two-step build).
- **The library** is built with `-fno-lto` (§B.8).
- **What changes for everyone.** Objects double in size; every link generates code, so links get slower (estimate in
  B2: roughly cc45's codegen time for the objects linked, spread over the cores); and the code in the program is no
  longer the code `objdump45 -d file.o45` shows for that object. `ln45 -M` marks regenerated objects with `(lto)`,
  and `objdump45 -d` of the program (the PRG) shows what runs.
- **Errors.** An error raised during link-time codegen names the source file and line (from the IR's `loc`), prefixed
  `ln45: <file>:<line>:`.
- **Maps, debug files and `-g`.** These come from the generated objects, which carry `.loc` like cc45's. `ln45 -M`
  marks regenerated objects with `(lto)`.
- **`--zp-plan-out` and `-fzp-plan`** stay for builds without LTO. With LTO the plan from B3 is the one used, and
  objects compiled with `-fzp-plan` are regenerated without it (A1's records tell ln45 which ones).
- **Inspection.** The back end's own functions print what LTO knows; the tools only call them:
  - `ln45 --lto-report=FILE`: the `ProgramFacts` of the link (each function's base-page variables, with the value
    that chose each one and the blocks' places), printed by `cc45cg::printFacts`. Its last lines are the work done
    and the time it took (B.11);
  - `nm45 --ir` / `objdump45 --ir`: an object's IR record, read and printed by the back end (`ir::Printer`, as
    `CC45_DUMP_IR` prints it), and the record's header (format, cc45 build, options);
  - `CC45_DUMP_IR` stays cc45's.

### B.8 The library

`c45.lib` stays machine code in v2.0 (`lib/Makefile` passes `-fno-lto`, since the default is on):

- its C members use the library's 8-byte cap and are compiled once;
- the greedy pass treats their blocks as fixed, as now.

A later option is to build `c45.lib` with `-flto` as well, so its C members' blocks join the program-wide choice. That
makes every LTO link regenerate the library functions it uses. Measure first.

### B.9 Testing

- **Round trip (B2's gate).** For every `src/test-resources/*.c` file and every library C file, in both conventions,
  generate assembly in two ways:
  1. directly, as now;
  2. from the IR after it has been serialized and read back.

  The two assemblies must be byte-identical. This runs in `make test` (`test_lto_roundtrip.sh`) and catches any field
  the serializer misses.
- **The runtime suite both ways.** In B2, `test_xemu.sh` gets `LTO=1` (every case with `-flto`), and its results must
  be identical to the normal build. Once B3 makes LTO the default, the normal run is the LTO one and `LTO=0`
  (`-fno-lto`) is the second way; both must pass, and CI reports the base page's effect: wrapper bytes, and TEXT size
  against the build without LTO.
- **GTE both ways**, in both conventions.
- **Split one function per file (#1095).** `SPLIT=1` builds each test of `test_xemu.sh` and `run_gte_all.sh` from
  one file per function (`src/test/split_tu.py`), with LTO and with `LTO=0`, so inlining across files, cycles across
  files and calls between conventions run on the whole suite; the results must be the one-file build's. The bugs it
  found are `test_lto.sh`'s `lto_split/` cases.
- **Size (#1096).** `src/test/bench_lto.sh`: every example, xemu test program and astrocrash with and without LTO at
  `-Os` (no program larger) and `-O2` (growth over a threshold reported).
- **Sanitizers (#1098)** and **Csmith (#1097)**: `make sanitize-test`, `src/test/fuzz/run_csmith.sh`.
- **Damaged records (#1114).** `irser::validate`, run by `irser::read`, checks what the code generator assumes of
  cc45's IR (enums in range, virtual registers below `nextVreg`, branch / switch / phi labels that are blocks of the
  function, block labels unique, the operands an instruction needs, as many parameter names as types); a record that
  fails is refused. `make fuzz-run`'s `lto` target (`fuzz_lto.cpp`) runs `loadRecord` (any build), `candidates` and
  `generate` on mutated records; its regression files are in `src/test-resources/fuzz/lto/`.
- **`-O0`.** A check that an `-O0` object has no IR record and links its own machine code, beside `-O2` objects that
  are regenerated.
- **astrocrash.** Its three targets with LTO and no plan: no wrappers, and TEXT no larger than the two-pass plan's
  8,494 bytes. This is the acceptance measurement for #1026.
- **Mixed links.** An LTO object, a non-LTO object and the library together, including an object from another cc45
  build hash, which must give the warning and its machine code.
- **Reproducible output (#1100).** `test_reproducible.sh` (`make test`) compiles and links multi-file programs twice:
  the `lto_*` tests' programs in both conventions and at `-Os`, and an overlay program copied and mapped. The second
  time is in another directory, with another `TZ`, locale and `TMPDIR`. The objects, the PRG, the map, the overlay
  files and the `--lto-report` (less its time line) must be the same bytes. It also builds the library twice, into
  directories of its own, with `-j1` and with a job per core, and every library and object must match. On
  2026-12-10, astrocrash, sshterm and a 23-object game also linked to the same bytes twice.

### B.11 Link time (#1104)

LTO makes ln45 generate and assemble again every object that has IR. `--lto-report` ends with what that took:

```
# work: 45 object(s) with IR, their code generated 45 time(s) in 1 base-page round(s)
time: 12.369 s generating and assembling, 17.197 s in link-time code generation
```

The work line also counts an `-Os` object's size trials (#1086): `, 14 more to measure -Os inlining`. The time line
is the report's last, because it changes from link to link.

Measured on 2026-12-10 on a Ryzen 5 7430U, each the median of three links:

| Program | Objects with IR | LTO link | Generating and assembling | `--no-lto` | Compiling every file, serially |
|---|---|---|---|---|---|
| sshterm (example) | 1 | 0.84 s | 0.21 s | 0.16 s | |
| `test_ssh_xemu.c` | 1 | 0.33 s | 0.19 s | 0.04 s | |
| `test_tgi_xemu.c` | 1 | 0.77 s | 0.60 s | 0.03 s | |
| astrocrash, final link | 45 | 17.5 s | 12.4 s | 0.20 s\* | 8.6 s |
| astrocrash, `--zp-plan-out` link | 45 | 27.6 s | 12.9 s | 7.4 s\* | |
| a game, `-Os` | 22 | 4.6 s | 3.6 s (2.0 s of it size trials) | 0.07 s\* | 2.5 s |

\* Without LTO these programs don't fit their memory. ln45 stops at the layout error, after the same work as a link
that succeeds.

Every link took one base-page round, and generated each object's code once. A large program's LTO link takes about
twice as long as compiling all of its files one after another.

In astrocrash's link the time went to:
- regenerating the 45 objects, one after another: 12.4 s;
- the probe link that builds the base-page plan (`buildZpPlan`): 3.6 s;
- inlining across objects: 0.8 s.

#1110 made it faster, with the same bytes out:
- **The objects are generated at once, in worker processes** (`lto::generateAll`), as many as there are cores, larger
  objects first. `CC45_LTO_JOBS=N` sets the number; 1 generates them in ln45 itself. Processes (`fork`), not threads,
  because the back end and the assembler run in each as they do in cc45. Each object's bytes come back over a pipe,
  and its messages are printed in the objects' order.
- **The `-Os` size trials (#1086) of each object run in the same workers.** One object's trials don't depend on
  another's: each starts from the objects as they were before any inlining. The workers return which callees were
  kept.
- **The base-page plan checks each candidate on indices** (`buildZpPlan`'s `fitsIdx`): functions are numbers and
  reach is a bit matrix. Before, every candidate re-sorted and re-placed every block through maps keyed by name.
  The order and places are `zarOrder`'s, so the plan is the same.

Measured again on 2026-12-10, old and new ln45 on the same objects, three links each. The machine was busy with
other work (load about 17 on 12 cores), so the times are higher than the table above's. What matters is the ratio.

| Program | Before #1110 | After | After, `CC45_LTO_JOBS=1` |
|---|---|---|---|
| astrocrash, final link | 60.1 s | 20.2 s | 49.3 s |
| astrocrash, `--zp-plan-out` link | 74.3 s | 17.4 s | 44.6 s |
| the game, `-Os` | 16.1 s | 9.2 s | 14.7 s |
| sshterm, `test_ssh_xemu.c`, `test_tgi_xemu.c` (one object each) | 2.3 / 1.1 / 3.0 s | 2.3 / 1.2 / 2.2 s | |

In astrocrash's serial link, the plan's share fell from 14 s to 4 s. The PRG, overlay files, map, plan and
`--lto-report` are the same bytes as before #1110, and the same whether ln45 uses 1 worker or 12.
`test_reproducible.sh` links with 4 workers and with 1, and checks that the bytes match.

### B.10 Stages and order

| Stage | Content | Changes output? | Size |
|---|---|---|---|
| A1 | plan mismatch warnings | no (warnings) | small |
| B1 | `CodegenOptions`, no globals in IRCodeGen, the back end as `libcc45cg.a` | no | medium |
| B2 | `OPT_IR` record, `IRSerializer`, round-trip test, LTO opt-in (`-flto`) regenerating with no facts | no | large |
| B3 | base-page blocks chosen at link time from the IR; LTO on by default except `-O0` | yes (smaller programs) | medium |
| B4 | real clobbers across files (not done, #1053) | yes | medium |
| B5 | cross-module recursion under SAC | yes (links that failed now succeed) | medium |
| B6 | conventions without thunks (done, #1055) | yes | small |
| B7 | inlining across files (done, #1056: per unit, link-time IR passes) | yes | large |

**What closes #1026.** A1 can ship in a v1.x release. B1, B2 and B3 close #1026, with astrocrash as the
measurement. B4 to B7 are each a new issue in the v2.0 milestone.

---

## 4. Review decisions (2026-12-06)

1. **A2 (one plan for several programs): dropped.** It still needed a first pass per target; LTO replaces it.
2. **LTO is on by default, except at `-O0`** (§B.7).
3. **B3 analyses the IR** for its candidates, through a back-end function cc45 shares (§B.6).
4. **No block size limit under LTO**, only the area (§4.1).
5. **`ProgramFacts`** is a plain data type in `include/ProgramFacts.hpp`, so any tool can include it to dump or inspect
   it; everything done with it (computing the facts, printing them, the IR record's reading and printing) is in the
   back-end library's own functions (`cc45cg::...`), which the tools call (§B.7, *Inspection*).

### 4.1 `-fzp-locals-max` under LTO

Today a block holds at most 16 bytes (the library's 8; `-fzp-locals-max=N`), except under `-fzp-plan`, which has no
cap: the plan already fits the area. Under LTO the greedy pass chooses every block, and the area `$80`-`$F1` (114
bytes, less the `__zp` variables and the register pool above `$7F` if any) limits the blocks of functions active
together. The choices:

**(a) The cap still applies (16 by default, `-fzp-locals-max=N`).**
- Each function's block stays as small as today's; LTO only chooses *which* variables, and fits more functions into
  the area without wrappers.
- Code is smaller than without LTO, but not as small as it could be: a hot function with many pointers (astrocrash's
  orbit code) stops at 16 bytes even when the area has room.
- Least change in behaviour: the debugger, `-Ralloc` and the maps show blocks of familiar sizes, and a user's
  `-fzp-locals-max` keeps meaning what it means now.

**(b) No cap under LTO: only the area.**
- Same as today's `-fzp-plan`, which is where astrocrash's measured savings (TEXT 10,108 → 8,494 bytes) came from.
- Smallest code: the greedy pass gives bytes wherever they save most, program-wide. A function on a short call chain
  can take 40 bytes or more.
- `-fzp-locals-max` silently stops doing anything with LTO, which surprises anyone who set it (to leave the base page
  for their own `__zp` variables or hand-written assembly, say). Those users have `-fno-lto`.
- Big blocks are no risk to correctness, because ln45 knows the whole graph; the cost is only that whatever a later
  link adds (more objects, an `__interrupt` handler) shares a fuller area.

**(c) No cap by default; an explicit `-fzp-locals-max=N` is a limit for the greedy pass** (stored in the object's
`CodegenOptions`, so it applies to that file's functions); `-fno-zp-locals` still means no block.
- The default gives (b)'s code size; a file that sets a limit keeps it, so a user who reserved base-page room for
  something keeps that room.
- Costs one more option in the greedy pass and the documentation of a default that differs between LTO and non-LTO
  builds (16 without, none with).

**Decided: (b).** Every option the greedy pass honours is another state to check in it and another combination to
test; the area is the limit that matters. `-fzp-locals-max` and `-fno-zp-locals` apply only to builds without LTO.
cc45 says so once when either is given with LTO on (`cc45: warning: -fzp-locals-max has no effect with LTO (the link
chooses the blocks); -fno-lto to keep it`), so the setting is not silently lost. A program that needs base-page room
for its own use declares it (`__zp` variables, ca45 `.segment "zp"`), which the area already leaves out.
