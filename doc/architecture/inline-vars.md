# Variables in instruction operands (#776)

Design notes for keeping a variable in the operand of the instruction that
reads it, the hand-coder's self-modifying trick: a byte in an immediate
(`cmp #n`, its `n` stored into the instruction), or a pointer in the address
of an indexed instruction (`lda $nnnn,x`, its `$nnnn` stored there). Status:
done (v2.0): steps 1 (pointers indexed in loops), 2 (bytes in immediates) and
3 (`__inline_var`, the budgets, the tests), and `cp<R> #n` for `t<R>a / cmp #n`. The user's view: [cc45.md](../bin/cc45.md#pointers-in-instruction-operands--finline-vars).

## Decisions (2026-12-20)

- **Automatic, with an opt-out.** cc45 and ca45 choose the variables
  themselves in the functions where it is safe; `-fno-inline-vars` and
  `#pragma cc45 optimize(no-inline-vars)` turn it off.
- **`__inline_var`** on a local asks for it where the optimizer would not
  choose it (for example with `-Os`), and is a warning where it cannot be
  done, naming why.

## Decisions (2026-12-21, step 3)

- **`__inline_var` against the switches**: the mark wins over what only the
  level decides (`-Os`: InlineVars off) and over the optimizer's
  heuristics; an explicit `-fno-inline-vars` (cc45 tells it from `-Os`'s own
  off: `CodegenOptions::askedVars`), `#pragma cc45 optimize(no-inline-vars)`,
  `optimize(off)` and `-O0` turn it off too, each with the warning. Only the
  marked variables: at `-Os` the loop is not marked `inline`; cc45 lists the
  marked bytes after `asked` (`.loop_vars N, $30, ..., asked, $14, k`) and
  ca45 patches those, where code size comes first too, and warns at the loop
  where it cannot (the directive is then cut before `asked`, so the later
  rounds, finding the code rewritten, stay quiet).
- **Where the warnings come from**: the front end for what the declaration
  says (not a local, not a byte or pointer, volatile); the code generator for
  the function and the variable's uses (`IRCodeGen::askedVarsWhyNot`, its
  warnings returned in `cc45cg::Result`, shown by cc45, not by ln45's
  link-time generation); ca45 for what only the loop's final code shows. A
  byte in a register is not warned of (faster still).
- **The stack convention's bytes**: a parameter (or a local the pool has no
  room for) lives in the function's static block, `_f__param_k`; an
  `__inline_var` one is listed by its symbol and ca45 patches the reads that
  name it alone. The static block is the function's own (static allocation)
  and the loop makes no call, so nothing else writes it while the loop runs.
  ca45 no longer counts data in the code (the stack convention's `__sac_args`
  list) as a jump through a pointer, so those loops get immediates at all.
- **Not inlined**: a function with an `__inline_var` keeps its own code.
- **Budgets**: a cycles budget (a block's too, `exact` too) allows it; only
  `bytes` / `total_bytes` keep it out. The check already reads the final
  bytes, so a patched instruction is counted as what it is (`adc #` 2, `lda
  abs,x` 5); at 40 MHz a page crossing adds no cycle, so the count holds
  wherever the pointer points.

## Where it is safe

Only a function whose code and variables are its own while it runs:

- static allocation (SAC): not recursive, not on a call cycle; not an
  `__interrupt` handler, not `__naked`;
- code in RAM that stays put while the function runs: not `__far` or
  `__bank(n)`, not compiled into a copied overlay (`-foverlay`, `#pragma cc45
  overlay`: a call to another overlay of its region copies its image back in
  on the return, losing the stored values). Mapped overlays run where they
  are kept, so an object ln45 moves there (`--far-object`) keeps them;
- no `bytes` or `total_bytes` budget on the function or on a block in it
  (the stores on entry make the code larger; a `cycles` budget counts them);
- no register arguments live on entry (`__regparm`), so the stores that set
  the operands up may use A;
- not with `-O0` or `#pragma cc45 optimize(off)`.

ca45 already leaves an instruction that a store in the file writes into as
written (`sta lbl+1`, #394): no pass moves it, removes it, or assumes what it
loads. The rewrite runs after every other pass, so none of them sees the
immediate as a constant.

## What it gains (measured on cc45's code, 2026-12-20)

Cycles as `objdump45 --cycles` counts them (the table budgets use):
`lda #n` 2, `lda zp` 4, `lda abs` 5, `lda (zp),y` 7, `lda abs,y` / `abs,x`
5; `sta (zp),y` 6, `sta abs,y` 4; `cmp #n` 2, `cmp zp` 4. A pointer in the
operand saves 2 cycles on each access, a byte in an immediate 2 on each
read.

- **A pointer walked by an index** (`d[i]`, `s[i]`): with the pointer in the
  operand of `lda $nnnn,x` the index can be X as well as Y (`(zp)` takes only
  Y and Z), and the pointer needs no base-page pair. In
  `d[i] = tab[d[i]]` cc45 now keeps `i` in X, so it rebuilds `d + i` in a
  base-page pair on every pass (15 instructions); with `d` in the operands it
  is `lda d,x / tay / lda tab,y / sta d,x` (4 instructions and the loop's
  own). This is where the large gains are: loops over tables and buffers.
- **A loop-invariant byte read in the loop** (a bound, an addend): `cmp $10`
  becomes `cmp #n` (a cycle a pass) and `tya / cmp $10` becomes `cpy #n` (two
  cycles and a byte a pass). The setup (`lda $10 / sta op+1`, 5 bytes) pays
  after a few passes; with `-Os` only where the code is no larger.

Each instruction holding a copy costs its own setup stores, so a pointer read
in three places is set up three times.

## Plan

1. **Pointers indexed in loops** (cc45, IRCodeGen): an innermost loop that
   reads or writes `p[i]` with `p` not changed in the loop and `i` a byte:
   `p` stored into each such instruction's address in the loop's preheader,
   the access `lda $0000,x` / `sta $0000,y` with the index in whichever
   register is free. `.inline_var` tags let ca45 know the instruction is
   patched.
2. **Bytes in immediates** (ca45): a byte the loop only reads, in an
   instruction with an immediate form (`lda`, `ldx`, `ldy`, `ldz`, `cmp`,
   `cpx`, `cpy`, `cpz`, `adc`, `sbc`, `and`, `ora`, `eor`), stored into it
   where the loop is entered, as the loop registers of #827 are loaded.
3. **The opt-out and `__inline_var`**, the docs, the tests (both
   conventions, `-O0`, `-Os`, with and without link-time code generation),
   and the budgets (`__budget` reads a patched instruction's own cycles; an
   indexed access's page crossing is counted as made, as `(zp),y`'s is now).
   Done: `test_inline_var_xemu.c` (8 builds), `test_inline_vars.sh` (64
   checks: the warnings, the switches, LTO, the budgets).
4. **`t<R>a / cmp #n` as `cp<R> #n`** (ca45, the loop-register pass): the
   test of a counter in a register, `n` a constant or a patched immediate,
   sets N, Z and C as the `cmp` did; only A differs, so the transfer goes
   where A is not read before it is written on any path after the `cmp` (the
   loop's body, its exit). A cc45 function's `rts` reads A only when it has
   a result (`.var cc45.retx`), so a `void` function's loop test is folded;
   a body or exit that reads the counter from A (`d[i] = i`, `return i`)
   keeps it. 1 byte, and 1 cycle a pass; 24 bytes over the library and
   examples (14 files).
