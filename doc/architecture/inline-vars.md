# Variables in instruction operands (#776)

Design notes for keeping a variable in the operand of the instruction that
reads it, the hand-coder's self-modifying trick: a byte in an immediate
(`cmp #n`, its `n` stored into the instruction), or a pointer in the address
of an indexed instruction (`lda $nnnn,x`, its `$nnnn` stored there). Status:
done (v2.0): step 1 (pointers indexed in loops), step 2 (bytes in
immediates), step 3 (`__inline_var`, the warnings, budgets). Not yet: a local
pointer, `cp<R> #n` for `t<R>a / cmp #n`.

## Decisions (2026-12-20)

- **Automatic, with an opt-out.** cc45 and ca45 choose the variables
  themselves in the functions where it is safe; `-fno-inline-vars` and
  `#pragma cc45 optimize(no-inline-vars)` turn it off.
- **`__inline_var`** on a local asks for it where the optimizer would not
  choose it (for example with `-Os`), and is a warning where it cannot be
  done, naming why.

## Where it is safe

Only a function whose code and variables are its own while it runs:

- static allocation (SAC): not recursive, not on a call cycle; not an
  `__interrupt` handler, not `__naked`;
- code in RAM that stays put while the function runs: not `__far` or
  `__bank(n)`, not compiled into a copied overlay (`-foverlay`, `#pragma cc45
  overlay`: a call to another overlay of its region copies its image back in
  on the return, losing the stored values). Mapped overlays run where they
  are kept, so an object ln45 moves there (`--far-object`) keeps them;
- no `bytes` or `total_bytes` budget on the function and no budget block in
  it (the stores on entry make the code larger);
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
