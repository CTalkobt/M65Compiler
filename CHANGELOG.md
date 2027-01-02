# Changelog

All notable changes to the cc45 / ca45 suite will be documented in this file.

## [Unreleased]

### cc45: a `__striped` array's store on the C64 (#1450)

A store into a `__striped` array (which `-O2` makes of `int` arrays on its own) whose value was not at hand saved it
in the library temps with a hard-coded `$F6` / `$F7`, then read it back from the target's own (`$88` on the C64). On
the C64 the store wrote whatever `$88` held, and the KERNAL's keyboard scan owns `$F6`. It now uses the target's temps
throughout. The Forth example's `variable ... !` and `sqrt` were wrong at `-O2` on the C64 (test_forth_stack_nosac,
found once local gates ran at `-O2`). MEGA65 output is unchanged.

### The C64 cases on a C64 Ultimate (#1423)

- `deploy45 u64` adds `--poke ADDR HEX`, `--wait-mem ADDR [!]HEX` and `--peek ADDR LEN`: the C64's memory
  through the Ultimate's HTTP API (`machine:writemem`, `machine:readmem`). `--wait-mem` polls every 250 ms and
  gives exit status 124 after `--timeout`.
- `src/test/hw/run_c64u_hw.sh` (`run_c64_cases.py --c64u HOST`) runs test_c64.sh's cases on the device, one at a
  time, checked as on mmemu. Its mailbox is the exit status at `$03FC`: `$A55A` written after loading (the
  KERNAL's reset clears page 3), RUN typed, then the waits for crt0's `$FFFF` and the status.
- `test_deploy45.sh` tests both against `u64_mock.py`.

### CI: the C64 tests (#1424)

A new workflow, `.github/workflows/c64.yml`, runs `src/test/test_c64.sh` on every push and pull request to main. It
checks the 6502's undocumented instructions, then runs the C64 cases on mmemu's C64. Until now no CI job ran them:
a C64 regression showed up only in local gates.

- mmemu is built from a pinned commit of github.com/CTalkobt/mmemu (`MMEMU_SHA`). Its CLI and plugins are cached by
  that commit, and its ROMs and machine presets are linked into `~/.local/share/mmsim`. The job takes about 50
  minutes on GitHub's 4 CPUs, about 44 once mmemu's build is cached.
- `run_c64_cases.py` compiles the cases with an empty HOME, so a user's `~/.config/m65/cc45.conf` no longer sets
  the level. On the development machine that file held `-O1`, so cases without their own `-O` had been tested at
  `-O1`, not at cc45's default `-O2`. Two failures at `-O2` were found and filed: #1448 (test_iropt, since fixed)
  and #1450 (test_forth_stack_nosac, listed as a known failure until fixed).
- mmemu's time limit per case comes from `C64_CASE_TIMEOUT`: 400 s by default (was 200), 600 s in CI. The step count
  bounds each run; the limit only catches a hang.
- Off the known-failure list, because they pass since #1430's fix: test_map, test_set and test_vec. They were filed under networking.
### cc45: an array's constant-offset base in A/X as #< / #> (#1448)

- `arr[arr[0] - 10]` with an `int` array (the base `#(_arr-20)`) took `emitArrayElemAddr`'s last path, which
  loaded the base as a memory operand: `lda #(_arr-20)` / `ldx #(_arr-20)+1`, which ca45 refused ("no
  relocation could be made"). It now loads `#<(_arr-20)` / `#>(_arr-20)`. Seen on the C64 at `-O2`
  (`test_iropt`); only code that did not assemble changes.

### C64: far memory, attic RAM and section variables on an REU (#1421)

- The far heap (`far_malloc` and the rest) calls `reu_init` the first time it needs the REU's size, so a
  program that never called it gets banks 4 and 5 too. `reu_init` puts back the byte it writes in each
  bank, and memcpy's choice (`reu_mem`) stays the program's.
- Attic RAM on the C64 is a 16 MB REU's top 8 MB: far banks `$80`-`$FF` and linear `$8000000`-`$87FFFFF`,
  as on the MEGA65 (`far_to_linear` / `far_of_linear` are the MEGA65's now; `c64/dma_far.s45` takes
  attic addresses there). `far_attic_init` finds none on a smaller REU, whose banks there are mirrors.
  `far_attic.c` and `far_attic_init.c` join the C64's library.
- ln45 copies section variables' initial values on the 6502 with a CPU loop (`--target=c64` refused them:
  the MEGA65's DMA jobs). The loop's addresses are set on each run, so a second RUN copies again.
- The xemu suite's far tests run on an REU in `c64_cases.txt`: `test_far2`, `test_far_malloc`, `test_far_ops`,
  `test_far_string`, `test_dma_far` (its check [2] the C64's colour RAM) and `test_dma_mem` on 512 KB,
  `test_far_attic` and `test_far_attic_hook` on 16 MB, both conventions. `test_section` passes on the C64
  (its sections at `$C200` there) and is off `c64_known_failures.txt`. The BASIC 65 runtime's tests
  (`test_basic_fns`, `_items`, `_ti`) stay MEGA65-only: basic45 has no C64 target.

### C64: `-ffast-float` (#1422)

- `-ffast-float` (and `-Ospeed`) now work on `--target=c64`, with the same results as on the MEGA65: the
  correctly rounded products and quotients, bit for bit (`test_float_fast` and the 7 other fast-float cases
  pass on the C64 and are off `c64_known_failures.txt`). `float_fast.s45` has C64 paths for what the
  MEGA65's math unit did: the product is `float_rom.s45`'s 8-round one (#1403, now `lib/c64/fm_loop.inc`,
  inline in both: `float_rom.s45`'s code is unchanged), the quotient a 32-step restoring division in zero
  page with its exact remainder, so no correcting multiply. The MEGA65's object is unchanged.
- In mmemu, per operation against the ROM routines: + and - 1.8x faster, / 1.15x, * 5% slower (the unpack);
  c-bench-64's `pow` 11.14 s -> 10.44 s.

### C64: <ringbuf.h> and <bitset.h> off the KERNAL's zero page (#1430)

- `ringbuf.s45` and `bitset.s45` kept their temporaries at `$F6`-`$FB`. On the C64 the KERNAL's interrupt
  writes `$F5`/`$F6` every 1/60 s (its keyboard scan), so an interrupt between a temporary's write and its
  read corrupted the ring buffer's capacity or head: `test_ringbuf` failed one check or another as the code's
  layout moved where the interrupts fell (and passed in mmemu with interrupts off, and on a C64 Ultimate by
  its timing). On `--target=c64` they now use the library's temporaries (`$88`-`$8D`); the MEGA65's objects
  are unchanged. Found by #1425's `mega65-c64-kernal-zp` rule.
- `test_ringbuf` and `test_bitset` pass on the C64 in both calling conventions; `test_ringbuf` is off
  `c64_known_failures.txt`.

### `__interrupt` handlers on the C64 (#1419)

`__interrupt` functions now build with `--target=c64`. Before, linking stopped at `__zp_page_isr`.

- **The handler.** It saves A, X and Y and the zero-page bytes that it and its callees use, and ends with `RTI`.
  The 6502 has no base-page register, so the handler can't switch to a page of its own as on the MEGA65.
- **ca45** records the fixed zero-page bytes of each 6502 function (`cc45.zpuse.<function>.<k>`).
- **ln45** generates `__isr_zpsave` and `__isr_zprestore` from the bytes of everything reachable from the
  handlers. The bytes go on the stack, so nested interrupts work. A small handler saves a byte or two. A callee
  without a record makes ln45 warn and save the program's whole zero page.
- **`<c64.h>`** adds `c64_irq_set(handler, kernal)` (through the KERNAL's `$0314`, optionally with the KERNAL's
  interrupt after it), `c64_raster_irq(line)` and `c64_irq_reset()`.
- **Tests.** A new C64 test, `test_c64_isr`: a raster interrupt while the program works in the zero page.
  `test_isr_jsr` now passes on the C64. `test_ringbuf` has a C64 interrupt path, and its interrupt check passes;
  its [1] fails depending on code layout (#1430, a bug already on main).
- MEGA65 output is unchanged.
### cc45: a[K + i] as a+K,y; a constant pointer's p[i] as $nnnn,y (#1417)

- `a[K + i]`, with `a` at a link-time address, `K` a constant and `i` a byte, already had `K` folded into the
  address, but the index stayed `i` zero-extended to 16 bits, so the element's address was added up in
  `__zp_scratch` at run time. The byte is now the index: `sta a+K,y`, as `(a + K)[i]` always gave. A 40-column
  row store: 9 instructions a pass fewer.
- A constant pointer's element at a byte index, `((unsigned char *)0xC398)[i]` (also `[i + K]`), is `$C398,y`,
  not the address made in the base page each pass and `(zp),y`.
- New test `test_const_index_xemu.c` (offsets below and above 255, indexes up to 255, loads and stores, a signed
  index) in both calling conventions and at `-Os`, also on the C64; `test_optimizations.sh` checks both forms.

### ca45: loop registers decided for each proc on its own (#1418)

- A rewrite in A's sweep of the redundant-load pass that leaves its liveness stale (the 16-bit compare's high
  byte first, #1407; a reload at a join, #1398) cut the rest of the sweep short for the whole file, and the
  loop-register pass then ran before the other procs' `lda $i / tay` had become `ldy $i`: it found the `tay` and
  kept the loop's index in memory. One such rewrite anywhere in a file (Colony Rescue's `make_planet`) cost
  every other loop of it its index register: `draw_stars` stayed at about 53 cycles a column instead of 37.
- A's sweep now runs a second time, at once, with its liveness worked out again, when a rewrite cut it short
  (not the pass put off to the next round: on the C64 the code is lowered to the 6502's between rounds, and
  the pass no longer understands the loops then). Colony Rescue's `main.c`: 21 `[loop-regs] ... eliminated`,
  was 1. The benchmarks are unchanged on the MEGA65 and the C64.
- `test_optimizations.sh`: a loop beside sieve's compare in one file keeps its index in Y.

### A C64 game among the examples: Colony Rescue

- `examples/c64/c/colony_rescue`: a horizontally scrolling rescue shooter for the C64 (and C64 Ultimate).
  Shoot down the raiders carrying off the colonists, catch them as they fall or land beside them, and fly them
  back to the base. A raster-polled screen split with a fine-scrolling playfield, the VIC-II in bank 3 with a
  character set of ROM letters and tiles of its own, all eight sprites and the collision register, three SID
  voices, a demo on the title screen; 50 frames a second. `test_examples.sh` runs the demo on mmemu and checks
  its score bar (`c64_screen` takes the screen's address, the game's being `$C000`).

### cc45: the -O2 passes at -O2, not -O1

- Ten passes documented (and, for strict aliasing, decided in #1351) as on from `-O2` ran from `-O1`: the
  level table in `OptimizationCatalog.cpp` gave them level 1. Scalar promotion, strict aliasing, known bits,
  loop pointer bound, loop index fold, constant-argument clones, small loop unrolling, static inlining, the
  address-element split and variables in instruction operands are now off at `-O1`. `-O2` (the default), `-Os`
  and `-O3` are unchanged; `-f<pass>` still turns each on at `-O1`.

### Documentation brought up to date with the tools

- The guides, the tool pages (`doc/bin/`) and the architecture pages checked against the sources and `--help`:
  the C64 / C64 Ultimate target where it was missing (README, the doc index, the glossary, cp45, al45, nm45,
  pack45, tune45, basic45, deploy45, the IDE and networking guides), options that were in the tools but not in
  their pages (cc45 `--call-times`, ca45 `-fundocumented`, deploy45 `--keep-temp`, the `CC45_TARGET`,
  `CC45_LTO_JOBS` and `CC45_HW_STACK_FRAMES` variables), `-Os` and the `-O2`-only passes in full, the pass order,
  the benchmark results of 2027-01-01, and statements that were wrong (the default stack top is `$CFFF`, not
  `$BFFF`; ca45's include order; nm45 does not list a `.lib`; pack45 has no default destination; link-time code
  generation is on by default). Broken in-page anchors fixed.
- `cc45 --help` and `ln45 --help`: the stack top `$CFFF`; `--target=c64` says ca45 lowers the code to the 6502's
  (it said its code generation was not done); `-fcold-loop-arms` is from `-O2` and off at `-Os`; `-fundocumented`
  listed.

### cc45: a pointer walk's low byte in Y; x + x as a shift (#1407)

- A loop that stores a byte through a base-page pointer and steps it to a constant address (sieve's mark loop,
  as LoopPointerBound leaves it) keeps the pointer's low byte in Y, with the pointer's own low byte 0, so
  `sta (p),y` adds it in the hardware. The step is `tya / clc / adc / tay` and the high byte's `adc`, and the
  test is `cmp #>end / bcc`: 31 cycles a pass on the 6502, not 36.
- A 16-bit `x + x` is `asl / rol` (in place, or through A), not `lda / clc / adc / sta` twice.
- sieve: 12.02 → 11.18 s on the C64, 9.44 → 9.32 s on the MEGA65. sieve_bit on the MEGA65: 18.54 → 18.49 s.
  The other benchmarks are unchanged.
- New test `test_ptr_walk_xemu.c` (steps across pages and above 255, `<` and `<=`, a start at the end, a loop
  that does not run, sieve's shape), in both calling conventions and at `-Os`; `test_optimizations.sh` checks
  the loop in the linked program.

### cc45: an if's arm that holds a loop, placed after the loop's expected code (#1407)

- New IR pass **`-fcold-loop-arms`** (from `-O2`, not at `-Os`). An if's arm inside a loop, entered only from
  its test and holding a loop of its own, is placed after the expected code. The path that skips it falls
  through, and the loop closes with a short branch. sieve's outer loop was `lda (p),y / bne +3 / jmp` over the
  prime's arm, then `bcs +3 / jmp` back to the top; it is now `lda (p),y / bne arm` and a `bcc` to the top.
- sieve: 10.02 → 9.44 s on the MEGA65, 12.35 → 12.02 s on the C64. sieve_bit on the MEGA65: 18.67 → 18.54 s.
  puff2 is 8 bytes larger; the other benchmarks are unchanged.
- New test `test_cold_arm_xemu.c` (sieve, an arm that returns from its loop, an if / else with a loop in each
  arm, an arm in an inner loop), in both calling conventions, at `-Os` and with `-fno-cold-loop-arms`;
  `test_optimizations.sh` checks which arms move and the code of sieve's test.

### cc45: 16-bit shifts in place, a difference for its compare in A:X, x & 1 as a shift's carry (#1345)

- `x >>= k` / `x <<= k` (k ≤ 4) on a base-page local is shifted where it is (`lsr hi / ror lo`), its store back not
  made. Before, only a result with no store after it was: `lda / ldx / lsr.16 .AX / sta / stx`.
- A 16-bit sum or difference read only by the compare after it, against a variable, is made in A:X
  (`sec / sbc / tay / lda / sbc / tax / tya`), and the compare reads the registers (`cmp lo / txa / sbc hi`).
  Before, it was stored and loaded again.
- `x += y; x <<= k` (k ≤ 2) on a base-page local: the high byte is shifted in A before its store (`lda / adc /
  sta lo / lda / adc / asl lo / rol a / sta hi`), not stored and then `rol`ed in memory.
- `t = x & 1` before `x >>= 1` in place, up to 3 plain instructions apart that don't touch `x`: the shift
  first, then `t` from its carry (`lda #0 / rol a`), not `lda / and #1 / tay / ... / tya`.
- puff2's decode, which does all four per bit: 9.425 → 9.318 s, 10919 → 10911 bytes on the MEGA65. The other
  benchmarks are unchanged.
- `test_puff_len_xemu.c` gains result byte [6] (signed and unsigned compares of sums and differences, `<< 1`
  and `<< 2` of sums, `& 1` before `>>= 1` with `asr` and `lsr`); `test_optimizations.sh` checks the code.

### cc45: (load p) op m with m made at the load, the byte read in place (#1345)

- New IR pass **`-fsink-load-ops`** (from `-O1`). It applies to `y = (load p) op m` on bytes, where `m` is a
  temporary read only by the op. `m`'s computation moves down to the load, so `m` is in A at the op and the byte
  is read in place. sieve_bit's `flags[k / 8] &= ~bitv[k & 7]` was: the mask made first and stored, then
  `lda (p),y / and tmp / sta (p),y`. It is now `lda bitv,x / eor #$ff / and (p),y / sta (p),y`.
- The in-place read (`planLoadOp`) now also accepts a pointer that is a global's element address (`&flags[i]`).
- sieve_bit on the MEGA65: 18.78 → 18.67 s (−3 bytes). The other benchmarks are unchanged.
- `test_puff_len_xemu.c` gains result byte [5]: a sieve, `|=` and `^=` of table masks, and a mask read from the
  array the loop writes (its load stays before the store).

### ca45: dead base-page stores across the 32-bit ops (#1345)

- The optimizer's per-proc base-page liveness understands more of the simulated ops. Any op it didn't know
  made every byte live, so the stores before it stayed.
  - `cmp.32` / `add.32` / `sub.32` / `and.32` / `ora.32` / `eor.32` (and the signed forms) `.AXYZ, mem` read
    mem's four bytes. An immediate operand reads none.
  - The 16- and 32-bit shifts, `neg` and `not` on `.AX` / `.AXYZ` / `.Q` alone read no byte.
  - The `.AX` 16-bit ops' memory operand is now taken from the operand's own tokens, so `cmp.16 .AX, $34`
    reads just `$34`/`$35` (before, the operand often didn't evaluate and every byte was live).
- puff2's decode keeps `h->count[len]` in a temporary it never reads again; its `sta / stx` pair and 100
  other dead stores in puff2 go. puff2 on the MEGA65: 9.77 → 9.43 s, 11060 → 10919 bytes. The other
  benchmarks are unchanged.
- New test in `test_assembler.sh`.
### cc45: a counted-down int loop of at most 255 trips counts in a byte (#1345)

- New IR option **`-fcount-down-byte`** (from `-O1`; off with `-g`, where the debugger reads the variable's two
  bytes). When LoopCountDown counts an `int` variable down over at most 255 trips, the counter is a byte:
  `dec / bne`, not `dew / lda / ora / bne`.
- puff2's `decode`: `for (len = 1; len <= 15; len++)`. puff2 on the MEGA65: 9.93 → 9.77 s (−6 bytes).
- `test_puff_len_xemu.c` gains int loops of 255 trips (a byte), 256 (an int) and 200.

### ca45: a 16-bit loop test compares the high byte first when A holds it (#1407)

- `sta H / lda M / cmp N / lda H / sbc NH / bcc L` becomes `sta H / cmp NH / bne x / lda M / cmp N / x: bcc L`
  (and `bcs`), with C as before, A and N/Z unread after the branch, and V unread at its successors.
  That saves 6 cycles when the high bytes differ.
- A is checked to hold H on every way in: back over instructions that leave A and H alone, and at a
  loop's test label, along each branch to it (sieve's `while (k < size)`, entered by a `bra`).
- A `lda H` right after such a label, with its N/Z unread, is dropped.
- `test_cmp16_hi_xemu.c` (zp / stack); a test_optimizations check.


### cc45: p[k] = tbl[p[k]]: the table through X, p[k] through (p),y (#1345)

- A byte table read at a byte index held in the base page is `ldx k / lda tbl,x` (not Y) when a later access
  in the block goes through a pointer in the base page. Y stays for its `(p),y`, and `ldy #0` can move out of
  a loop. Elsewhere it is Y as before: `__inline_var`'s loops keep their index in X.
- `p[k]` through `(p),y` with Y = k now also applies when the address is used more than once (read and written)
  and `p` is a register variable. This needs the access to be in a loop that never writes `p` and has no call,
  so `p` is live all round the loop.
- SubBytes written as one loop is now `ldy #0 / lda (p),y / tax / lda sbox,x / sta (p),y / iny / cpy #16 / bcc`.
- Benchmarks on the MEGA65: aes256 12.34 → 12.23 s (−64 bytes), sieve_bit 20.00 → 19.68 s. The others are
  unchanged.
- New test `test_table_x_xemu.c`.

### C64: float multiply in RAM, the ROM's result bit for bit; float copies in loops inline at -O2 (#1403)

- `__float_mul` (`--target=c64`) no longer calls the BASIC ROM's FMULT. FMULT's shift-and-add
  always leaves the top 40 bits of the mantissas' 64-bit product, truncated; the library now makes
  that product a multiplier byte at a time (8 rounds), then normalises and rounds as the ROM's NORMAL
  and MOVMF do. No zero page is saved and restored. About 1,900 cycles a multiply, not 4,000. The
  ROM's zero, underflow and zero-byte outcomes are kept. `test_c64_fmul.c` compares it with the ROM's
  (`__float_mul_rom`) over 1,500 pairs on mmemu (test_target.sh).
- FMULT shifts zero-page `$68` into its product for a zero byte of its operand. BASIC keeps `$68` at 0;
  in a cc45 program it is the program's, so the ROM's product could be off. The RAM multiply has no
  such input.
- `-ffloat-copy-call`: at `-O1` / `-O2` a copy inside a loop stays a loop (as multiplies are calls
  only outside loops); `-Os` as before.
- pow on the C64 goes from 19.3 to 11.1 s (Oscar64: 4.25 s, with 32-bit floats).


### Benchmarks: unreached functions dropped (#1345)

- `run_bench.py` now builds with `-O2 -ffunction-sections` by default. With `-ffunction-sections` among the flags,
  it links with `ln45 --gc-inputs`, which drops the functions and data nothing reaches. Oscar64's and llvm-mos's
  whole-program builds do the same. aes256 only encrypts, so its decryption (InvCipher, the inverse S-box, ...)
  goes: 4891 → 3475 bytes. Also sieve 2224 → 1976 and sieve_bit 2267 → 1840. Times are unchanged.
- The results table in `doc/architecture/benchmarks.md` is brought up to date.

### cc45: puff2's decode: the length loop counted down, bitbuf shifted in place, code |= bit on its low byte (#1345)

- LoopCountDown now also applies when:
  - the loop's increment block steps other values too (a pointer);
  - the start value is stored blocks before the loop's test, through blocks that only run into the next and
    do not touch the counter (a preheader LICM made).
- `for (len = 1; len <= 15; len++)` in puff2's `decode` now counts to 0 (`dew; lda; ora; bne`).
- IncrementSink, across blocks: a variable written in a block where a copy of its old value (made in an
  earlier block) is read after the write. The write moves after that read, so the two never differ while
  both are live and share bytes, with no copy. The temporary the write copies moves down with it.
  - puff2: `bitbuf >>= 1` after `val = bitbuf`.
- A byte or `int` operation whose second operand is a constant defined once uses the immediate; the constant
  is not loaded and stored (`val & 1`).
- In-place codegen:
  - `int` right shifts by 1..4 on a base-page value are `asr`/`lsr` high, `ror` low per bit, also when the
    result is copied into a variable kept there.
  - `x |= t` / `x ^= t` with `t`'s high byte known 0, stored back into `x` in the base page, is
    `lda t; ora x; sta x`: the low byte alone.
- puff2 on the MEGA65: 11.07 → 9.93 s (−42 bytes). The other benchmarks are unchanged.
- New test `test_puff_len_xemu.c`.

### ca45: crc8's bit loop with the byte in A: a loop's transfer sunk, dead transfers, a commuted memory operand (#1398)

- A loop's `tax`/`tay` moves past the loop's branch when nothing in the loop reads the register, every
  way round passes it, and N/Z are set before being read after the loop. crc8's bit loop is now
  `asl a / bcc / eor / dey / bne`, as Oscar64's.
- flag-reload drops a transfer whose register and N/Z are both dead. redundant-transfer looks back past
  instructions that write neither register (`tax / ldy #8 / txa`).
- `tax / stx M` becomes `sta M`. `ldx M / ... / txa`, with X dead after, becomes `... / lda M`
  (sieve_bit's address high byte).
- `sta T / lda M / eor|ora|and|adc T` becomes `sta T / eor|ora|and|adc M`: crc8's byte XOR is
  `lda (p),y / eor crc`.
- crc8 on the C64 goes from 1.34 to 1.10 s (Oscar64: 0.94 s on the same cycle harness).

### C64: 32-bit multiply and divide as Oscar64's; a / b and a % b of the same operands divide once (#1398)

- `__udiv32` divides by a divisor below 65536 with a 2-byte remainder (in `$03`/`$04`), and by a
  divisor below 256 with the remainder in A. In both, the quotient's bits come from the carry.
- `__mul32` computes only the low 32 bits: 8 rounds, the multiplier's four bytes at once, the
  product's top bytes in Y and A. A byte multiplier, or a byte multiplicand swapped in, keeps the
  short loop that ends when its bits run out.
- `q = a / b` and `r = a % b` of the same operands, with nothing between that calls a routine or
  changes them, call the library once. The second result is read from its work bytes
  (`__lastq32s` ... `__lastr16u`).
- pi on the C64 goes from 107.7 to 48.8 s (Oscar64: 36.9 s); puff2 from 17.4 to 15.0 s.


### cc45: loop exits peeled for the way past the loop; widened values narrowed back folded (#1345)

- New IR pass **`-fpeel-loop-exits`** (from `-O2`, not at `-Os` nor with `-g`, where the debugger would show
  the variable unset before the loop). It applies to a while loop whose header only tests,
  entered after a store to a local that its exit reads. The way past the loop (not entered) gets its own
  test and its own copy of the exit block, where the local is the value just stored. The store moves to
  the way into the loop.
- AlgebraicSimplify folds a value widened and narrowed back: `(int)(long)x` is `x`, and
  `(int)((long)x >> k)` is `x >> k`, signed or unsigned.
- puff2's `bits(s, 1)`, inlined in `decode`, refills its buffer one bit in 8. The other bits now shift
  `bitbuf` itself, with no `long` built and stored. puff2 on the MEGA65: 11.54 → 11.07 s (+103 bytes).
  The other benchmarks are unchanged.
- New test `test_exit_peel_xemu.c`.

### cc45: crc16 as Oscar64's: shift and XOR a byte at a time, a byte XORed into the high byte in place; bit branches in ca45's liveness (#1396)

- An int's `x = (x << 1) ^ K` (crc16's `crc = (crc << 1) ^ 0x1021`) is done a byte at a time:
  `lda / asl a / eor / sta`, then `rol a` for the high byte. Before, it was shifted in place and then
  both bytes were loaded, the low one through the stack.
- `x ^= (unsigned)b << 8` and `x |= (unsigned)b << 8`, with `x` an int kept in the base page, are
  `lda b / eor x+1 / sta x+1`: no temporary, no zero-extension.
- ca45's liveness and its flag tracking use a `bbr`/`bbs`'s label, its second operand. Before, they read
  the byte operand as the label. A loop that starts on a bit branch kept its counter's `txa` and a
  dead `lda`.
- The C64's `bit $nn / bpl` (its `bbr7`) doesn't read A when both paths set Z before testing it.
- crc16 on the C64 goes from 3.83 to 2.34 s.
- The suite's published times are real time x 5/6: its `tod_init(0)` runs the TOD clock in 60 Hz mode
  on a PAL C64. On the same cycle-counting harness (`main45.c`, mmemu's C64), Oscar64 -O3 takes 2.08 s.


### cc45: ints shifted / stepped on their own bytes; signed x < 1 as a sign and zero test (#1345)

- A leaf function's `int` local shifted left by 1..4 (`x <<= k`) is now shifted on its own bytes,
  `asl`/`rol` per bit, with no temp and copy (the pool target a `long` already had).
- `x -= 1` / `x += 1..2` on a value kept in its base-page home is `dew` / `inw` there.
  - Not when the next instruction stores the result into another variable (`next = h->count + 1`):
    that store is made by the add itself, and the source must keep its value.
  - Not when the operand's bytes are not really there, as when a global is read directly.
- Signed `x < 1` / `x >= 1` on an int kept in memory tests the sign and then for 0
  (`lda hi; clc; bmi; ora lo; cmp #1`) instead of a 16-bit signed subtraction.
- puff2 on the MEGA65: 12.79 → 11.54 s (decode's bit loop); the size is about the same. The other
  benchmarks are unchanged.
- New test `test_inplace16_xemu.c`.

### C64 heap: malloc no longer writes $02 / $0B; the heap ends below the software stack (#1393)

- `malloc`'s block split stashed its remainder in `$0B` and `$02`, bytes its `.zp_clobbers` doesn't
  list: on the C64 `$02` is the Z register, where compiled code keeps locals, so a split changed a
  caller's variable. The remainder is kept in `$14`/`$15` now.
- The C64's heap ended at `$C000` (malloc's default with the 8-bit stack): over `$A000-$BFFF`, which
  reads as BASIC's ROM, and over the software stack, which grows down from `$A000`. crt0_c64 ends it
  4 KB below `__soft_stack_top` (`$9000`); a program that moves the software stack sets `__heap_end` too.
- Both were found through `test_vec` on the C64, which failed or passed as the library's size changed.

### C64: a 16-bit division of two bytes a byte at a time (#1390)

- `__udiv16` (behind `/`, `%` and their signed forms on the C64): a dividend and a divisor both below 256
  divide in 8 rounds of 8 bits with the remainder in A, about 200 cycles, not 560. C64 Dhrystone
  (its `9 / 7`) 5.61 → 5.35 s.


### cc45: nested 4 x 4 loops unrolled at -O2, kept inline (#1345)

- The unroller finds an inner loop by a branch back to a block of the body, not by its label: an inner
  loop it has unrolled leaves its `for_cond` as a plain branch, which kept the outer loop from ever being
  unrolled.
- Its size estimate counts an instruction's likely bytes (a copy, a constant, a pointer plus a constant
  2, a load or store 3, the rest 4), nothing for arithmetic on the counter and constants alone or for an
  invariant address plus a counter's constant (the access's Y), and the invariant once. At -O2 a loop of
  at most 4 passes may take four times the unroll budget, not twice: AES's 4 x 4 loops, inner and outer.
- `&b[x + c]` as `&b[x] + c` also when `x + c` is read by several elements (each rewritten alike), in
  rounds, and again after LICM: an unrolled AddRoundKey reads its 16 key bytes at `(p),y`, Y 0 to 15.
- ca45's SeqExtract leaves the code under an unrolled loop's labels (`..._u<k>`) inline: a repeated run
  made a call puts back the overhead unrolling took away.
- MEGA65: aes256 14.83 → 12.33 s (4725 → 4956 bytes).

### cc45: crc8 as Oscar64's loop; dead stores to locals (#1388, #1390)

- ca45: the 6502 lowering's label statements (and the label of an instruction it lowers, `inw` as
  `inc` / `bne` / `inc`) were opaque to the register liveness and the flag tracking, which then kept
  transfers and reloads in every C64 function with one; they are labels now.
- ca45: a sign test then the same `asl a` on both paths (`bpl E / asl a / P / T / bra J / E: asl a / T`)
  is `asl a / bcc E / P / E: T`, the shift's carry the test (crc8's `c & 0x80 ? c << 1 ^ K : c << 1`).
- ca45: a loop that starts with `txa` / `tya` and comes round after `tax` / `tay` enters past it: the
  transfer goes before the loop's label.
- cc45: a store to a local variable that no path reads before the next store or the return is not made,
  nor the arithmetic for it (Dhrystone's `Int_2_Loc = 7 * (...) - Int_1_Loc`).
- C64 crc8 1.71 → 1.34 s.


### cc45: crc32's bit loop as Oscar64's: shift and XOR in one pass, the sign bit from the flags, the counter in X (#1383)

- `x = (x << 1) ^ K` on a long in the base page (`crc <<= 1; crc ^= poly`) loads, shifts, XORs and stores
  each byte once (`lda` / `asl`|`rol` / `eor` / `sta`), not the shift's pass (`aslq`, or four `asl` / `rol` of
  memory on the C64) and then the XOR's.
- A one-byte bit test with `$80` (`crc & 0x80000000`, #1345's) is bit 7 of that byte: `bbr7` / `bbs7` on a
  base-page byte, or its load's N (`bit` / `bpl` on the C64), no `and #$80`.
- ca45's loop registers (#827): a memory Q shift (`aslq $36`) uses no register, so a loop with one can keep
  its counter in X (`dex`, not `dec $34`).


### cc45: a byte loop's first test skipped, its counter's dec its test; C64 branches inverted (#1379)

- A rotated loop whose test is the variable itself (`for (j = 8; j; j--)`, no compare) enters at its body
  when the variable was just set to a value that is not zero, as a compared one already did (#1272).
- ca45's flag tracking no longer treats `.param_sizes` as code: in a function with parameters a load whose
  N / Z the flags already are (`dec $36` / `lda $36`, `dez` / `tza`) is dropped after a label too (#821).
- `--target=c64`: a conditional branch over a `bra` is inverted (`bmi` / `bra` → `bpl`) though cc45's `.loop`
  / `.loc` tags stand between; the `bra` is lowered to a `jmp` after the first pass, too late for it.
- C64 crc8 1.889 → 1.711 s, crc16 4.76 → 4.57 s, crc32 4.67 → 4.27 s.


### cc45: a promoted field stored back inside a large inner loop (#1345)

- Scalar promotion keeps a field in a temp for a loop. When an inner loop may read it through another
  pointer, the temp used to be stored back (if it had changed) on each way into that inner loop.
- When the inner loop is large (its cost, weighting a long's operation 4 and a shift by a variable 16 more,
  at least 32), it is now stored back just before the read instead: a compare each pass, a store once. An
  inner loop that often runs no times (puff2's refill of its bit buffer) no longer stores on each way in.
- MEGA65: puff2 13.68 → 12.79 s.

### ca45: sxt.16 in 6 instructions (#1345)

- `sxt.16` (A:X sign-extended into Y and Z) is `ldy #0; ldz #0; cpx #$80; bcc; dey; dez`: 10 bytes, not
  13, and A is left alone (no `pha` / `pla`). Every `int` widened to `long` (puff2's `bits()`, on each bit).
- MEGA65: puff2 13.81 → 13.68 s (30 bytes smaller), pi 9.29 → 8.99 s.

### cc45: C64 float arithmetic saves only the zero page it writes (#1377)

- The C64's add, subtract, multiply, divide and compare (through the BASIC ROM) save and restore the 26
  zero-page bytes those ROM routines write (`$22-$2A`, `$56`, `$61-$70`), not all 73 the ROM's float code
  may use; the functions (sin, log, ...) and the text conversion still save all of them. C64 pow
  27.0 → 19.4 s.

### cc45: a byte loop's first test skipped, its counter's dec its test; C64 branches inverted (#1379)

- A rotated loop whose test is the variable itself (`for (j = 8; j; j--)`, no compare) enters at its body
  when the variable was just set to a value that is not zero, as a compared one already did (#1272).
- ca45's flag tracking no longer treats `.param_sizes` as code: in a function with parameters a load whose
  N / Z the flags already are (`dec $36` / `lda $36`, `dez` / `tza`) is dropped after a label too (#821).
- `--target=c64`: a conditional branch over a `bra` is inverted (`bmi` / `bra` → `bpl`) though cc45's `.loop`
  / `.loc` tags stand between; the `bra` is lowered to a `jmp` after the first pass, too late for it.
- C64 crc8 1.889 → 1.711 s, crc16 4.76 → 4.57 s, crc32 4.67 → 4.27 s.



### cc45: a long local shifted left by 1..3 in place (#1345)

- `x <<= k` (k 1..3) on a `long` local of a leaf function kept in the base page is computed on its own bytes,
  `aslq x` (k times), not loaded, shifted, stored to a temporary and copied back (`findPoolTargets` takes a
  left shift as it took a right one). CRC32's `crc <<= 1`.
- MEGA65: crc32 4.73 → 3.67 s; aes256 and puff2 21 bytes smaller. Test: `test_qshift_inplace_xemu.c`.

### cc45: a bit test of a long or an int as one byte's (#1345)

- `(x & C) != 0` / `== 0` with all of `C`'s bits in one byte of a 16- or 32-bit `x` (in the base page or the
  frame) tests that byte, `lda x+k; and #c`, without the AND over every byte and the OR of the result's bytes
  (CRC32's `crc & 0x80000000`: 3 instructions, not about 15).
- MEGA65: crc32 7.39 → 4.73 s, crc16 5.11 → 4.10 s, aes256 and puff2 22 bytes smaller. mmemu's C64: crc32
  14.77 → 10.66 s. Test: `test_byte_test_xemu.c`.

### cc45: parameters copied inline at -O1 / -O2 (#1369)

- A ZP-convention function's entry copies its parameters into its storage with `lda` / `sta` at `-O1` and
  `-O2`, as at `-O3`: the `__zp_args` list (`-fzp-args`) is kept for `-Os` (and the switch or
  `optimize(zp-args)`). About 160 cycles a call faster, and with `__zp_args` no longer linked smaller too:
  MEGA65 dhrystone 4.442 → 4.064 s and 39 bytes smaller, fact 36.15 → 33.56 s; 10 of the 11 benchmarks
  33-48 bytes smaller (pow 61 larger), none slower. The stack convention's `__sac_args` lists are as before.
- ca45 no longer keeps a register across a call of a weak function on the strength of its body in the same
  file: another object may replace it (`cbm_open` lost its file name after `__lfn_keep`, an empty weak stub).

### cc45: nested members of a parameter from the parameter (#1371)

- `(x + c1) + c2` becomes `x + (c1 + c2)` also when `x` is a parameter nothing writes (no assignment, no
  store into it, its address not taken): `p->v.b = 5` is `sta ($10),y` with `ldy #6`, no `p + 4` built and
  kept. Test `test_member_chain_xemu.c` (a parameter changed between the members, one whose address is taken).


### cc45: an unrolled loop's copies share their index arithmetic (#1345)

- Loop unrolling's size estimate counts arithmetic that doesn't depend on the counter once, not in every copy:
  AES's AddRoundKey (`rk[round * 16 + i * 4 + j]`) now unrolls over `j` at -O2.
- `&b[x + c]` becomes `&b[x] + c` before CSE, and CSE carries cheap values from one unrolled copy into the
  next: the copies share `&b[x]`, and each access is an `ldy #c`. CSE also runs again after AddrElemSplit.
- MEGA65: aes256 16.02 → 14.83 s (+14 bytes). mmemu's C64: aes256 18.34 → 17.27 s, dhrystone 9.99 → 9.15 s.
  Test: `test_unroll_cse_xemu.c`.

### cc45: faster C64 multiplies (#1368)

- `--target=c64`: a multiply by a constant is shifts and adds of up to 64 bytes at `-O1`-`-O3` (speed first)
  instead of a call of `__mul16`; `-Os`, `-fmul-call` and size budgets keep the call unless the shifts are no
  bigger.
- The C64 library's `__mul16` and `__mul32` run only as many rounds as the multiplier needs: with a byte
  multiplier until no bits are left, else up to its top byte (they always ran 16 / 32).
- mmemu's C64: dhrystone 9.97 → 6.92 s (+186 B), fact 284.4 → 90.3 s, pi 152.4 → 123.6 s; the other
  benchmarks unchanged. Test `test_mulrounds_xemu.c` (16- and 32-bit products, constant and variable).

### cc45: faster string copies and compares; C64 divide (#1370)

- `strcpy(d, "lit")` is `memcpy(d, "lit", length + 1)` from `-O2` for the MEGA65 (not at `-Os`; it was `-O3` only):
  8 bytes more a call, but the DMA copy is about 4 times as fast for 31 bytes, and a program whose `strcpy` calls all
  go no longer links it. `--target=c64` keeps it at `-O3`: its `memcpy` is a loop no faster than `strcpy`'s.
- The MEGA65's `memcpy` fills in its DMA job itself (straight-line, `__ovl_dma_fix` only with mapped overlays), not
  through `__dma_mem`'s loop over the two addresses: about 120 cycles of setup at 1 MHz, not 180. A CPU loop for
  short copies was measured too: only up to 3 bytes faster, and it slowed every other copy, so it is not used.
- `strcmp` reads each byte of the first string once (it read it twice), two bytes a pass; `strcpy` two bytes a pass.
  `strcpy` returned the destination 256 higher for each page copied (a string of 256 bytes or more): now the
  destination given.
- The C64's `memcpy` copies two bytes a pass (14.5 cycles a byte, not 18) and checks for an REU without a call.
- The C64's `__udiv16` takes 8 rounds for a dividend below 256 (16 before), each round's quotient bit the carry, a
  cheaper subtraction; `__udiv32` skips the dividend's zero high bytes, 8 rounds each. A divisor of 0 still gives a
  quotient of all ones and the dividend as the remainder.
- dhrystone on mmemu's MEGA65 (1 MHz): 5.065 → 4.398 s at `-O2` (5525 → 5492 bytes), 4.278 → 3.988 s at `-O3`. On
  mmemu's C64 (`-O2`): dhrystone 9.973 → 9.219 s, pi 152.37 → 135.37 s, fact 284.44 → 277.43 s, puff2 19.88 → 19.73 s;
  the others' times unchanged (aes256 18.33 → 18.37 s); 42 bytes more in each (the divisions), dhrystone 109 (6022
  → 6131: the string routines and `memcpy` too). Test `test_strmem_fast_xemu.c` (both conventions, `-O3`, `-Os`).


### cc45: copies sharing a location; post-increments sunk (#1353)

- The register allocator puts `d = copy s` on `s`'s bytes when nothing writes them while `d` is live: `s` a
  temporary in the register pool (chains of copies followed), a parameter in the base-page parameter block
  (no call while `d` is live); a copy into its own bytes makes no code. `CC45_NO_COALESCE=1` turns it off.
- **`-fsink-increments`** (from `-O1`): a post-increment whose old value is read after it (puff2's
  `s->in[s->incnt++]`) has the update moved after the old value's last use, so the two share a location.
- puff2 on mmemu's C64: 15555 → 15337 bytes, 21.06 → 20.28 s; the other benchmarks unchanged. Test `test_coalesce_xemu.c`.

### cc45: loop strength reduction through a pointer the loop doesn't change (#1345)

- `p[i]` with 1- or 2-byte elements and a 16-bit `i` becomes a pointer stepped with `i` when `p` is a
  temporary the loop does not change (a pointer loaded before it: LICM's), as it was for a global of more
  than 256 bytes: no doubling and add each pass. puff2's decode steps `h->count[len]` by 2. puff2 on
  mmemu's C64: 21.06 → 20.51 s. Test: `test_lsr_xemu.c` [6].
- ca45: `struct_elem.16 dest, name, #k` with a base-page name as its base (`__zp_scratch2`) read it as absolute
  (`lda $000A`), bank 0's byte, not the relocated base page's: a MEGA65 program's pointer read there was
  garbage (`test_lsr_xemu.c` [0] at -O2 with the change above: an inlined loop's row pointer). Now read from
  the base page. Test in `test_optimizations.sh`.

### cc45: loads hoisted past stores of other types; signed compares high bytes first (#1345)

- A STORE through an address carries the alias class of what it writes (`Inst::aliasClass`, as a load's).
  Under `-fstrict-aliasing` LICM hoists a typed load out of a loop whose stores are all of other classes
  (no call, inline asm, byte store or other write of memory), and LICM and LoopStrengthReduction run once
  more after StaticInline, an inlined callee's call gone from the loop. puff2's decode keeps `h->count` out
  of its per-bit loop.
- Signed `<` / `>=` a constant, the operand where it is kept: the high bytes compared first (their sign
  bits flipped), the low ones only when those are equal, as #1244 does for unsigned ones: `lda / eor #$80 /
  cmp / bne / lda / cmp`, not `lda / cmp / lda / sbc / bvs / eor / asl`.
- puff2 on mmemu's C64: 21.64 → 21.06 s (15,538 → 15,555 bytes).

### cc45: a struct with run-time member sizes in an inlined function (#1359)

- A struct defined in a function with a member of run-time size (`struct s { char b[n]; }`) took its
  dimension out of the function's AST the first time the body was lowered. Inlining lowers the body again,
  found no dimension there and made the struct a fixed one: `sizeof` gave 1 and the member offsets were
  static (GTE `20041218-2` aborted). The dimension now goes back into the AST. Test
  `test_vla_struct_inline_xemu.c`.

### cc45: a pointer's + k through (p),y when the pointer is a temporary (#1345)

- `p + k` (k 0-255) used only as load and store addresses is reached as `(p),y` with `ldy #k`, no pointer
  built, now also when p is a temporary: the register allocator keeps p live as long as `p + k`, and a store
  through p no longer counts as an assignment of it. AES's MixColumns reads and writes a row's four bytes
  through one pointer instead of four. aes256 on the MEGA65 at 1 MHz: 17.33 → 16.04 s (4,885 → 4,789 bytes);
  the other benchmarks unchanged.

### ln45 / lib: a 6502's `jmp ($xxFF)` a link error; the library's vectors even

- The 6502 takes `jmp ($xxFF)`'s high byte from `$xx00`, not the next page (the 45GS02 has no such bug): a
  vector the link placed at `$xxFF` sent a C64 program to a wrong address, silently, by layout alone
  (`test_c64_tgi_stack` failed when 4 bytes of the program's code went: `tgi_gen.s45`'s `___tgi_gv` at `$46FF`).
  ln45 now makes it a link error for a 6502 target (`jmp ($46FF) in x.o45: a 6502 takes the vector's high
  byte from $4600 ...`), and the library's vectors in data or BSS that its own files jump through have `.align 2` (13 files; the link check catches any other).
  Test: `src/test/test_ln45_jmpind.sh`.

### cc45: known-bits / demanded-bits width narrowing (#1352)

- **`-fknown-bits`** (from `-O2`): an integer operation is done at the narrowest width (8 or 16 bits) that both
  the bits its uses read and the bits it can have allow. puff2's `(int)(val & ((1L << need) - 1))` is a
  16-bit shift, decrement and and instead of 32-bit ones (puff2 24.4 → 21.6 s, 15813 → 15538 bytes; sieve_bit 2757 → 2732, aes256 5374 → 5343 bytes on
  mmemu's C64). An element index that fits a byte is a byte (sieve_bit's `bitv[k & 7]`). Comparisons of values whose high bytes are known 0 are made on the low bytes, and `x & m`
  is dropped when m keeps every bit x can have. A result some use still reads at full width is narrowed
  only when the operation is costly (a multiplication, a shift by a variable count). Test
  `test_width_narrowing_xemu.c`.
- TypeNarrowing's demanded bits (#547) read a `trunc`, `zext` or `sext` by its real widths (it took only a
  byte of the source; nothing narrowed wrongly from it, since only byte narrowing reads them).

### ca45: `ldy #K` made once before a loop (#1345)

- A loop whose every write of Y is the same `ldy #K`, Y otherwise only an index (cc45's `ldy #0` before each
  store or load through a pointer), gets the `ldy` once on each way in instead of each pass (with `LoopRegs`,
  cc45's `.loop` tags). sieve on the MEGA65 at 1 MHz: 10.72 → 10.04 s; the other benchmarks unchanged. Tested in
  `test_optimizations.sh`; `-Roptimizer` names it `[loop-ldy-hoist]`.

### cc45: scalar promotion and strict aliasing (#1351)

- **`-fscalar-promotion`** (from `-O2`): a scalar at a constant offset from a pointer that a loop does not change
  (`s->bitcnt`, `s->bitbuf`), read and written in the loop, is kept in a temp for it: loaded before the loop,
  stored on every way out, stored back where the loop may read it through another pointer and loaded again
  where it may write it (a store through another pointer, a call). Every store back, in the loop and on the
  way out, is made only when the value changed: a loop that runs no times or does not store the field writes
  nothing. Done where that costs less than the loads and stores it takes away; never for a volatile, a
  union's member or a bit-field. puff2 on the MEGA65 at 1 MHz: 16.55 → 16.08 s (10,976 → 11,479 bytes);
  the other benchmarks unchanged.
- **`-fstrict-aliasing`** (from `-O2`, not at `-Os`; `-fno-strict-aliasing` to turn it off): C's type rules
  for memory. A load of one type (`short`, `int`, `long`, `long long`, `float`, `double`, a pointer) is taken
  not to read an object of another; a character type may read anything. **A program that reads an object
  through a pointer to another type** (`*(long *)&x` of an `int x`) is undefined C and may now see an old
  value in a loop: build it with `-fno-strict-aliasing`, or read through a `char` pointer, `memcpy` or a union.
- Loads carry an alias class in the IR (`Inst::aliasClass`, IR format 14); `short` is told from `int` by its
  spelling (the parser names both `int`).
- Tests `test_scalar_promo_xemu.c` and switch tests.

### Build: the parallel library build's race on c45_stack.lib (#1356)

- ar45 writes an archive beside it and renames it into place, and the library rules no longer delete it first
  (`c45_zp.lib` is copied the same way): a cc45 job still compiling while the library is made again, which
  reads it for `--call-times`, sees the whole old library or the whole new one. It failed now and then with
  `ca45: error: --call-times=…/c45_stack.lib: cannot be read`. Tested in `test_ar45.sh`.

### cc45: a byte load read in the op after it (#1345)

- A byte load whose one use is the `xor` / `and` / `or` / `add` right after it is read by the op itself,
  `eor (p),y` with the other operand in A, where Y is set without A (`ldy #k`, `ldy i`): not `lda (p),y /
  sta t / lda other / eor t`, when the other operand is a computed value (not a variable or a
  constant) and the pointer is one the code computes (not a constant address, a local's or a global's
  address the code generator reads directly, nor an `-finline-vars` site). AES's AddRoundKey is
  `lda (key),y / eor (state),y / sta (state),y`. aes256 on the MEGA65 at 1 MHz: 19.13 → 17.33 s,
  4,917 → 4,885 bytes; the other benchmarks unchanged.
  Test `test_load_op_xemu.c`.

### cc45: a byte loop counter times a power of two kept a byte (#1345)

- A byte `for` counter whose test keeps `k * 2^n` below 256 (`ir::forCounterMax`) scales an element's
  index with `asl` alone (the code generator), and `(int)k << n` is a byte shift whose result is a
  stride-1 element's byte index (the IR): AES's rows `i * 4` with `i < 4` and its RoundKey index, not
  the high byte's `pha / rol / rol / rol / and #3 / tax / pla`. aes256 on the MEGA65 at 1 MHz:
  22.59 → 20.96 s, 5,156 → 5,129 bytes. Test `test_counter_scale_xemu.c`.
- AES's `xtime`, `(x << 1) ^ (((x >> 7) & 1) * K)` (after #1338's rewrite: a shift, an arithmetic
  shift by 7, an and, an xor, next to each other, each value used once), is `lda x / asl / bcc /
  eor #K` (5 bytes), not the sign mask's `tay / asl / sta / cpy #$80 / lda #0 / adc #$ff / eor #$ff /
  and #K / eor` (14). With the above, aes256 on the MEGA65 at 1 MHz: 22.59 → 19.27 s, 5,156 → 4,932
  bytes; the other benchmarks unchanged.
- Fix: a constant expression with a `char` operand kept the char's type after C's promotion:
  `300 + (unsigned char)200` folded to the char 244, not the int 500 (also in `_Static_assert`).
### cc45: a static copy for a constant shift count; static functions inlined on the IR (#1345)

- `StaticInline` (`-fstatic-inline`, `-O2`, not `-Os`): a static function called once in its file (or
  a `ConstArgClone` copy called at most twice), up to 200 IR instructions, is spliced into its caller
  on the IR (ln45's inliner, `IRInline`) after the loop passes, and removed. A leaf with a loop is not
  inlined into a caller that calls anything else (its locals would leave zero page), nor is a nested
  function's parent or a function that calls one (the static chain), nor `noinline`, nor anything with
  `-fno-inline-small-functions`. MEGA65 at 1 MHz:
  crc8 2.00 → 1.46 s, puff2 17.0 → 16.2 s (+373 bytes), aes256 22.6 → 22.5 s.
- Fix: an element address with a constant index (`ADDR_ELEM @g, 0, size`) became `g + index * size`
  without the member's offset it carried (`elemOffset`): a loop over `s.items[i]` that ln45's
  link-time passes strength-reduced started its pointer at `&s`, not `&s.items[0]`.

- A function whose parameter is a shift's count, passed a constant by some calls but not by all with
  one value, gets a static copy for the calls with its most frequent constant, where ConstArgs makes
  the shifts constant (part of `ConstArgClone`, `-O2`, not `-Os`): puff2's `bits(s, 1)` for each bit
  of a Huffman code. puff2 on the MEGA65 at 1 MHz: 21.5 → 17.0 s, +262 bytes.

### cc45: puff2's bit reader, aes256's InvMixColumns (#1345)

- A pointer parameter + a byte constant used only as a load's or store's address stays in the loop
  (LICM): the code generator reads it as `(p),y`; hoisted it was a pointer of its own per call.
- A conditional branch both of whose ways go to one block (an `if` whose arm inlining emptied) is a
  plain branch, and a load through a pointer parameter to nothing volatile whose value nothing uses is
  dropped (a hardware register read for its effect needs `volatile`, as C says).
- A 32-bit load through a pointer at a byte offset is `ldz #k / ldq (p),z` (Z = 0 only before).
- puff2 on the MEGA65 at 1 MHz: 24.3 → 21.5 s, 10,590 → 10,329 bytes; the other benchmarks unchanged.
- An inlined call's join block reached only by falling through from the block before it is merged
  into that block, so CSE reuses even cheap results between inlined calls: AES's `xtime(a)` in each
  `Multiply(a, k)` is made once. aes256 on the MEGA65 at 1 MHz: 6,511 → 5,156 bytes, 23.6 → 22.6 s
  (InvMixColumns 1,809 → 491 bytes).

### cc45: closer to Oscar64 on c-bench-64's sieve and aes256 (#1345)

- A non-static function called in its file always with the same constant loop bound over a global byte
  array gets a static copy with the constant (`ConstArgClone`, `-fconst-arg-clone`, `-O2`, not `-Os`), so
  the fill is a DMA job and the loop a stepped pointer. `LoopPointerBound` takes a bound constant in a
  register and a while loop whose body ends in its step. sieve on the MEGA65 at 1 MHz: 16.1 → 10.7 s,
  1,919 → 2,298 bytes.
- Counted loops of at most 4 passes without calls are unrolled at `-O2` (`LoopUnrollSmall`, `-floop-unroll-small`, not
  `-Os`): aes256 on the MEGA65 at 1 MHz: 26.9 → 23.6 s, +124 bytes.
- A leaf function without a loop called once or twice in its file is inlined up to twice
  `-fmax-inline-ir-size` (not at `-Os`): sieve_bit on the MEGA65 at 1 MHz: 24.3 → 20.0 s, +124 bytes.
- An inlined function's body keeps its own `#pragma cc45 signed_default` mode (it was lowered in the
  caller's).

### cc45: a ZP function's address into every kind of `__fastcall__` destination (#1341)

- In a `-fno-zpcall` file a `__fastcall__` pointer set through a struct member, an array element, `*pp` (a
  variable or a parameter), a struct or array initializer list or a cast got the s2z bridge, and a call through it lost its arguments.
  These now get the function's own address. Each value goes by its own destination: a plain pointer
  argument of a call nested in a ZP routine's argument gets the bridge (the raw rule leaked into it).
- `__fastcall__` is accepted on struct members and before the type in a cast; the constant folder keeps
  it. The two kinds of address comparing unequal, and `return f;` from a function returning a
  `__fastcall__` pointer (still the bridge), are documented as limitations in `doc/bin/cc45.md`.
- New test `test_fastcall_dest_xemu.c` (ZP, stack, stack -O0, stack -O1).

### cc45: an element's invariant index part added before the loop (#1338)

- `b[x + j]` in a loop where `b` and `x` do not change and `j` does (AES's `RoundKey[round*16 + i*4 + j]`)
  is `(b + x)[j]`: `b + x` is computed in the loop's preheader (the new IR pass `AddrElemSplit`,
  `-faddr-elem-split`, on at `-O2`), and a byte `j` is the Y index, `lda (p),y`, instead of a 16-bit address
  built for each byte. aes256 on the C64: 36.4 → 30.9 s; on the MEGA65 at 1 MHz: 32.0 → 26.9 s.
- Test: `test_addr_split_xemu.c` (ZP, stack, -O0, -O2, -O3, -Os).

### cc45: Y indexes a 2D element through a pointer and a hoisted row; xtime without a multiply (#1338)

- `(*p)[j][i]`, with `j` and `i` byte `for` counters whose bounds keep the access within `(p),255`, is
  `Y = (j * row/size + i) * size` computed in a byte at each access, `lda (p),y`: no row address added up in 16
  bits. A row address that LICM hoisted before the inner loop (a temporary) is now the base of `(row),y` too,
  when the allocator's live range for it covers the accesses.
- Found comparing cc45 with Oscar64 on aes256 (#1334): its SubBytes and AddRoundKey built a 16-bit address for
  each byte of the 16-byte state. aes256 on the MEGA65 at 1 MHz: 40.7 → 35.3 s, 7,516 → 7,469 bytes; on the
  C64: 46.6 → 40.2 s, 8,028 → 7,971 bytes.
- A byte's top bit times a constant, `((x >> 7) & 1) * K` (AES's `xtime`), is `(x >>a 7) & K`: the sign mask
  and the constant, no multiply (strength reduction). A signed byte shifted right by 7 or more is its sign
  mask, `cmp #$80 / lda #0 / adc #$FF / eor #$FF`, not 7 shifts. xtime: 25 → 13 instructions.
- With both, aes256 on the MEGA65 at 1 MHz: 40.7 → 32.0 s, 7,516 → 6,404 bytes; on the C64: 46.6 → 36.4 s,
  8,028 → 6,906 bytes.
- Tests: `test_yindex_2d_xemu.c`, `test_xtime_xemu.c` (ZP, stack, -O0, -O2, -O3, -Os).

### cc45/ln45: ZP functions called through plain pointers in stack-convention code (#1335)

- In a `-fno-zpcall` file, `void (*p)(int) = exit; p(42);` pushed 42 on the stack and jumped to the
  ZP-convention `exit`, which read its status from `$10`/`$11`. Direct calls went through the linker's
  `__thunk_s2z_` bridge, but calls through a pointer did not. A ZP function's address taken for a plain
  pointer is now its bridge's, `__thunk_s2z_<f>`, which ln45 makes on demand.
- `__fastcall__` on a function pointer (variable, parameter, typedef) is kept: calls through it use the
  ZP convention and a ZP function's own address goes in it. The library's `__vformat` prototypes declare
  their callbacks this way, and a function's address passed to a library assembly function stays its own.
- New tests: `test_exit_ptr`, `test_exit_ptr_data`, `test_exit_ptr_fastcall` (both conventions).

### cc45: `__builtin_frame_address` is a builtin (#1332)

- `__builtin_frame_address(0)` was a call of a library routine returning whatever `$FD/$FE` held. A
  static-allocation function (the default) keeps no frame there, so the result was another function's frame,
  or crt0's value. cc45 now compiles it: the function gets a frame on the stack (it is not a static-allocation
  function, as with `alloca`) and the result is its frame pointer. Nested frames are in order, a callee's
  below its caller's. Outer levels give 0. It needs no declaration (before: an implicit declaration).
- Test: `test_frame_address_xemu.c` (ZP, stack, -O0, -O1). GCC torture test `frame-address` stays skipped:
  the locals it compares belong to static-allocation functions.

### The C64 target: its benchmarks, the undocumented instructions' test, the C64 Ultimate's random source (#1334)

- `run_bench.py --target c64` builds the 6502 compiler benchmarks with `cc45 --target=c64` and runs them on
  mmemu's PAL C64 (its phi2, bad lines taken). Every one gives the right result. The report (sizes and times
  on the MEGA65 and the C64, with `-fundocumented`, beside cc65, llvm-mos and Oscar64; where the time goes) is in
  `doc/architecture/benchmarks.md`: the C64's programs are 7-31% larger than the MEGA65's, smaller than cc65's
  in every benchmark but puff2, faster than cc65's in six of ten. Most of the C64's extra time is the
  library's 32-bit multiply and divide (pi 16x the MEGA65's time, fact 7.7x), the float calls' zero-page save
  around the BASIC ROM, and the lowered 32-bit arithmetic. `-fundocumented` saves at most 70 bytes and 1%.
- `src/test/undoc6502.py`: each stable undocumented instruction in each mode ca45 assembles (13
  instructions, 61 opcodes, 267 cases) run on a C64 and checked against a model of the NMOS 6502; on mmemu
  (`--mmemu`) or a C64 Ultimate through its REST API (`--c64u HOST`). All 267 pass on mmemu and on a real C64
  Ultimate (firmware 3.14, core 1.47): it runs them as an NMOS 6510 does. `test_c64.sh` runs it on mmemu.
- `<c64u.h>`: `uci_random(buf, n)`, the Ultimate's hardware random bytes (the network target's `GET_RANDOM`,
  the Wi-Fi module's generator: -1 with Wi-Fi off or an older module firmware), and `c64u_random(buf, n)`,
  which falls back to `crypto_random` without them (and says which it gave). Test: `test_c64u.c`'s new check
  (the fallback, on mmemu's Ultimate and a C64).

### Library: exit's status with no atexit handler (#1329)

- `exit(n)` took its status from A/X instead of `$10`/`$11` whenever the program registered no `atexit`
  handler. The `.linkif ___atexit_run` piece that the linker drops in that case also held the load of
  `$10`/`$11`. A C caller usually left the status in A/X, so it mostly went unseen; a hand-written caller,
  or `exit` called through a pointer in the stack convention, exited with whatever A/X held (GCC torture test
  `pr54937`: `$21E8`). The load now comes before the piece. (A pointer to `exit` in the stack convention
  still skips ln45's thunk, so its status is lost: #1335.)
- GCC torture test `frame-address` is skipped: cc45's locals are static, and `__builtin_frame_address` is not
  the caller's frame (#1332). It passed only while one of its pointer comparisons was signed (until #1233).
- Tests: `test_exit_status.c` (both conventions), `test_exit_asm.c` (ZP: fails without the fix).

### cc45: an array cast to a struct pointer, indexed, steps by the struct's size (#1328)

- `((struct S *)buf)[i]`, a cast to a pointer to a struct, union or fixed-point type, indexed: the
  element size came from the pointee's IR type, which for an aggregate is no scalar, so the index
  stepped by 2 instead of `sizeof(struct S)` (and `((struct S *)buf)[3]` was `buf + 6`), silently, at
  every optimization level. It now comes from the cast's type name, as for `struct S *p = ...; p[i]`
  and `(struct S *)buf + i`. Casts to scalar pointers (`(unsigned char *)`, `(long *)`) were right.
- Test: `test_cast_struct_index_xemu.c` (ZP, stack, -O0, -O1; fails with v1.8.5).

### deploy45 u64, dbg45 --u64: uploads deleted from the Ultimate's /Temp
- The C64 Ultimate (firmware 3.14) keeps every POST body as `/Temp/tempNNNN` and never deletes it; with some 300 there
  every upload is refused (the cause of the refusals the DMA fallback works around). deploy45 u64 (a PRG) and dbg45's
  `run` list `/Temp` over the Ultimate's FTP server before the upload and delete the new files after (`--keep-temp`
  leaves them). `u64WriteMem` puts up to 2 KB in the URL (no file), and deletes a larger POST's file.
- dbg45's `run` waits for the `READY.` after the Ultimate's `LOADING`, not the boot screen's.
- The refusal's error says to delete the files in `/Temp` (or power-cycle).
- `<c64u.h>`: `udos_stat` works on the real Ultimate (the firmware reads the name up to a 0 it does not add itself);
  `udos_fstat` on a file being written gives the size it had when opened. Checked on a C64 Ultimate (firmware 3.14):
  `<net.h>` (TCP, DHCP info, by name), `<http.h>` (redirect, chunked, Content-Length) and the `udos_*` calls.

### tune45 convert --sid: a PSID file for a C64's SID (#1323)

- `tune45 convert music.txt --sid -o music.sid`: a PSID v2 file of the C64 library's tune player and the tunes
  (a song a tune) at `--load-at` (default `$1000`), behind a driver (`lib/tools/psid_c64.s45`, built as
  `lib/build/c64/psid_c64.o45` and installed beside `c64.lib`): init clears the player's BSS, sets `$02A6`,
  does `sid_init`'s work and `tune_play(tunes[A])`; play is `tune_update`. The header: `--name`, `--author`,
  `--released`, `--tune` the start song, PAL or `--ntsc`, the 8580 or `--6581`. Digi voices and voices past
  the third are left out with a warning; an image past `$CFFF` is refused.
- `tune45 trace tune.sid`: a .sid's own player run, its SID registers after each play call, as `trace` prints.
- Tests (test_tune45.sh): the header; SID 1's registers of the .sid the model's for 300 frames, four tunes,
  plain and coded, PAL and NTSC; the warning and the error; sidplayfp plays it (when installed).

### deploy45 u64, dbg45 --u64: an Ultimate that refuses uploads

- A C64 Ultimate (firmware 3.14) may refuse every POST body after many uploads in a session ("Cannot open file",
  "Could not read data from attachment") until it is power-cycled; `PUT machine:writemem` with the bytes in the URL
  still works (found by m65ide #116). U64Http.cpp: `u64WriteMem` falls back to it (128 bytes a request),
  `u64LoadByDma` loads a PRG that way (reset, the old screen's `READY.` gone, then `READY.`, the bytes, read back,
  BASIC's pointers for `$0801`, `RUN` in the keyboard buffer). `deploy45 u64` runs or loads a PRG by DMA when the runner refuses it, and says to power-cycle for
  a CRT, SID or disk image; dbg45's Ultimate target loads by DMA and writes memory and breakpoints through the URL.
- Tests: u64_mock.py `--refuse-uploads` (and `runners:run_prg`); test_dbg45_u64.sh's whole session with uploads
  refused; test_deploy45.sh: a PRG run and loaded by DMA (checked in the C64's memory), the SID's error.

### C64 target: files on a C64 Ultimate (#1241)

- `<c64u.h>` (stdlib/c64u_dos.c): the Ultimate Command Interface's DOS target: `udos_open` (FatFs's modes:
  `UDOS_READ`, `UDOS_WRITE`, `UDOS_CREATE_NEW`, `UDOS_CREATE_ALWAYS`, `UDOS_OPEN_ALWAYS`), `udos_read`,
  `udos_write`, `udos_seek`, `udos_close`, `udos_stat`, `udos_fstat` (size, FAT date and time, attributes,
  name), `udos_remove`, `udos_rename`, `udos_mkdir`, `udos_chdir`, `udos_getcwd`, `udos_dir` (an entry a
  callback: READ_DIR sends one reply part an entry) and `udos_status`; failures -1 with errno from the
  Ultimate's text.
- Tests: test_c64u_dos.sh runs test_c64u_dos.c on mmemu's c64u with a fresh host directory as /Usb0 (every
  call; the directory checked from the host afterwards), and without the interface, in both conventions.

### C64 target: `<net.h>` on a C64 Ultimate (#1241)

- stdlib/net_u64.c (C64 library): `<net.h>`'s sockets over the Ultimate Command Interface's network target,
  the Ultimate doing TCP/IP: `net_init`, `net_info`, `net_config`, `net_dhcp`, `socket`, `connect`, `send`,
  `recv`, `sendto`, `recvfrom`, `closesocket`, `net_nonblock`, `net_timeout`, `shutdown`, and
  `net_connect_host` (by name, resolved by the Ultimate). `bind`, `listen`, `accept`: `EOPNOTSUPP`.
- stdlib/http_u64.c: `<http.h>`'s `http_get` / `http_info` in C over those sockets (redirects, chunked bodies,
  Content-Length, `http_header`); `https://` gives `EPROTONOSUPPORT`. It replaces the 45GS02 client
  (http.s45, which needs `gethostbyname`) and its glue in the C64 library.
- Tests: test_c64u_net.sh runs test_c64u_net.c on mmemu's c64u (its network target uses the host's sockets)
  against a local TCP echo server, in both calling conventions.

### C64 target: peepholes with the undocumented instructions (#1241)

- `cc45 --target=c64 -fundocumented` (ca45 `-fundocumented`): once the layout settles, `lda`/`tax` and
  `ldx`/`txa` become `lax`, `dec`/`cmp` `dcp`, `inc`/`sbc` `isc`, `asl`/`ora`, `rol`/`and`, `lsr`/`eor`,
  `ror`/`adc` `slo`, `rla`, `sre`, `rra`, and `txa`/`sec`/`sbc #n`/`tax` `txa`/`sbx #n`/`txa` where V is not
  read after it. Never across a branch target.
- The lowering's liveness scan is a function both passes use.
- Measured: 73 bytes saved over 100 of the xemu suite's programs for the C64 (216 KB); the C64 suite passes with it
  (914 cases). Tests: test_target.sh (each pattern, a label kept, V read), c64_cases.txt (three programs).

### basic45: BASIC V2 programs for the C64 (#1312)

- `basic45 --c64` (`--machine c64`): the C64's BASIC V2 tokens only (`$80`-`$CB`), loaded at `$0801`; a BASIC 65
  keyword is an error naming it. Labels, long names, block IF, procs, SELECT and the preprocessor lower to plain
  V2 lines. A BASIC 65 keyword is reported at its line (`file:line:1: error: ...`, every such line; `--validate`
  too). `--decompile --c64` reads a C64 program with V2's table (a token above `$CB` warned of).
- A tokenizer's error is a message (`file: error: ...`, exit status 1), not an abort.
- Tests: test_basic45.sh tokenizes, decompiles back and runs a structured program on mmemu's C64.

### C64 target: a C64 Ultimate's turbo and command interface (#1241)

- `<c64u.h>` (lib/stdlib/c64u.c): `c64u_turbo_regs`, `c64u_turbo`, `c64u_turbo_set` (the Ultimate's 16 speeds,
  1-64 MHz; the nearest at or below) and `c64u_badlines`, through $D030 / $D031 ("U64 Turbo Registers" and
  "TurboEnable Bit" turbo control); `uci_present`, `uci_command` and `uci_identify` on the Ultimate Command
  Interface ($DF1C-$DF1F), beside an REU.
- Tests: `test_c64u.c` on a C64, a C64 Ultimate with both off, both on (in both conventions, one with a 2 MB
  REU too) and with TurboEnable Bit.

### ca45: the 6502's undocumented instructions (#1241)

- `--cpu 6502x` / `.cpu 6510x` (also `6510x` / `6502x`): the NMOS 6502's stable undocumented instructions, `lax`,
  `sax`, `slo`, `rla`, `sre`, `rra`, `dcp`, `isc`, `anc`, `alr`, `arr`, `sbx` and the `nop`s with an operand, in all
  their modes. Without it the names are not instructions (a label can be called `lax`). A file using them is not
  optimised. `--target=c64` takes them too. Unstable ones (`ane`, `lxa`, `sha`, `shx`, `shy`, `tas`, `las`) stay
  `.byte`.
- `objdump45 --source --cpu 6510` writes them by name under `.cpu 6510x`; the output assembles back to the same
  bytes.
- The in-process assembler (`Ca45Lib`) takes `cpu = "6502x"` and reads `.cpu 6510x` sources; one source's setting
  does not carry to the next.
### dbg45 on a C64 Ultimate (#1308)

- `dbg45 --u64 HOST [--u64-password P]` debugs a C64 program on a C64 Ultimate (or an Ultimate 64) over its REST
  API: breakpoints, stepping, the call stack, variables, pause, the Debug Adapter Protocol, as in xemu.
- The API has no CPU monitor, so the program brings one: `lib/c64/dbgmon.s45` (BRK on `CBINV`, a pause wedge on
  `CINV`, a mailbox laid out as m65ide's #60 monitor's), which `ln45 -g --target=c64` links (`--no-dbgmon`: not)
  and `crt0_c64` starts. Breakpoints are BRKs dbg45 writes; steps put temporary BRKs where the instruction can go.
- dbg45's machine is an interface (`include/DbgTarget.hpp`): xemu's monitor or `U64Target`. deploy45's HTTP
  client moved to `U64Http` for both.
- `src/test/test_dbg45_u64.sh`, against `src/test/u64_mock.py` (the REST API answered by mmemu's `c64u`).
### C64 target: unpack() by 6502 code (#1307)

- `<unpack.h>` on the C64: 6502 decoders of pack45's formats 1 and 2 (`lib/c64/unpack.s45`, `unpack1.s45`,
  `unpack2.s45`): no DMA, in the C64's 64 KB (a stream, source or destination at `$10000` or above gives
  `UNPACK_ERROR`), in place, chosen as on the MEGA65 (`UNPACK_FORMAT1` / `UNPACK_FORMAT2`). Format 1 is 224 bytes
  and writes about 7 cycles a byte; format 2 538 bytes, about 28 cycles a pixel. pack45.md compares them with the
  MEGA65's.
- `test_c64_unpack` (both formats, in place, `unpack_to`, beyond 64 KB, both conventions); its streams come from
  `src/test/gen_c64_unpack_stream.sh`, and `test_target.sh` checks the committed header is current.
### Language server: completion and hover by CPU (#1309)

- An assembly file's CPU comes from its `.cpu`, else `--cpu` / `--target` in `m65.asflags` (`m65.target`). For the
  6502 completion and hover offer only its 56 documented instructions, with 6510 cycle counts; with
  `--target=c64` the 45GS02's instructions stay (ca45 lowers them), marked "(lowered)".
- The machine's ROM and I/O names (`lib/symbols/c64.sym`, `mega65.sym`) in operand completion and hover
  (`data/machine-symbols.json`, made by `gen-data`).
### C64 target: the REU, far memory on it and fast memcpy (#1305)

- `<reu.h>` (new, the C64's): `reu_init()` finds a RAM Expansion Unit (a 17xx, an Ultimate's, a C64 Ultimate's,
  VICE's) and counts its 64 KB banks (0: none); `reu_banks`, `reu_stash`, `reu_fetch`, `reu_mem`, `reu_chunk`.
- The far memory API on the C64 works on the REU: far bank 0 is the C64's RAM, banks 1-255 the REU's
  (`dma_copy_far` / `dma_fill_far` are REU transfers, REU to REU through a 64-byte buffer, overlap kept);
  `far_malloc`'s heap is banks 4 and 5 (NULL past the REU's end). `__far` accesses stay the MEGA65's.
- `memcpy`, `memmove` and `memset` of 32 bytes or more go through the REU once `reu_init` found one (a 3000-byte
  copy about 6 times as fast), in 1 KB chunks so interrupts wait at most about 1 ms; a program that never calls
  `reu_init` links none of it.
- `test_c64_reu` (no REU, 256 KB, 2 MB, 16 MB) and `test_c64_reumem` (sizes about the threshold, overlap both
  ways, small chunks, the CPU's loops, the speed).
### Examples for two machines (#1310)

- The examples (the `examples/` submodule) are in three places: `examples/c/` the portable ones, built for the
  MEGA65 by `make` and for the C64 by `make MACHINE=c64` (`c64u`: a C64 Ultimate); `examples/mega65/` the 38 that
  need the MEGA65's own hardware (with the disks, `mega65/disk`); `examples/c64/` the C64's (`c64/c/sid_tunes`: a
  tune on one SID, on two with a C64 Ultimate's `sid_detect`). The docs' and tests' paths follow.
- `test_examples.sh` builds the portable examples and `c64/` for the C64 and runs some on mmemu's C64 and C64U
  (when it is installed).

### C64 target: the tune player, and a C64 Ultimate's SIDs (#1302)

- `<audio_tune.h>` on the C64: tune45's tunes play as on the MEGA65 (the same data, plain or coded; PAL or NTSC
  from the KERNAL's `$02A6`; no digi voices). Its writes match `tune45 trace --mono`'s frame by frame.
- `<audio_sid.h>` on the C64 sends each chip to its own address. A stock C64 has SID 1 at `$D400`; with `-DC64U`,
  `sid_detect()` finds the SIDs a C64 Ultimate maps at `$D420`-`$D7E0` (told apart from `$D400`'s mirrors and from
  open bus) and makes them chips 1-3, so a tune's voices 3-11 sound there. `sid_set_bases()` names them instead
  (`$DE00`-`$DFE0` too, which `sid_detect` leaves to the REU and the command interface), `sid_chips()` counts them;
  a chip mapped later gets its registers from the shadow copy.
- ca45: `bit abs,x` / `bit zp,x` for the 6502 (the 65C02's mode, lowered through `$04`).
- Fixed: on the C64, a `__zp` variable without an initial value started with BASIC's byte at its address;
  crt0_c64 now fills the program's zero page as it fills BSS (`test_c64_zpvars`).
- The C64's cases may name a machine (`c64u` and its monitor's commands, such as `sids ultisid2addr $D420`):
  `test_c64u_tune_*` play the tune with three SIDs.

### C64 target, phase 4: installing, documenting and editing for the C64

- `make install` (and the release archives) install the C64's libraries, `lib/cc45/c64/c64.lib` and
  `c64_stack.lib`, which an installed `cc45 --target=c64` links; `src/release/package.sh` checks that the unpacked
  archive builds a C64 program in both conventions.
- `doc/guide/getting-started-c64.md` (new): a first C64 program, running it (VICE, a D64, an Ultimate 64, a MEGA65
  in C64 mode), what differs from the MEGA65, the C64's hardware in the library, what is not there, assembly; its
  commands run in `make test` (`test_guides.py`).
- The language server and the VS Code extension: `m65.target` (`"mega65"` or `"c64"`) gives cc45, ca45, cl45 and
  al45 `--target=<name>` unless `m65.cflags` / `m65.asflags` name a target. A tool's message without a place in
  the file (`cc45: warning: ...`, `ln45: warning: ...`) is shown with its own severity at line 1 instead of as an
  error, and `--target=c64`'s "work in progress" note is left out.
- `<tgi.h>` on the C64: `tgi_setpattern` / `tgi_setpattern_mono` / `tgi_setsolid` and `tgi_getimage` /
  `tgi_putimage` (a pixel at a time through the bitmap drivers; `tgi_pattern.s45` and `tgi_image.s45` with
  `__C64__` variants, the MEGA65's objects unchanged); `test_c64_tgi.c` checks them.

### C64 target, phase 3: `<tgi.h>` on the C64

- The VIC-II's bitmaps as TGI drivers: `"c64-hi.tgi"` (`tgi_stddrv` / `tgi_static_stddrv`, 320 x 200, two colours a
  cell) and `"c64-mcm.tgi"` (`tgi_static_mcm`, 160 x 200 multicolour), the MEGA65's `tgi_bmp.s45` with `__C64__`
  variants: the bitmap at `$E000` under the KERNAL ROM (pixels read with the ROMs banked out), the cells' colours
  at `$CC00` (VIC bank 3), colour RAM at `$D800`. Lines, bars, circles, ellipses, arcs, polygons, `tgi3d`, bitmap
  text (the character ROM's font, `c64/charrom.s45`) and vector fonts; `tgi_load_driver` knows both names.
- `c64/tgi_setup.s45`: the C64's `tgi_install` / `tgi_init` / `tgi_done` / pages (generic drivers, one page);
  `tgi.c`, `tgi_gendraw.c`, `tgi_load.c`, `tgi_pixel.s45`, `tgi_arc.s45`, `tgi_text.s45` build for the C64 (the
  math unit through `mathu.inc`). The MEGA65's objects are unchanged.
- Not on the C64 yet: `tgi_getimage` / `tgi_putimage`, `tgi_setpattern`, the text drivers.
- Test: `test_c64_tgi.c` (both drivers, both calling conventions) in `src/test/c64_cases.txt`.

### C64 target, phase 3: the C64's hardware libraries

- `<c64.h>` (new): the VIC-II, SID and CIA 1 / CIA 2 as register structs (`VIC.border`, `SID.voice[0].ctrl`,
  `CIA1.pra`), their bits, the colours, `VIC_BANK` / `VIC_ADDR`, the memory map's and the KERNAL's fixed
  addresses, `key_pressed`. An error on the MEGA65. The key codes move to `<cbm_keys.h>`, which `<mega65.h>`
  includes (unchanged).
- `<conio.h>` on the C64: `conio.s45` with `__C64__` variants (the MEGA65's objects unchanged): the 40 x 25 screen
  at the KERNAL's screen page and colour RAM at `$D800` through 16-bit pointers, fills and scrolling as loops,
  `videomode` / `conio_set_width` 40 x 25 only, `bgcolor` / `bordercolor` returning 4-bit colours.
- `<input.h>` on the C64: keys from the KERNAL's buffer (`$C6`, GETIN), `input_modifiers` from `$028D` (as
  `$D611`'s left SHIFT, MEGA and CTRL bits), paddles and the extra joystick buttons through SID's POT lines.
- `<sprites.h>` on the C64: the VIC-II's sprites (an image's pointer at the screen page + `$3F8`, its address's
  bits 6-13 in the VIC bank; positions to 9 bits); the VIC-IV's extras do nothing there.
- `<audio_sid.h>` on the C64: one SID (`SID_CHIPS` 1, `SID_VOICES` 3: `$D420`-`$D7FF` only repeat it), the
  video standard from `$02A6`.
- Tests: `src/test/c64_cases.txt` (`run_c64_cases.py --extra`) holds the C64's own cases: `test_c64_conio.c`,
  `test_c64_hw.c` (`<c64.h>`, sprites, SID), each in both calling conventions.

### C64 target, phase 3: the libraries

- The library's assembly reaches the MEGA65's multiplier and divider through `lib/stdlib_asm/mathu.inc`'s names
  (`MU_A`, `MU_B`, `MU_P`, `MU_Q`, `MU_FRAC`; `MU_MUL` / `MU_DIV` / `MU_DIVI` before a result is read, nothing on the
  MEGA65, whose objects are unchanged byte for byte). On the C64 they are a block of RAM and `lib/c64/mathu.s45`
  computes the product or quotient in software when asked, keeping the last inputs and result (a second read costs
  a compare). Converted: `itoa`, `utoa`, `ltoa`, `atoi`, `strtoul`, `scanf_core`, `malloc` (`calloc`, `free`,
  `heapinfo`), `sort` (`qsort`, `bsearch`), `container`, `rand`, `time_cal` (`gmtime`, `mktime`, `strftime`),
  `poly_core`, `fe25519`, `ed25519_sign`.
- New in the C64 library (`lib/build/c64/`): those, `bitset`, `ringbuf`, `list`, `chacha_core`, `sha_core`,
  `sha512_core`, `crc32`, `crypto_random`, `cbm_dos_name`, and the C files `bcd`, `__builtin_bits`,
  `__builtin_overflow`, `clock_time`, `stdio_io`, `stdio_seek`, `stdio_update`, `cbm_seek`, `path`. C64 versions of
  hardware routines: `rom_call` (a jump to the KERNAL, always mapped in), `key_pressed` (CIA 1's matrix: the
  `KEY_*` codes are the C64's), `clock_us` (the jiffies and CIA 1's timer A). `clock()` is the jiffy clock
  (`CLOCKS_PER_SEC` 60); `rtc_read`, `time` and `clock_settime` use CIA 1's time of day (the date 2000-01-01);
  `rand` before `srand` and `crypto_random` take their entropy from the CIA timers, the raster line and SID voice 3.
- ca45 `--target=c64` lowers `see` (nothing), `bit #imm`, `jmp (abs,x)` (through `$03`/`$04`), `smb`/`rmb`, and
  `tsb`/`trb` whose Z flag is read; a `jmp` out of the file or into another procedure counts as a tail call (the
  flags not live), and a simulated instruction's lowered operand may be used more than once (its relocation
  copied: `bfins` on an absolute address). No base-page warnings for 6502 code (it has no base page register).
- Tests: `run_c64_cases.py` allows 500M steps (the software divisions make the longest cases 5-6 times the MEGA65's
  instruction count); `test_c64.sh`: 888 pass, `c64_known_failures.txt` lists the rest by reason (no "library
  missing" left).

### C64 target, phase 2: a software stack, the stack convention and floats on the C64

- cc45 `--target=c64` puts functions' stack frames on a software stack: `__csp` at `$8E`/`$8F`, from
  `__soft_stack_top` (`$A000`, crt0_c64.s45; a program may define it) down. The prologue lowers `__csp` by the frame
  and sets FP (`$FD`/`$FE`) to it; the epilogue sets `__csp` from FP (alloca's blocks go too). The high byte is
  stored first going down and the low byte first going up, so an interrupt never finds `__csp` above live data.
  Page 1 keeps return addresses, the caller's FP and the stack convention's arguments: a function taking arguments
  there (variadic, `-fno-zpcall`) keeps their address in its frame for its parameters and `va_start`; a function
  whose labels a nested function's `goto` reaches keeps its page-1 SP at FP - 1 for that `goto`. Variable-length
  arrays save and restore the software stack's pointer (the register `CSP`, SP elsewhere). `alloca` for the C64
  (`lib/c64/alloca.s45`) takes its blocks from it. `-fhw-stack-frames` keeps the frames on page 1 (with the warning
  over 64 bytes).
- The stack calling convention (`-fno-zpcall`) works on the C64, with `lib/build/c64/c64_stack.lib` (the C library
  compiled for it, the assembly shared, as `c45_stack.lib`: a pointer to a library function is then a stack-convention
  one).
- Floats on the C64 through its BASIC ROM (`lib/c64/float_rom.s45`, stdlib_asm/float_rom.s45's interface): MOVFM,
  FADD/FSUB/FMULT/FDIV, FCOMP (an exact compare), SIN ... SQR, FOUT. The ROM's zero page ($07-$2A, $4E-$72) is the
  program's there: each routine saves it and puts it back; BASIC's error vector points at the routine while the ROM
  runs, so an error gives the largest float (or 0) instead of ending the program. The MEGA65's exponent scaling
  keeps add/sub/mul/div from overflowing. `f32scale` joins the C64 library; `__fixed` multiply and divide in software
  (`lib/c64/fixed.s45`: 32 x 32 -> 64 bits and 64 / 32 bits).
- The library's assembly takes its 5 temporary base-page bytes from `LIBTEMP` (`lib/stdlib_asm/libtemp.inc`: `$F6`
  on the MEGA65, unchanged; `$88` on the C64, where `$F5`-`$FA` are the KERNAL's and its interrupt rewrites `$F5`/`$F6`):
  `vector`, `f32cpy`, `f32cpz`, `hashmap`, `basic_dos`, `basic_args`.
- al45 / cl45: `mega65-bp-unreserved` (the MEGA65's base-page layout) is not checked in 6502 code (`.cpu 6502`,
  `--cpu 6502`).
- Tests: `test_c64.sh` runs the stack-convention cases too: 816 pass; `c64_known_failures.txt` lists the rest by
  reason.

### C64 target, phase 1: C programs built for and run on a C64 (`cc45 --target=c64`)

- ca45 `--target=c64` lowers the 45GS02 code to the 6502's (plain `--cpu 6502` stays strict). Statements
  (`src/main/Assembler6502Lower.cpp`): Z is the byte `$02`, `$03`-`$04` scratch; `bra`, `bbr`/`bbs`, `ldz`/`stz`/`taz`
  ..., `phx`/`phy`/`phz`/`plx`/`ply`/`plz`, `phw`, `inw`/`dew`/`asw`/`row`, `neg`/`asr`, `tsb`/`trb`, `(zp),z`, and the
  Q instructions (`ldq`, `stq`, `adcq` ..., `cpq`, shifts, `inq`/`deq`, `(zp),z` too), each with the flags the 45GS02
  leaves when they are read (a liveness scan picks free registers, else saves them). Simulated instructions'
  expansions (M65Emitter's 6502 mode, checked after assembly), `.cpu 45gs02` in a library source, long branches
  (the opposite branch over a `jmp`, once the layout has settled). A lowered sequence keeps `noOpt` through every
  optimizer pass. `[zp],z` (far memory) and the hardware multiplier/divider are errors.
- cc45 `--target=c64`: multiplication and division always call the library (constant factors still shifts and
  adds when smaller); a symbol's address pushed with `lda`/`pha`; the base page laid out for the KERNAL (`$70`-`$83`
  the functions' blocks, `$84` the 32-bit temporary, `$88` the library's); a warning for a stack frame over 64
  bytes (the 6502's 256-byte stack: the software stack is phase 2). cc45 links `lib/build/c64/c64.lib`.
- ln45 `--target=c64`: its own code is the 6502's (the base-page save/restore wrappers move Z through `$02`, the
  stack-call thunks `ldy #1` for `tsy`); section variables with initial values (DMA) are an error.
- `lib/crt0_c64.s45` (KERNAL mode: saves and restores `$02`-`$8F`, `$01` and SP; the exit status at `$03FC`) and
  `c64.lib` (`make -C lib c64`): software multiply/divide (`lib/c64/divmod.s45`), CPU-loop `memcpy`/`memset`/
  `memmove`, `__chrout`, and the library sources that use no MEGA65 hardware (`lib/c64/asm.list`, `c.list`).
- ca45's object writer (`-c`) writes a simulated instruction's expansion in the 6502's instructions too, as pass 2
  sized it.
- Tests: `test_c64.sh` builds the xemu suite's programs with `--target=c64` and runs them on mmemu's C64
  (`run_c64_cases.py`): 420 pass; `c64_known_failures.txt` names the rest with their reasons (floats, MEGA65
  hardware, far memory, networking, library still missing).

### C64 target, phase 0: `--target=mega65|c64` on cc45, ca45 and ln45

- `include/Target.hpp`: the machine's CPU, predefine, BASIC start, `-prg` address and RAM end. `mega65` stays the
  default (also from `CC45_TARGET`), so nothing changes without the option.
- cc45 `--target=c64`: `__C64__` in place of `__MEGA65__` / `__45GS02__`, `__C64U__` with `-DC64U` (the C64
  Ultimate's features in the library: one library and one target for both); the target in `CodegenOptions` and the
  IR record (format 12, for ln45's code generation), in the object (`cc45.target.c64`), in ca45's arguments
  (`--cpu 6502`) and ln45's. The code generator still emits 45GS02 code: work in progress, and a warning says so.
- ca45 `--target=c64`: `--cpu 6502` with `__C64__` defined.
- ln45 `--target=c64`: `10 SYS2061` at `$0801`, the code at `$080D`; `-prg` at `$0801`; RAM to `$9FFF`; an object of
  another target refused.
- Tests: `test_target.sh` (17 checks; a hand-written 6502 object linked for the C64 and run on mmemu's C64).

### CI: macOS re-runs at once, and for the release too (#1292)

- `macos-rerun.yml` runs a macOS run whose job no runner took again at once, not after 5 minutes asleep on an Ubuntu
  runner (the new attempt queues for a runner as the first did), and does the same for the release workflow
  (`release.yml`): its failed jobs and those after them (publishing) again, up to two more attempts.

### `make test` checks the language server's tables

- `src/test/test_lsp_data.sh`, a `make test` step: `gen-data.mjs` writes the tables into `build/test/lsp_data`
  (its new `GEN_DATA_OUT`), and they must match the committed `tools/ide/lsp-server/data/`, which must match
  `dist/data/`: IDE Tooling's "LSP Server Data Up to Date" check, before a push. A function added to a header
  without the tables made again (#1282 turned main red) fails there, naming it. Skipped, saying so, without
  Node.js.

### Every shipped vector font checked, and shown (#1290)

- `src/test/check_hershey_fonts.py` (in `test_font45.sh`): each `lib/build/fonts/*.vfn` draws exactly its `.jhf`'s
  strokes (a move to where the pen already is left out: font45 joins strokes), with its widths, top and bottom. All
  31 pass; before, only `futural` was drawn.
- `font45.md` shows a sample line of every font (`doc/examples/images/hershey-fonts.png`, made by
  `tools/fonts/hershey_sheet.py`).

### `font45 path`: where the library's vector fonts are (#1289)

- `font45 path NAME` prints the path of the shipped vector font NAME (`futural` or `futural.vfn`), found beside the
  binary as the library is (the build tree's `lib/build/fonts`, else an installed `lib/cc45/fonts`); `font45 path`,
  the directory. An unknown name is an error listing the fonts. A Makefile puts a font on its disk with
  `disk45 add game.d81 "$(font45 path futural)" FUTURAL.VFN -t usr`.

### `font45 preview` of a glyph set (#1291)

- `font45 preview --fcm` / `--ncm` (with `--palette`, `--gradient`, `--shadow`, `--edge`, `--tall`) shows the glyph
  set as a program will: made as `convert` makes it, then drawn back from its bytes as the VIC-IV reads them (a byte
  or a nibble a pixel, a `--tall` cell's odd rows from its second character), each entry in the MEGA65's boot
  palette, entry 0 transparent; `--text` laid out as `font_put_cells` puts it. Before, `preview` ignored `--fcm` /
  `--ncm` and drew the source font. Test: `check_cell_preview.py` (the preview's pixels against the bytes, decoded
  on its own).

### cc45 / ca45: a striped element updated in place; loop indexes in Y across 16-bit compares (#1272)

- `a[i].m += v` (also `-=`, `&=`, `|=`, `^=`, `++`, `--`) on an integer element or member of a `__striped` array,
  with `v` a literal, an integer variable, a striped integer element or a cast: the element's bytes op `v`'s in the
  element's width, with no hidden local in memory. `+`, `&`, `|`, `^` with the element read used only there and the
  value only stored back: `v` into A / X, then `clc` / `adc a,y` / `sta a,y` / `txa` / `adc a+N,y` / `sta a+N,y`.
  `m[i].hp--` is `dec a`.
- ca45's loop registers take a loop with `cmp.16 .AX, mem` or `sxt.8` (A and X only); cc45 offers the bytes of the
  function's own base-page block (`.zar`) too. An insertion sort's `j` stays in Y (`dey`, not `dec` / `lda` of a
  byte). A byte the loop only stores, or reads only just after storing it, gets no register.
- ca45's base-page liveness: `sxt.8` / `sxt.16` read no byte, so the stores before a sign extension can go.
- A striped byte only compared, masked, stored or sign-extended is loaded without `ldx #0`.
- Against Oscar64 1.32 (-O2): `mobs` 18,743 → 10,252 CIA ticks and 819 → 745 bytes (Oscar64: 15,315; with its
  opt-in `__striped`, 11,510); `ssort` 12,327 → 10,032 ticks and 571 → 563 bytes (Oscar64: 22,453; `__striped`,
  10,126). The seven other benchmarks are unchanged (`matmul` 6 bytes larger, same ticks).
- Tests: `test_striped_xemu.c` case 13 (seven modes), `test_optimizations.sh`.

### cc45: `-fauto-striped`, a static array striped by itself at -O2 / -O3 / -Os (#1272)

- A `static` array (file scope or a `static` local) of 2 to 256 elements of 2 bytes or more is kept as if declared
  `__striped` when every use in the file is `a[i]`, `a[i].m` or `sizeof`, no other declaration has its name, no `asm`
  names it, and its run-time indexes are at least as many as its constant ones (a struct: no bit-field, member array
  or union, no element copied whole; no address in its initializer). Global arrays are never striped. On from -O2 and
  at -Os; `-fno-auto-striped` keeps arrays as written; `-Roptir` lists the decisions.
- A 200-element `static unsigned int` array's sum, fill and insertion sort (-O2): 276 → 141 bytes. The library
  (objects with a striped array): 19,544 → 19,326 bytes (`hw_raster_cb` 694 → 576, `tgi_polygon` 4,105 → 4,031,
  `strtof` 1,384 → 1,366). Against Oscar64 1.32 (-O2), two new benchmarks: `ssort` (a 200-element `static unsigned
  int` insertion sort) 34,183 → 12,327 CIA ticks and 699 → 571 bytes (Oscar64: 22,453 ticks, 998 bytes; with its
  opt-in `__striped`, 10,126 and 903); `mobs` (64 structs updated 50 frames) 22,390 → 18,743 ticks (Oscar64: 15,315;
  `__striped` 11,510). The seven benchmarks are unchanged (their arrays are global, over 256 elements or
  two-dimensional).
- Tests: `test_auto_striped_xemu.c` (seven modes, `-fno-auto-striped` among them), the decisions in
  `test_optimizations.sh`.

### cc45: a `__striped` array's element through Y, `a[j - 1]` with the -1 in the address, read once (#1272)

- A byte or 16-bit element (or member) of a `__striped` array is read and written with the index in Y: `ldy i` /
  `lda a+N,y` / `tax` / `lda a,y` (not `ldx i` / `lda a+N,x` / `pha` / `lda a,x` / `plx`), `sta a,y` / `stx a+N,y`
  from A / X (not by way of a temporary); the 16-bit and byte members of one element share the index register.
- `a[i + c]`, `a[c + i]`, `a[i - c]` with an 8-bit unsigned `i` index with `i` and put `c` in each plane's address
  (`lda a-1,y`): no 16-bit sum, no widening of `i`. A signed or wider `i` is indexed by the low byte of `i + c`, added
  in 8 bits (a `signed char` -3 in Y would be 253, #1173).
- An element read again with nothing between that can change it (no store to the array, call, asm, or write of the
  index; one block or blocks of one predecessor each) is the earlier read's value (`-fcse`).
- A 200-element `__striped unsigned int` array's sum, fill and insertion sort (-O2): 187 → 141 bytes; the sort's
  inner loop keeps `a[j - 1]` in A / X from the test to the copy. Tests: `test_striped_xemu.c` cases 11 and 12,
  `test_optimizations.sh`.

### The Hershey fonts as TGI vector fonts, shipped with the library (#1286)

- `make lib` converts the Hershey fonts (`third_party/hershey-fonts`: kamalmostafa/hershey-fonts' `.jhf` files at a
  pinned commit, `PROVENANCE.md`) with `font45 --vfn` into `lib/build/fonts/*.vfn`, 31 fonts: sans serif, roman,
  Times-like, script, gothic, Greek, Cyrillic and symbols; `make install` puts them in `<prefix>/lib/cc45/fonts/`.
  `<tgi.h>`'s `tgi_load_vectorfont` reads them from the disk as USR files. Their licence wants its acknowledgements
  with the font data: `fonts/COPYING`, beside them.
- Tests: `test_font45.sh` (each read back whole), `test_vfn_font45_xemu.c` [5] (`futural.vfn` drawn).

### cc45: 16-bit arrays through stepped pointers; the index's doubling without the stack (#1272)

- `-floop-pointer-bound` takes wider elements (16-bit and up, in an array of more than 256 bytes, with a constant step)
  and loops whose variable the next loop reuses (it is set again before it is read). A counted loop, its variable
  set to a constant just before it, tests the pointer `!=` its end and is not kept a second time for a wrap: sort's
  fill loop `a[i] = x` (`u16 a[400]`) is `sta (p),y` and the step, no `a + i * 2` each pass. It also no longer
  missed every counted loop (their `.loopbound` mark in the header).
- Loop strength reduction takes 16-bit elements where the loop reaches the array by its variable alone (sort's
  `sum += a[i] ^ i`); not beside `a[j - 1]`, which shares one address with `a[j]`. A pointer in the base page stepped
  by ±2 is `inw` / `dew` twice (4 bytes, not 9), and loop rotation treats it like ±1.
- ca45: `pha` ... `pla` around a few statements that leave Y and the stack alone, Y not read after, is `tay` ...
  `tya` (`pha-to-tay`): the index's doubling `asl / pha / txa / rol / tax / pla`, 5 cycles less.
- sort: -O2 712 → 689 bytes and 99,846 → 95,411 CIA ticks (−4.4 %); -Os 737 → 720 bytes and 101,827 → 96,575 ticks.
  The other benchmarks unchanged. Tests: `test_loop_ptr_wide_xemu.c` (a counted loop, a start not known, the variable
  read after the loop or reused, longs and 3-byte structs, insertion sort, the doubling with Y live),
  `test_optimizations.sh`, `test_assembler.sh` (`test_pha_tay.s45`).

### CI: macOS out of the pull-request checks, on a pinned runner, run again when no runner was free

- The macOS build (`.github/workflows/macos.yml`, from `compile-check.yml`) runs on each push to main, nightly and
  by `workflow_dispatch`, not on pull requests: 13 of the last 40 pull-request runs had it cancelled before it
  began, no macOS runner free. `runs-on: macos-15` in place of `macos-latest` (also the release's macOS job).
  `macos-rerun.yml` runs a macOS run again, after 5 minutes and up to two times, when a job of it was cancelled
  with no runner; a job cancelled after it began is left alone.
- Fixed: `macos-rerun.yml` acted only on a run whose conclusion was `cancelled`, but GitHub ends a run whose job
  no runner took as a `failure`, so it never ran again. It now looks at failed runs too; the job check is unchanged.

### `<font.h>`'s `font_draw_tall`: text drawn into 8x16 / 16x16 full-colour characters

- `font_draw_tall(1)` makes `font_draw_fcm` / `font_draw_ncm` draw into 16-row cells of two characters (the even
  rows, then the odd), the layout CHARY16 shows (`font_tall`) and font45 `--fcm` / `--ncm --tall` writes; `strip`
  counts characters, two a cell. Off by default. Test: `test_font_tall_cells_xemu.c` (every pixel against the
  8-row drawing, numbered down the columns and along the rows).

### cc45: an invariant index added to a stepped pointer before its loop (#1272)

- `-floop-index-fold` (from -O2, not at -Os): a pointer a loop steps by a constant and reads only as `p[j]`, with `j`
  a local the loop does not set, starts at `p + j * size` and is read as `p` itself. matmul's `b[k][j]` in the `k`
  loop no longer doubles `j` on every pass; the start is `&b[0][j]`. When an enclosing loop runs only while `j < N`
  and `(N - 1) * size` fits in a byte, the offset is a byte's shift with no carry into the high byte.
- matmul at -O2: 23,334 → 22,422 CIA ticks (−3.9 %), 779 → 782 bytes (the start's add before the loop). Other benchmarks
  unchanged. Tests: `test_loop_index_fold_xemu.c` (an index past a byte, changed in the loop, stepped before it, the
  pointer read after the loop), `test_optimizations.sh`.

### cc45: a base-page block's cap is the shared block's (#1272)

- Without link-time code generation (`-fno-lto`; LTO's own choice is unchanged), a function's base-page block took its
  candidates up to 16 bytes counted one after another, then shared the bytes of locals never live together: a block
  shared down to 9 bytes still left out what did not fit the unshared 16. Each candidate left out is now taken when the
  block, shared again with it, stays within the cap (`-fzp-locals-max=N`).
- matmul -O2 -fno-lto: 822 → 797 bytes and 29,246 → 28,365 CIA ticks (the inner loop's total `s` in the base page),
  what the default LTO build already gives; the other benchmarks, and every default build, the same.
- Tests: test_optimizations.sh (matmul's main under -fno-lto: a 15-byte block, nothing of it left in memory).

### ca45: the multiplier's operand stored into it, the pool's dead stores around it (#1272)

- The base-page liveness of a cc45 proc follows `mul.16 .AX, mem` (it reads mem's two bytes) and `ldax #label` (no
  byte): before, either made every byte of the pool live. Stores of a temporary the multiply took from A/X, and of
  its product, go.
- `mul.16 .AX, b`: b's bytes, stored just before it and dead after it, are stored into the multiplier's second
  argument (`$D774`) instead of copied there (`mul-arg`): 8 bytes a multiply less.
- -O2: matmul 797 → 779 bytes and 28,365 → 23,334 CIA ticks (−18 %); lmath 667 → 663 bytes and 22,579 → 22,139
  ticks; sieve 813 → 805 bytes; crc32 561 → 559. -Os: matmul 821 → 815 bytes, 34,592 → 33,428 ticks; sieve
  598 → 594. fib, sort and dispatch the same.
- Tests: test_optimizations.sh (the operand stored into the multiplier, and not when a store is on one path only, the
  operand is read after, or a label between is reached from elsewhere; a dead store across `ldax #label`).

### 8x16 full-colour and 16x16 nibble-colour glyph sets for CHARY16: font45 `--fcm` / `--ncm --tall`

- With CHARY16 the VIC-IV draws a full-colour (FCM) or nibble-colour (NCM) character's second raster line from the
  next character (mega65-core #902). font45 `--fcm` / `--ncm --tall` writes glyph sets of 16-row cells, each two
  characters (the even rows, then the odd; flags bit 3, `<font.h>`'s `FONT_TALL`), and `font_put_cells` puts the
  first of each cell on the screen, so with `font_tall(1)` the cells are 8x16 (FCM) or 16x16 (NCM). `--tall` with
  only `--bpp` is refused. Test: `test_font_tall_cells_xemu.c`, `test_font45.sh`.
- xemu drew those characters' even rows twice: fixed in CTalkobt/xemu `cc45-dev` (3b01b6c, xemu #2), which the
  Docker images now build. mmemu already draws them.

### disk45 `add -t prg|seq|usr`: the file's CBM type, whatever the host file is called

- `disk45 add <image> <file> [name] -t usr` (or `--type`; `prg`, `seq`, `usr`, `p`, `s`, `u`) adds the file as that
  type, so a host file need not be renamed `.usr` / `.seq` first (a `.vfn` for `tgi_load_vectorfont` is a USR file).
  Without `-t` the type is the extension's as before (`.seq`, `.usr`), else PRG. `-t rel` is refused, pointing at
  `rel-create`. Test: `test_disk45.sh`; `test_vfn_font45_xemu.c`'s disk is made with `-t usr`.

### cc45: loops entered at the body when their first test passes (#1272)

- Loop rotation: a loop whose first test is known to pass (its variable set to a constant before it, `for (i = 0;
  i < 4; i++)`) is entered at the body, not by a branch to its test at the bottom: one branch and one test less.
  The cycle budget's `.loopbound` moves to the body, one less (the body runs once less often than the test did); the
  `(p),y` fold (#1266) takes the rotated loop.
- At -O2 a loop whose last block steps a 16-bit value by a byte constant (2–255, a pointer by a row) stays unrotated:
  that step's `bcc` is its way round. `-frotate-loops` still rotates it, and so does a function with a cycle budget
  (its longest path, the carry's, a `bra` shorter rotated).
- -O2: sieve 869 → 868 bytes and 300,323 → 292,776 CIA ticks; sort 774 → 767 bytes; lmath 725 → 722; dispatch
  607 → 605; matmul 854 → 852 (ticks the same); fib and crc32 the same.
- Tests: test_optimizations.sh (a loop entered at its body; a row-stepped loop not rotated at -O2); test_budget.sh and
  test_inline_vars.sh expect the fewer cycles and bytes (lc 64 → 53 cycles, scan 2840 → 2610, xl 259 → 249).

### ln45 / ca45: the startup code a program uses (#1264)

- ca45 `.linkif name` … `.endlinkif`: a section ln45 keeps only when `name`'s definition is a strong one (not a weak
  default, also one in a library member of its own) and the code running into it is kept; dropped, the code after it
  moves up (a label at its start is the code after it). Relative branches over one are refused. Inside a `proc` the
  code before and after it are sections kept together.
  New option record `OPT_SECTCOND` ($1C); nm45 `-S` / objdump45 `-h` show `[linkif name]`.
- crt0 (both conventions): the calls of `___mainargs`, `___atexit_run`, `_init_features`, `__ovl_init`, `__zp_init`,
  `___exit_hook`, `__ovl_exit`, `__romram_exit`, `__irqhook_exit` and `__basic_call`'s tests are `.linkif` pieces; the
  weak `rts` defaults and `__abort` are sections linked when called. `int main(void) { return 0; }`: 280 → 213 bytes.
- The library: `exit`'s atexit call (11 bytes), setjmp/longjmp's overlay calls, the network send tap (21 bytes) and the
  ARP probe's, the DHCP tick. (Hooks inside loops or skipped by a branch stay: a `jmp` around one costs what it saves.)
- Tests: test_assembler.sh (`.linkif` kept/dropped, in a proc with a library member's weak default, a label at its
  start, the errors), test_crt0.sh (the size; atexit's
  call and `__abort` kept when used).

### 8x16 characters (CHARY16): font45 `--tall`, `<font.h>`'s `font_tall`

- `font45 convert <font> --charset ORDER --tall` writes 256 characters 8 wide and 16 high in the 4096-byte layout the
  VIC-IV's CHARY16 mode (`$D07A` bit 4) reads from the character ROM at `$FF7E000`: each character's even rows at
  character × 8, its odd rows 2 KB later. A charset input read with `--tall` is taken as that layout.
- `font_tall(on)` (`stdlib_asm/font_tall.s45`) sets or clears CHARY16; `FONT_CHARROM` and `FONT_TALL_BYTES` with
  `font_install` copy a set into the character ROM and the machine's own back out (`font45.md`, `stdlib.md`).
- Tests: `test_font45.sh` (the layout, inverse screen codes, a 16-row font through and back, the refusals),
  `test_font_tall_xemu.c` (the 4 KB through `$FF7E000` and back by DMA, `$D07A`; both conventions).

### cc45: matmul's size (998 → 854 bytes, #1266)

- An element of a row reached through a pointer by a byte `for` counter, `p[k]`, is `lda k / asl / tay / lda (p),y`
  where the loop's bound keeps the access within `(p),255` (`ir::forCounterMax`), not its address added up in 16 bits.
- A loop's preheader reading a counter the block before it has just set to a constant reads the constant: `&B[k][j]`
  after `k = 0` is `&B[0][j]`, no hardware multiply.
- A long built from bytes and read back as its bytes (`t = ~bh << 24 | … | ~al`, `(u8)(t >> 8)`) reads each byte
  itself; the long is not built or stored. A byte value stored once later in its block is computed at the store.
- matmul: 998 → 854 bytes and 37,013 → 28,365 CIA ticks at -O2; every benchmark 26 bytes smaller (the harness's
  `t_stop`: 128 → 102 bytes); crc32 11,069 → 10,881 ticks.
- Bytes through a parameter pointer kept in instruction operands (`__inline_var`, -O2's inline vars) keep
  `lda $nnnn,y`: the `(p),y` fold leaves them alone.
- Fixed: a 16- or 32-bit division, modulo or multiply whose divisor (or second factor) had been narrowed to a byte read
  its high byte from whatever followed it in the base page; it is 0 now. `v %= 100` of an `unsigned char` after a
  pointer copy into the next bytes (`inet_ntop`'s digits, stack convention) divided by `100 + 256 * p's high byte`.
- Tests: `test_matmul_size_xemu.c` (-O2 both conventions, -O3, -Os, -O0, a byte's digits through a pointer),
  test_compiler.sh; test_inline_vars.sh and test_budget.sh expect the fold's fewer cycles (496 → 440, 2958 → 2840).

### font45: vector fonts, `--vfn`; Hershey fonts and `.vfn` files as inputs

- `font45 convert <font> --vfn -o x.vfn` writes a TGI vector font, the `.vfn` file cc65's `chrcvt65` writes and
  `tgi_load_vectorfont` reads. A Hershey font (`.jhf`, new input) keeps its strokes; any other font is filled when it
  is converted: each run of pixels in a row (or a column, when fewer) a line, so TrueType at `--size` draws solid at a
  text scale up to 1. `.vfn` is an input too (`list`, `preview`, a bitmap output). Points are -64..63: a glyph out of
  range is an error naming it.
- On the disk a `.vfn` is a USR file (`tgi_load_vectorfont` opens `"rb"`); documented in `font45.md` and `stdlib.md`.
- Tests: `test_font45.sh` (the bytes of a Hershey font's `.vfn`, filled fonts read back as their source's pixels, the
  errors), `test_vfn_font45_xemu.c` (font45's files drawn by `<tgi.h>`: filled glyphs pixel for pixel, Hershey strokes
  at scales 1 and 2; both conventions).

### cc45 / ca45: dispatch's size (746 → 633 bytes, #1259)

- cc45: inline asm of only `sei` / `cli` / `clc` / `sec` / `cld` / `sed` / `clv` (a harness's `SEI()` / `CLI()`) does not
  count as a call for keeping parameters in the parameter block, for a leaf's base-page block or for its pointer
  parameters: `t_stop(u32 sum)` has no entry thunk, and the program no `__zp_args` (77 bytes).
- cc45: `(u8)(x >> 8k)` of a variable read where it is kept is `lda x+k`, not the value loaded and its bytes moved
  (`ldq` / `txa` / `pha` / `pla`).
- cc45: a call through a pointer (ZP convention) sets the `jsr`'s operand before copying the arguments, from where the
  pointer was just computed, not kept in the pool across them.
- cc45: a long variable set to a constant is `lda #b` / `sta v+k` per byte, a repeated byte not reloaded, not the
  constant in the pool and `ldq` / `stq`.
- ca45: the base-page dead-store pass takes `lda tab,y` of a label of the file's code, data or bss as reading no
  base-page byte (dispatch's `lda _ops,y` kept every store to `main`'s pool live).
- dispatch: 746 → 633 bytes and 42,328 → 34,843 CIA ticks at -O2 (Oscar64 536 bytes, 44,938 ticks); every benchmark
  6–95 bytes smaller (the harness's `t_stop`); crc32 11,163 → 11,069 ticks.
- Tests: `test_dispatch_size_xemu.c` (-O2 both conventions, -O3, -Os, -O0), test_compiler.sh, test_assembler.sh.

### cc45: a byte array's stepped index as a pointer and its bound (#1244)

- cc45 `-floop-pointer-bound` (from -O2, not at -Os): a loop whose 16-bit variable is read only as a global byte
  array's index, by its step (a constant or a value the loop does not set) and by its test against a constant below
  the array's length, and is unused after the loop, steps a pointer and tests it against `&g[K]` at the bottom. On the
  way in the variable's own test, then one add's carry: `&g[K]` plus the step carrying past `$FFFF` runs the loop as
  written, which is kept.
- cc45 code generation: a 16-bit unsigned compare with a constant address (`&g[K]`) takes its bytes as immediates,
  `#>(g+K)` / `#<(g+K)`, the high bytes first, not the address made in the base page; `t = a + b` used only by
  `t < a` (or `t < b`) and a branch is the add's carry, the sum not kept.
- CIA ticks: sieve 317,934 → 300,638 at -O2 (300,323 at -O3; Oscar64 341,458); the others unchanged.
- Tests: `test_loop_ptr_bound_xemu.c` (-O2 both conventions, -O3, -Os, -O0: `<=` with a variable step, `<` with a
  constant one, no trips, a step carrying `&g[K]` past `$FFFF`, an index wrapping past `$FFFF`, the index read after
  the loop), test_compiler.sh.

### cc45 / ca45: fib and sieve ahead of Oscar64 (#1256)

- cc45: a function in static allocation that calls itself (#1013) pushes before each self-call only the bytes live
  after it over the function's blocks (fib: 2, not 4: the result set on the other branch is not); a ZP-convention one
  copies its arguments from the parameter block into its slots itself and calls `_f__sac`, past the entry thunk (in
  an object `__zp_args`' copy loop, run on every call).
- ca45's base-page dead-store pass: `jsr` to the proc itself (its name or a label in it) reads every byte. It took
  the self-call's argument stores as dead.
- ca45 SeqExtract: a proc that calls itself is left inline, as a loop is (fib -O3 had its argument copy in a `bsr`
  routine).
- ca45 (LoopRegs): a loop-invariant `lda #<_a` / `sta __zp_scratch` (cc45's element store with the index's low byte in
  Y) moves to the loop's way in, in a register not read there.
- ca45 RedundantLoad: `lda zp` after `ldy zp` (and the like), the byte unchanged, is `tya`, once LoopRegs is done; a
  store through a pointer in a cc45 proc keeps what is known of its pool and its `.zar` block.
- CIA ticks: fib 155,445 → 62,863 at -O2 (75,348 → 62,863 at -O3; Oscar64 133,967), sieve 344,665 → 317,934 at -O2
  and -O3 (Oscar64 341,458); the others unchanged.
- Tests: `test_self_call_xemu.c` (-O2 both conventions, -O3, -Os, -O0), test_compiler.sh, test_assembler.sh
  (`inq` / `deq` on memory: the `ldx` after `lda` of the same byte may be `tax`); test_objdump45.sh's overlay
  message check masks the largest overlay's size and the region's end (438 → 432 bytes here).

### cc45 / ca45: crc32 and sort ahead of Oscar64 (#1251)

- cc45 `-floop-count-down` (from -O1, also at -Os): a counted loop whose variable only counts (read nowhere but its
  test and step, unused after the loop) counts down to 0 and tests at the bottom, as a do-while: `for (b = 0; b < 8;
  b++)` is `dec b` / `bne`, no `lda b` / `cmp #8` / `bcc`, no branch into the test or back to it. Its `.loopbound`
  moves to the body. `matchForLoop` takes a loop whose exit is a block before it (an outer loop's test the inner one's
  end was merged into); so does loop rotation.
- ca45: `bbr0 zp, L` / `lsr zp` / ... / `bra M` / `L: lsr zp` / `M:` (bit 0 tested, then the same shift on both paths)
  is `lsr zp` / `bcc M` / ... (also `lsrq`, `ror`; `bbr7` with `asl` / `rol`).
- ca45: `lda zp` right after `dec` / `inc` / a shift of the same byte, A not read after, left out (the flags are the
  byte's); a Q shift of memory reads no register.
- ca45's base-page dead-store pass: a 16-bit simulated op `.AX, mem` reads `mem`'s two bytes (not every byte), a
  branch to `*+n` is followed, `#<(sym-2)` of a label is no base-page address. A store of `a[j - 1]` to a temporary
  nothing reads again is left out of sort's inner loop.
- CIA ticks at -O2: crc32 13,805 → 11,163 (Oscar64 12,045), sort 106,104 → 99,877 (Oscar64 100,474); the others
  unchanged.
- Tests: `test_loop_count_down_xemu.c` (-O2 both conventions, -Os, -O0), test_compiler.sh, test_assembler.sh;
  test_budget.sh's `v2` loop now `.loopbound 40, exact, "@for_body`.

### ca45: a write to the hypervisor's trap registers is a call; `<hyppo.h>` (#1245)

- A write to `$D640`-`$D67F` traps to the hypervisor, which reads A, X, Y and Z and returns its results in them and
  the carry. ca45's optimizer took it for a plain store: `ldx #$c1` / `lda #$4a` / `sta $d640` / `clv` / `ldx #0` lost
  its first `ldx` (dead: X written before read), and a load after the trap of the value loaded before it was dropped
  (redundant). The library's own `hw_hyper_set_filename` lost its `ldx #<__hyp_name` this way. The write and the
  instruction after it are now left as written (as in `.noopt_start` / `.noopt_end`), the registers read by the trap
  and unknown after it; `-Roptimizer` reports `[hyper-trap]`. The dead-load pass counts the trap and the
  instruction after it as reading every register.
- `<hyppo.h>`: the hypervisor's DOS calls as `static __forceinline` functions (getversion, the drives, setname,
  loadfile to RAM and attic RAM, the D81 attach calls, closeall, the error code, any call by its registers), each a
  `__jsr_raw` call of the new `__hyppo_trap` (`sta $D640` / `clv` / `rts`, `stdlib_asm/hw_hyper.s45`).
- cc45.md "Hypervisor calls": the wrappers, and how to keep register code as written (`.noopt_start` /
  `.noopt_end`, `#pragma cc45 optimize(off)`).
- Tests: `test_hyppo_xemu.c` (-O2 both conventions, -O0), `test_assembler.sh`'s hypervisor traps.

### cc45: a byte array element by its index's low byte in Y; unsigned < a constant, high bytes first (#1244)

- A byte of a global array at a 16-bit index whose bytes are in memory: `__zp_scratch` is the array's low byte, its
  high byte plus the index's (`lda #<g` / `sta` / `lda i+1` / `clc` / `adc #>g` / `sta`), and Y the index's low byte:
  `(zp),y` adds the low bytes, the carry included. 7 instructions, not a full 16-bit add and `ldy #0`.
- Unsigned `<` / `>=` (and `<=` / `>` as the next constant) of a 16-bit value in memory against a constant compares
  the high bytes first and the low ones only when those are equal (`lda i+1` / `cmp #hi` / `bne` / `lda i` /
  `cmp #lo`): C is "not less" either way.
- ca45: `cmp #0` after a load was taken out when the carry it sets was read only on a branch's taken path
  (`cmp #0` / `bne t` / ... / `t: bcc`); `cmp-elim` now follows a `beq` / `bne` / `bmi` / `bpl` / `bvs` / `bvc` to
  its target too.
- Sieve, CIA ticks at -O2: 383,659 → 344,665 (Oscar64 341,458); dispatch 42,862 → 42,328, lmath 22,673 → 22,579.

### cc45: byte-array loops: a constant fill is one memset, an index a stepped pointer (#1244)

- `for (i = A; i <= B; i++) g[i] = c;` (or `<`; `i` of 8 or 16 bits, signed or unsigned) over a global byte array of
  more than 256 bytes (a smaller one is `sta g,x`), with a constant `c` and a trip count known and at least 16, is a call of `memset(&g[A], c, n)` (a DMA fill job) and
  `i = ` its final value. It was 17 instructions a byte. New pass `LoopFill` (`-floop-fill` / `-fno-loop-fill`), on
  from `-O1` but not at `-Os` (memset and the DMA job linked in). The older `-floop-idioms` (#323) is unchanged.
- Loop strength reduction takes byte arrays (element size 1) of more than 256 bytes with a 16-bit index: `if (g[i])`
  in a loop over `i` reads through a pointer stepped by `inw`, not base + index into a pointer on every pass.
- The sieve benchmark (8 KB, 10 passes): 514,167 CIA ticks to 383,659 at -O2 (Oscar64: 341,458).
- Test: `test_loop_fill_xemu.c` (-O2 both conventions, -O0).

### cc45: 32-bit conditionals and long operations on a long's own bytes (#1243)

- `if (x & K)` of a long with `K` a byte's mask (`x & 1`, `x & $80`) was a 32-bit `and` and a test of four bytes; the
  low byte's `and` is enough, and on the base page it is one `bbr` / `bbs`.
- A long and a constant, or a zero-extended byte (`c ^= *p`), combined on the long's own base-page bytes work byte
  by byte in place: bytes the operand leaves as they are are skipped (`x ^ 0`, `x | 0`, `x & $FF`), `&` with a byte
  clears the high bytes; no copy through A/X/Y/Z.
- A value whose one use is the first operand of a value computed on a long's bytes goes on them too:
  `c = (c >> 1) ^ K` is `lsrq c` and the xor in place.
- crc32 over 1 KB (bitwise): 22,831 CIA ticks to 13,805 at -O2 (Oscar64 -O2: 12,045).
- Test: `test_cond32_xemu.c` (-O2 and -O0, both conventions).

### cc45: long locals kept in the base page, worked on with the 45GS02's Q instructions (#1242)

- Every local `long` / `unsigned long` was placed in memory as if its address were taken (`-Ralloc` said so), so a
  32-bit value in a loop went through A/X/Y/Z and temporaries on every use. In a function that makes no calls a long
  local now lives in the base page register pool, like a pointer or an int.
- A value whose one use stores it into such a long is computed on the long's own bytes (`c ^= x`, `c = c >> 1`,
  and a value from both arms of `?:`), not in a temporary copied over; `-Ralloc` reports it as computed in the
  variable's home.
- `and` / `or` / `xor` of a long with a base-page operand are one `andq` / `orq` / `eorq`, and a long shifted by 1 to
  3 on its own bytes is `aslq` / `lsrq` / `asrq` there. ca45 also drops an `ldq X` after `stq X` when only pushes lie
  between it and the next instruction that sets the flags.
- crc32 over 1 KB (bitwise): 32,453 CIA ticks to 22,831 at -O2.
- ca45: `orq` is read as `oraq` (the MEGA65 Book's name), but the optimizer knew it only as `ORQ`, so after an
  `orq` it took A, X, Y and Z to hold what they held before it, and a constant store could take a register's stale
  byte (`lda #0 / sta $34` became `sty $34`). The SSH key's base64 encoding went wrong this way once cc45 made `orq`.
- Tests: `test_long_locals_xemu.c` (-O2 and -O0, both conventions); `test_assembler.sh`'s constant stores (`orq`).

### cc45: a volatile read made for its effect alone is made (#1230)

- `REG(0xD01F);`, `(void)REG(x);`, `*p;`, `p[i];`, `v;` and `s.m;` of a volatile object produced no code at any
  optimisation level: the builder's dead-code pass dropped a load nothing used. Reading a volatile object is an effect
  (C11 5.1.2.3), and many MEGA65 registers act when read (the sprite collisions, `$D019`, the CIAs' interrupt flags,
  FIFOs), so the idiomatic `REG(x);` to clear one silently did nothing. Such a statement's load is now kept; a read
  through a constant address counts as volatile.
- The constant folder dropped `volatile` from `volatile T *p` and from `(volatile T *)e`, so the compiler treated
  such pointers as plain ones and could forward a value stored through one to a later read (#825). It keeps them now.
- Test: `test_volatile_stmt_xemu.c` (CIA 1's `$DC0D` cleared by reading it; -O2 and -O0, both conventions).

### cc45: pointer differences and constant pointer arithmetic count elements (#1238)

- `p - q` with the addresses 32768 bytes or more apart gave the wrong count when the element is bigger than a byte
  (two `int` pointers `$9000` bytes apart: -14336, not 18432): the byte difference was a signed 16-bit value before
  the division. It is now 17 bits, the borrow its sign. The division is exact: an arithmetic shift for the power of
  two in the size, then a multiplication by the inverse of the odd part modulo 2^16 (no division at run time).
- Constant pointers folded at compile time ignored the element size: `(int *)0x8000 + 1` was `$8001`,
  `(long *)0x8000 - (long *)0x7FF0` was 16. They now step and count by elements when the pointed-to type is a plain
  scalar; others (structs, typedefs) are left to run-time code, which knows their size.
- Test: `test_ptrdiff_far_xemu.c` (-O2 and -O0, both conventions).

### ln45: each routine's worst-case stack and base-page use (#1235)

- `ln45 -g`'s debug file has a `callgraph` section: every routine of the program (the library's too) with its calls,
  tail calls, calls through pointers, and the most stack bytes and base-page bytes its paths use, its callees'
  included, measured as `__budget`'s `stack = n` and `zp = n` are. What cannot be followed (a ROM call, a call through
  a pointer, recursion, a stack switch, an indexed base-page access) is counted as far as it can be and named in
  `partial`: the values are then at least these. The map has them too, in a new *Stack and Base Page* section. For an
  IDE's call hierarchy (m65ide); no new option.

### cc45: a signed value read through `&` keeps its sign; addresses compare unsigned (#1233)

- `*&v`, `(&a[0])[i]`, `(a + 0)[i]`, `*(&s.x + i)` and the like read a `signed` `char` or `int` as unsigned: widened
  to `long` it was zero-extended (`-60` became `65476`), compared and divided unsigned. The pointer `&x` makes, and
  an array's name as a pointer, now carry the element's signedness, as a pointer variable's does.
- A comparison with a pointer on either side is unsigned. A signed pointer (`signed int *p`) was compared as a
  signed integer, so `p < q` was wrong across `$8000`.
- Test: `test_addr_signed_xemu.c` (-O2 and -O0, both conventions).

### `<path.h>`: movement paths, Catmull-Rom, Bezier and lines (#847)

- `path_catmull`, `path_bezier` and `path_lines` bake a curve through or along control points into a table of points
  spaced evenly along its length, in a buffer the program gives (no heap); `PATH_LOOP` closes it. `path_start`,
  `path_step` and `path_heading` follow the table at a constant 8.8 speed with an offset (one add and one table read a
  frame), the heading in `<sincos.h>` units for a bob's rotation frame. On a MEGA65: baking about 0.19 ms a point
  (lines 0.06), `path_step` 18 µs. Tests: `test_path_xemu.c` (both conventions); `src/test/hw/path_hw.c` times it.

### `<tgi.h>`: `tgi_polygon`; `<tgi3d.h>`: simple 3D objects (#848)

- `tgi_polygon(xy, n)` fills a polygon of up to `TGI_POLYGON_MAX` (32) points, convex or not (even-odd), clipped, in
  the colour or the fill pattern, on any driver. On the 320x200 drivers each column is one DMA fill with a step of 8
  bytes, and the column loop for convex polygons is assembly (`stdlib_asm/tgi_vfill.s45`). A 151x151 square takes
  3.1 ms on a MEGA65.
- `<tgi3d.h>` draws a mesh (vertices, edges, faces with normals) placed and turned in space: wireframe, hidden-line
  (back faces culled, as Elite did) or flat-shaded with a light. `tgi3d_orient` builds the rotation from yaw, pitch
  and roll; `tgi3d_draw` transforms and projects only the vertices it needs, on the hardware multiplier and divider,
  and returns the box it drew. A turning cube takes about 6 ms a frame as lines, 12 ms flat-shaded.
- Timing program: `src/test/hw/tgi3d_hw.c`.

### `<net.h>`: `net_join6` / `net_leave6` (#889, step 7)

- IPv6 multicast groups, as `net_join` / `net_leave` for IPv4: up to 4 groups; a datagram to a joined group goes to
  the UDP socket bound to its port. MLDv2 reports tell routers and switches (also in answers to MLD queries).
- Tests: `test_net6c_xemu.c` [2] (the report, a datagram taken and another group's dropped, `EINVAL`, `ENOMEM`, the
  leave report, datagrams dropped after leaving).

### `<net.h>`: `gethostbyname2` (#889, step 6)

- `gethostbyname2(name, AF_INET6)`: an IPv6 address as it is, else an AAAA query to the DNS server from the router
  advertisement (RDNSS) or `net_config6`, else to the IPv4 DNS server. `AF_INET` is `gethostbyname`.
- Tests: `test_net6c_xemu.c` (an AAAA answer after a CNAME, an address without a query, NXDOMAIN, `EAFNOSUPPORT`). The
  TCP test of step 5 and this one are separate programs: together with SLAAC they reach past $C0C0, where the
  results are written.

### `<net.h>`: TCP over IPv6 (#889, step 5)

- `socket(AF_INET6, SOCK_STREAM, 0)`: `connect`, `listen` / `accept` (a `sockaddr_in6` for the peer), `send`, `recv`,
  `shutdown`, `closesocket`, through the same tokens as UDP: the existing TCP code, not a second TCP. A SYN's MSS
  option is lowered to 1440 both ways, so segments fit IPv6's longer header.
- Tests: `test_net6b_xemu.c` [1] (connect, echo, FINs; listen, a SYN-ACK of MSS 1440, accept, data both ways). The
  simulated network moved to `src/test-resources/net6_sim.h`, shared by `test_net6_xemu.c` (steps 2-4) and
  `test_net6b_xemu.c` (steps 5-7): together they no longer fit bank 0 as one program.

### `<net.h>`: UDP over IPv6 (#889, step 4)

- `socket(AF_INET6, SOCK_DGRAM, 0)`, and a `struct sockaddr_in6` for `bind`, `connect` and `sendto`; `recvfrom` gives a
  `sockaddr_in6` for an IPv6 sender. `::ffff:a.b.c.d` goes by IPv4, and a socket takes both families.
- The existing assembly UDP (and TCP) code carries IPv6 peers: each is given a stand-in IPv4 address from 240.0.0.0/28
  (class E, never on a network) for an entry of a 16-address table (`stdlib/net6_sock.c`), and small hooks in
  `net_core.s45` / `net_sock.s45` hand those to IPv6. Programs without IPv6 get weak defaults.
- Tests: `test_net6_xemu.c` [8] (echo with the sender's `sockaddr_in6`, `EINVAL`, `EMSGSIZE`, a bound port, a missing
  checksum dropped, a connected socket's filter, an IPv4-mapped address sent as IPv4).

### `<net.h>`: `net_ping6` (#889, step 3)

- `net_ping6_send` / `net_ping6_recv` / `net_ping6_hops` / `net_ping6`: ICMPv6 echo, as the IPv4 `net_ping*`
  functions. A request answered by an ICMPv6 error (destination unreachable, packet too big, time exceeded) gives a
  reply of that type from the router; `net_ping6_hops(1)` and up gives traceroute.
- Tests: `test_net6_xemu.c` [7] (a reply with its data and hop limit, time exceeded, unreachable, too big, a timeout,
  `EMSGSIZE`).

### `<net.h>`: IPv6 on the link: SLAAC, Neighbor Discovery, ICMPv6 (#889, step 2)

- `net_slaac()` sets IPv6 up from the router: the link-local address (fe80:: and the MAC's modified EUI-64), router
  solicitations until a router advertises, then the global address from its prefix, the router as the gateway, its
  DNS server (RDNSS) and MTU; each address after duplicate address detection. `net_config6(addr, prefix_len, gw,
  dns)` takes a fixed address instead; `net_info6()` returns the configuration (`net6_info_t`). Errors:
  `EADDRINUSE` (another host has the address), `ETIMEDOUT` (no router).
- Once set up, the stack answers neighbor solicitations and pings for its addresses, resolves next hops by Neighbor
  Discovery (a cache of 4), takes the router's advertisements, and reports its multicast groups to MLD queries.
  IPv4 runs beside it unchanged. Sockets don't take `AF_INET6` yet (steps 4 and 5).
- `net_poll` hands frames with EtherType 86DD (and IPv6 multicast MACs, 33:33:...) to the IPv6 core through a weak
  hook: an IPv4-only program links a one-instruction stub and a byte, nothing more (`test_xemu.sh` checks the map).
  IPv6 is in C (`stdlib/net6_*.c`), about 7 KB of code with `net_config6` and 8 KB with `net_slaac`.
- `net_leave` no longer turns the controller's multicast filter off while IPv6 needs it.
- Tests: `test_net6_xemu.c` on a simulated network with a router (both calling conventions).

### `<net.h>`: IPv6 addresses, `inet_pton` / `inet_ntop` (#889, step 1)

- The first step of IPv6 (#889's plan): the addresses, with no IPv6 on the wire yet (sockets still take `AF_INET`
  alone). `<net.h>` has `AF_INET6`, `IPPROTO_ICMPV6`, `struct in6_addr`, `struct sockaddr_in6`, `struct
  sockaddr_storage`, `INET_ADDRSTRLEN` / `INET6_ADDRSTRLEN`, `in6addr_any` / `in6addr_loopback` with their
  initializers, and the `IN6_IS_ADDR_*` tests and `IN6_ARE_ADDR_EQUAL` (macros, no code).
- `inet_pton(af, src, dst)`: "a.b.c.d", or an IPv6 address (eight groups, one `::`, an IPv4 tail; hex letters in
  either case, PETSCII or ASCII). `inet_ntop(af, src, dst, size)`: the text as RFC 5952 writes it (lower case, the
  longest zero run as `::`, `::ffff:a.b.c.d`). Errors: `EAFNOSUPPORT`, and the new `ENOSPC` (29) for a buffer that
  is too small, which `strerror` knows.
- Each is a library member of its own (`stdlib/net_pton.c`, `net_ntop.c`, `net6_addrs.c`), linked only when
  called and without the stack: `test_xemu.sh` checks the maps. Tests: `test_inet6_xemu.c` (both calling
  conventions).

### `<net.h>`: IPv4 fragment reassembly (#888)

- `NET_REASSEMBLY(n);` at file scope takes fragmented datagrams with up to `n` bytes of payload (1480 to 16384). One
  datagram at a time, in a buffer from the far heap, with a 5 s timeout. Datagrams that fit a frame work for UDP, TCP
  and ICMP; longer ones go to UDP sockets whole (the ring must hold them). Without the macro, fragments are dropped as
  before (67 bytes more in the core).
- Tests: `test_net_frag_xemu.c`, a map check, `src/test/hw/net888_hw.c` (passed on a MEGA65).

### `<net.h>`: DHCP, ARP and DNS additions (#899)

- `net_dhcp` takes a second DNS server (option 6) and the domain name (option 15, in PETSCII):
  `net_info()->dns2` and `net_info()->domain`, appended to `net_info_t`. `net_dns_servers(dns, dns2)` sets them by
  hand.
- A gratuitous ARP once DHCP binds an address; `net_arp_announce()` sends one for a fixed address.
- `net_arp_probe(ip)`: whether another host has an address (RFC 5227's probe). With `NET_DHCP_PROBE;` at file scope,
  `net_dhcp` probes the offered address and declines (DHCPDECLINE) one that is taken; after 3, `EADDRINUSE`.
- `gethostbyname` keeps the last 4 answers (was 1), each for its TTL, and sends its second try to the second DNS
  server.
- `gethostbyaddr(addr, 4, AF_INET)`: an address's name by a PTR query, in PETSCII.
- Tests: `test_net_dns_xemu.c`, and a map check that the probe and `gethostbyaddr` are linked only when used.

### `<sprites.h>`: a hardware-sprite multiplexer, `vspr_*` (#849)

- `vspr_init(v, n, first, count)`, `vspr_move`, `vspr_sort()`, `vspr_update()` and `vspr_done()` show up to 32 virtual
  sprites on a range of the 8 hardware sprites, reloading each one further down the screen from one `<hw_raster.h>`
  function line, which moves down the screen with the sprites each frame. `vspr_update` copies the program's array
  into the next frame's list, so the sprites can move while a frame shows. A sprite with no hardware sprite free in
  time (images of one hardware sprite 23 lines apart) is dropped and counted in `vspr_update`'s result.
- `<hw_raster.h>`'s library has a new internal entry, `___hwr_reline`: a line's function moves its own line. The
  sprite pointer table of `sprites.s45` moved into the "init" segment (below $4000), so an interrupt can write it
  while the float routines map the ROM.
- Test: `test_vspr_xemu.c` checks registers sampled between rows, sorting, dropping, hidden sprites, `vspr_done` and
  collisions with a text row. It passes in xemu (both conventions) and on a MEGA65.

### `<ssh.h>`: private keys with a passphrase; `<crypto.h>`: AES-256-CTR and bcrypt_pbkdf (#941)

- `ssh_key_parse_pass` / `ssh_key_load_pass` read the private key files ssh-keygen writes with a passphrase
  (its default: `aes256-ctr` with `bcrypt` and a salt), and `ssh_key_format_pass` / `ssh_key_save_pass` write them
  (a random salt; `SSH_KEY_ROUNDS`, 4, by default). A key without a passphrase is read as before.
- `ssh_key_parse` and `ssh_key_load` now fail with `EACCES` for a key with a passphrase (was `EOPNOTSUPP`).
- Slow by design: 12 s per round (two bcrypt hashes of 6.1 s on a MEGA65). A key with 4 rounds takes 49 s, one with
  ssh-keygen's default of 16 takes 3.3 minutes; `ssh-keygen -p -a 4 -f key` lowers a key's. `bcrypt_pbkdf_set_progress`
  can show the progress.
- `<crypto.h>` gains `aes256_ctr_init` / `aes256_ctr_crypt` (`stdlib_asm/aes256.s45`) and `bcrypt_pbkdf`
  (`stdlib/bcrypt_pbkdf.c` over `stdlib_asm/bcrypt_core.s45`, Blowfish as byte planes; written by
  `lib/tools/gen_bcrypt_core.py`). Blowfish's starting state is kept in far memory after the first call (4 KB, bank
  5 or 4), so it costs 4.2 KB of bank 0 rather than 8.4.
- Reading keys with a passphrase adds about 11 KB to a program; a program that doesn't use it links none of it.
- Tests: `test_bcrypt_xemu.c` (FIPS 197, SP 800-38A, OpenBSD's `bcrypt_pbkdf` vector) and `test_ssh_keypass_xemu.c`
  (a key from `ssh-keygen -a 1 -N secret`; keys written and read back; the PC's `ssh-keygen -y -P` reads the key
  the MEGA65 saved), both conventions.

### al45 / cl45: fixes in JSON and SARIF, quick fixes in the language server (#1218)

- A finding whose rule knows the change that satisfies it now carries it: JSON's `fix`
  (`{"description", "edits": [{"line", "column", "endLine", "endColumn", "text"}]}`, 1-based, the end exclusive),
  SARIF's `fixes` (`artifactChanges` / `replacements`). Text output is unchanged.
- al45: `mega65-redundant-load`, `mega65-dead-reg-write` and `mega65-dead-store` remove the instruction (its label
  and comment stay); `mega65-unused-label` removes the label; the layout style rules give the line as af45 lays it
  out. cl45: `mega65-implicit-narrowing` casts the value to the type it is stored in; `mega65-signedness` puts
  `signed` in the declaration of the plain parameter or variable. Rules with no change that keeps the meaning
  (`mega65-no-bp-mode`, `mega65-unreachable`) carry none.
- The language server keeps a finding's fix as the diagnostic's `data` and offers it as a quick fix
  (`textDocument/codeAction`), for editors that send the diagnostic back without it too.
- Tests: `src/test/test_lint_fixes.sh` (`make test`): each fix applied alone takes its finding away and the file
  still assembles or compiles; the layout fixes are af45's text and the same bytes; the casts compile to the same
  code; SARIF's fixes are JSON's. The server's tests: the fix parsed, a code action from the data and without it.

### CI: every job has a time limit

- No workflow job had `timeout-minutes`, so a job that stalled ran on until GitHub's 6-hour limit: a Fedora
  container build hung for over 30 minutes twice on 2026-12-24 (a normal one takes 2 to 6). Every job now has one,
  about three times its longest normal run: Compile Check's distribution builds 25 minutes, macOS 20; the IDE tooling
  jobs 15; the release's archive and image builds 30, its publishing jobs 10. A job past its limit fails, and can be
  rerun.

### `<stdio.h>` declares `vprintf`; `<math.h>` declares `signbit` / `signbitf`

- `vprintf` was in the library (`stdlib/vprintf.c`) but not in `<stdio.h>`: a program calling it (a variadic
  function of its own passing its `va_list` on) failed with "implicit declaration of function 'vprintf'", and taking
  its address with "'vprintf' undeclared". `<stdio.h>` now declares `int vprintf(const __petscii char *restrict fmt,
  va_list ap)`, like `printf` (a `__screen` string is an error).
- `signbit` / `signbitf` worked only as cc45's built-ins: `<math.h>` now declares both (`math_double.c`), so their
  addresses can be taken and editors know them.
- Tests: `test_printf_hooks_xemu.c` [5] (`vprintf` through a variadic wrapper: the count it returns, its address),
  `test_math2_xemu.c` [6] (`signbit`, and both through function pointers); both fail to compile without the
  declarations. The language server's data has the three functions.

### lsp-server: the library's data regenerated, and kept up to date by CI

- `data/stdlib-functions.json` (completion, hover and signature help for the library) had been generated once,
  when the server was added, and lacked everything added to the library since: 1061 functions now against 669.
  Whole headers were missing (`<net.h>` 44 functions, `<crypto.h>`, `<hw_io.h>`, `<ssh.h>`, `<mem_pool.h>`,
  `<ringbuf.h>`, `<bob.h>`, `<bitset.h>`, `<mouse.h>`, `<bcd.h>`, `<font.h>`, `<tls.h>`, `<http.h>` ... 27 in all),
  and others in part (`<stdio.h>`'s `getc`, `putc`, `remove`, `rename`; `<tgi.h>`'s image functions; ...). The
  opcode, directive and pragma data catch up too (`push` / `pop`'s one register set, the newer pragmas).
- CI: the IDE tooling workflow's new job **LSP Server Data Up to Date** builds the tools and the library, runs
  `scripts/gen-data.mjs`, and fails when the committed `data/` differs from what it writes or `dist/data/` from
  `data/`. The workflow now also runs for changes to the generator's sources (`lib/include/`, `lib/stdlib/`,
  `lib/stdlib_asm/`, ca45's opcode and cycle tables, `doc/bin/ca45.md`, `doc/bin/cc45.md`).

### Licence: the runtime library exception (#1213)

- Programs built with the suite may be distributed under terms of their author's choice. The library code the
  tools put into a program (crt0, the archives' members, the headers' inline code and macros, compiled BASIC's run
  time, and ln45's dispatchers, loaders and stubs) is under a new **runtime library exception**, `COPYING.RUNTIME`
  (an additional permission under GPLv3 section 7, like GCC's for libgcc). The tools, and the library as source,
  stay under the GPL version 3.
- Every library source (`lib/`: 483 `.c` / `.h` / `.s45` files) starts with
  `SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception`; the installed headers keep it.
  `make install` puts `LICENSE` and `COPYING.RUNTIME` in `PREFIX/share/doc/m65compiler` (`DOCDIR`), the release
  archives carry both and `package.sh` checks them, and their `README.txt` says what the exception allows.
- Docs: a Licence section in the README and in `doc/architecture/stdlib.md` (with the library's provenance: one
  author, standards and APIs followed, no code copied), and in `doc/guide/README.md` the tutorials' code is CC0.
- Tests: `test_licence.sh` (a step of `make test`) fails for a library source without the SPDX line;
  `test_install.sh` checks the installed files and a header's line.

### Release archives: the language server (#1210)

- The archives hold `share/cc45/lsp-server` (`server.js` and its `data/`, from `make install`, #1208), for
  editors and m65ide's live checking; their `README.txt` says it needs Node.js 18 or later and how it is started.
- `src/release/package.sh` checks it in each archive: the files there, and the unpacked server answering an LSP
  `initialize` (Node.js 18+; without node a warning locally, an error under CI). The release workflow sets up
  Node.js 20 for the Linux and macOS archives.
- Tried: a native archive (Linux x86_64) built and checked; the check fails for a server that does not answer, a
  missing one, and no node under CI.

### lsp-server: the project's compiler flags (#1209)

- Settings `m65.cflags` and `m65.asflags`: lists of arguments (`-I`, `-D`, `--cpu`, ...) passed to cc45 / cl45 and
  ca45 / al45 after the file's own `-I`, for live checking, the linters and the assembly view. `${workspaceFolder}`
  and `~` are expanded, a relative `-I` folder is taken from the workspace folder (the tools run in the file's),
  and `-c`, `-S`, `-E`, `-o` are ignored. Headers in the `-I` folders are indexed for go to definition and hover.
  A project whose headers live elsewhere, or whose code needs its defines, no longer gets errors the build does
  not give. The VS Code extension declares both; other clients send them in the `m65` section.
- Tests: the flags' expansion; cc45, `-S` and ca45 with another include folder and a define; the server over
  stdio with `cflags` from `workspace/configuration` (fails without them).

### `make install` installs the language server

- The language server's bundle (`tools/ide/lsp-server/dist`: `server.js` and its `data/`) goes to
  `<prefix>/share/cc45/lsp-server` (`LSPDIR`), so editors find it beside an installed cc45 without a checkout
  (m65ide's live checking looks there); `make uninstall` removes it. `test_install.sh` checks it is there.

### ln45: an `-Os` program linked with LTO is the `-fno-lto` one again (#1206)

- cc45 `-Os` told ca45 to put code size first only through the environment (`CC45_OPT_SIZE`), which ln45's
  in-process assembly of the code generated at the link never saw: an `-Os` program linked with LTO made `-O2`'s
  loop-register choice and was a byte larger than the `-fno-lto` build. ca45 now takes `-Os` (`-O2`, code size over
  speed), cc45 `-Os` passes it, and the IR record's assembler options carry it to ln45. `test_lto.sh` builds test
  programs at `-Os` both ways and compares them; `test_inline_vars.sh` compares the `-Os` programs byte for byte again
  instead of counting the patched instructions.

### basic45 `--compile -g`: debug information for compiled BASIC (#1201)

- `basic45 --compile -g` (and `-g` for compiled procs, `proc … compiled`, and `--link` builds) links with
  `ln45 -g`: `<output>.dbg` next to the program (`-v` says where), so dbg45 (and m65ide through it) debugs compiled
  BASIC as C. The program is the same with and without `-g`, byte for byte.
- Lines: each BASIC line's code under its source file and line (an `#include`d file's own), not the BASIC line
  number; a FOR loop's step code is its `FOR` line's.
- Functions: the program is `main`, each proc a function of its body's lines: an object's new `srcfunc NAME FIRST
  LAST FILE` debug entry, which ln45 turns into the code of those lines, `"entry": "gosub"` in the `.dbg`.
- Variables: every BASIC variable under its source name (not the two-character rename: `player$`, an array
  `grid()`) with BASIC's types: `f40`, `s16` (`%`, or a float narrowed to an integer), `bstr` (a pointer to a
  length byte and the characters), `barr:T` (a pointer to the array's block: dimensions, sizes, elements);
  `bstr@N` / `barr@N:T` with `--bank=N`.
- dbg45: compiled BASIC's strings and arrays (`print name$`, `print grid(1, 2)`, `print grid()`), names in any
  case; a proc's call stack and `finish` from BASIC's GOSUB stack, `next` runs over a `GOSUB`; the innermost
  function at an address (a proc within `main`); an address in no function (the library's code) has no line.
- dbg45: a positive CBM float was shown negative (`1.5` as `-0.5`: the mantissa's top byte shifted into the sign
  of an `int`).
- Tests: `test_debug_info.sh` (lines of a program and its `#include`d file, procs, variables and their types,
  `--keep-names`, `--bank=4`, a compiled proc, `--link`, the same program without `-g`), `test_dbg45.sh` (a dbg45
  session on a compiled program in xemu).

### ca45: `txa / cmp #n` as `cpx #n` (#776)

- The test of a loop counter in a register, `txa / cmp #n` (`tya`, `tza`; `n` a constant or a patched immediate),
  is `cpx #n` (`cpy`, `cpz`) when A is not read after it before it is written (the loop-register pass; a cc45
  function's `rts` reads A only with a result, `.var cc45.retx`): a `void` function's loop. Not where the body or
  the exit reads the counter from A (`d[i] = i`, `return i`). 1 byte, and 1 cycle a pass; 24 bytes over the
  library and examples (14 files).
- ca45's A-liveness walk in that pass takes a `void` function's `rts` as reading no A (the counted loop, #1140,
  too).
- Tests: `test_cpx_fold_xemu.c` (5 builds; a forced fold fails 3 of its checks), one more in
  `test_inline_vars.sh`, whose immediates' counts now take only those reports.

### cc45 / ca45: `__inline_var`, budgets and tests (#776, step 3)

- `__inline_var` on a local variable or parameter (a byte or a pointer) asks for it to be kept in the operands
  of the instructions that read it where the optimizer would not choose it: at `-Os` (where `-finline-vars` is
  off), only the variables so marked (`addk(d, n, __inline_var k)` keeps `k` in `adc #k`, its bound `n` in
  memory); a byte in the immediates of its loop's reads, a pointer in the address of each access. An explicit
  `-fno-inline-vars`, `#pragma cc45 optimize(no-inline-vars)` / `optimize(off)` and `-O0` turn it off too.
- Where it cannot be done, a warning at the declaration naming why (*"__inline_var 'd' is not kept in
  instruction operands: not a static-allocation function (recursive)"*): not a local, not a byte or pointer,
  volatile, the switches, a size budget, the function (recursive, `__interrupt`, `__naked`, `__far`, a copied
  overlay …), the variable's uses (its address taken, changed, not read in a loop …); ca45 names what only the
  loop's code shows (the loop writes it, a read with no immediate form, A or N / Z read where it is entered).
  ln45 does not repeat them. A function with an `__inline_var` is not inlined.
- The mark is in the IR (format 11), so link-time code generation gives the same code.
- The stack convention: a byte in the function's static block (`_f__param_k`) marked `__inline_var` is kept in
  immediates too; ca45 no longer takes the `__sac_args` list in a stack-convention entry for a jump through a
  pointer, which kept those functions' loops from immediates.
- Budgets: a `cycles` budget on a block (`exact` too) no longer keeps a function from inline vars (only `bytes`
  / `total_bytes` do); the check counts a patched instruction's own cycles (`adc #` 2, `lda abs,x` 5), a page
  crossing costing nothing more at 40 MHz.
- Tests: `test_inline_var_xemu.c` (both conventions, -O0, -O1, -Os, -fno-lto), `test_inline_vars.sh` (64:
  the warnings, the switches, LTO, the cycles budgets).

### ca45 / cc45: bytes in immediates (#776, step 2)

- A byte a loop only reads (a bound, an addend, a mask) that gets no free register is kept in the immediate
  of each instruction reading it (`cmp $12` → `cmp #n`, also `lda`/`ldx`/`ldy`/`cpx`/`cpy`/`adc`/`sbc`/`and`/
  `ora`/`eor`), stored there each time the loop is entered: 2 cycles a read, no larger. `d[i] = d[i] + k`:
  47 cycles a pass → 20. Where cc45 marks the loop (`.loop_vars N, inline`: `-finline-vars`, as step 1),
  not at `-Os`. Both steps: 629 bytes over the tests' 421 programs (0.09%).
- cc45 lists up to 12 loop candidates (was 6) where the loop may be patched.
- ca45: the dead-store pass reads through an instruction a cc45 store writes into (an immediate reads no
  memory; an address holds a C pointer) instead of giving up on the proc: the dead `lda #0 / sta $30` before
  a loop whose counter is in X, left since step 1, goes.
- Tests: `test_inline_imm_xemu.c` (both conventions, -Os, -O3, -fno-lto), 8 more in `test_inline_vars.sh`.

### basic45: `-D` defines a macro, each `-I` adds a directory (#1197, #1198)

- `-D NAME[=VALUE]` (`-DNAME` too) defines a preprocessor macro before the source is read, as `#define NAME VALUE`
  at its top would (`-D NAME` alone: the value `1`, as cc45). It was taken as an unknown option and ignored, so an
  `#ifdef DEBUG` part was always left out. A name that is not an identifier is an error.
- `-I` adds a directory to the `#include` search list (`-Ipath` too), searched in the order given; a later `-I`
  replaced an earlier one. Both in `--watch`'s rebuilds too.
- Tests: `test_basic45.sh` (both flags, the search order, a bad name).

### cc45 / ca45: pointers in instruction operands, `-finline-vars` (#776, step 1)

- In a loop that reads or writes through a parameter pointer by a byte index (`d[i]`), the pointer is kept in
  the address of each access (`lda $nnnn,x` / `sta $nnnn,x`), stored there once on entry, instead of a
  base-page pointer (`lda (p),y`: 2 cycles more an access). The index can be X, leaving Y for the loop's other
  work: `d[i] = tab[d[i]]` goes from about 50 cycles a pass to 25, a copy loop from 23 to 19. Code size: 242
  bytes more over the tests' 420 programs (0.04%), in the 8 with such loops.
- Only in static-allocation functions whose code stays put while they run (not recursive, an interrupt
  handler, `__naked`, `__regparm`, variadic, nested, `__far`, `__bank(n)` or compiled into a copied overlay),
  not under a size budget, and not at `-O0` or `-Os`. `-finline-vars` / `-fno-inline-vars`;
  `#pragma cc45 optimize(no-inline-vars)` per function.
- ca45: the loop registers (#827) keep a loop's index in a register across an instruction a store writes into
  (they left such a loop as it was).
- IR format 10 (the function's flag; `CodegenOptions::inlineVars` in the record).
- Docs: cc45.md (Pointers in instruction operands), optimizations.md, `doc/architecture/inline-vars.md`.
  Tests: `test_inline_vars_xemu.c` (both conventions, -O0, -Os, -O3, stack frames), `src/test/test_inline_vars.sh`.

### Docs: the overview pages brought up to date

- ROADMAP.md: the extensions and v2.0 tasks done since it was written marked done (`__striped`, `__assume`,
  `__carry` / `__regs`, `__bcd`, budgets, encoding-typed characters, inter-TU optimization as link-time code
  generation, LTO), and the queued issues since closed.
- README.md: the design section names the new extensions and link-time code generation.
- glossary.md (`__carry`, `__regs`, `__budget`, LTO), getting-started-c.md, ir.md (the `striped_load` /
  `striped_store`, `mark` and `assume` opcodes; the budget, `__assume`, `__carry` and `__regs` fields),
  calling-conventions-quick-reference.md (the `__carry` and `__regs` results), objdump45.md (`ret_carry`,
  `ret_regs`), link-time-codegen.md (the record's format version).

### cc45: `__regs`, a small struct result in A, X, Y, Z (#770)

- `__regs struct pt f(...)` (`__attribute__((regs))`) returns a struct or union of 1, 2 or 4 bytes in
  registers, as an integer of its size: A; A and X; A, X, Y and Z, first byte in A. Two small values come
  back in A and X, as the ROM and hand-written assembly return them. There is no hidden `__sret` parameter;
  the caller stores the registers where the result goes (`g = mk(3, 4);` is `jsr _mk` / `sta _g` /
  `stx _g+1`). Struct functions without it are unchanged.
- `__naked __regs` functions and hand-written routines (`.func_flags ret_regs`, or no attributes) work as the
  C declaration says.
- Every declaration agrees, or it is an error. Across files the definition's attributes carry
  `FUNC_FLAG_RET_REGS` (`ret_regs` in `nm45 -f`, objdump45), calls that read the registers are marked
  `cc45.regscall.<f>`, and ln45 fails the link when a call and the definition disagree, each way.
- Errors: not a struct or union, a size other than 1, 2 or 4, a pointer to a function or a variable,
  with `__carry`, `__interrupt`, `main`, a struct method or nested function, and taking the function's
  address.
- IR format 9 (the function's flag and the module's `__regs` functions): objects compiled before link
  without link-time code generation until they are compiled again.
- Docs: cc45.md (Struct results in registers), calling-conventions.md, ca45.md, ln45.md, nm45.md, cp45.md,
  lib45.md. Tests: `test_regs_xemu.c` (both conventions, -O0, -Os, stack frames), `src/test/test_regs.sh`.

### cc45: `__carry`, a bool result in the carry flag (#770)

- `__carry bool f(...)` (`__attribute__((carry))`) returns its result in the carry flag, not A, as ROM
  routines and hand-written assembly report a status. Its returns are `sec` / `clc`, the carry a `>=`
  compare leaves (`return a >= 5;` is `lda $10` / `cmp #5` / `rts`), a `clc`, a branch and a `sec` for
  `==` / `!=`, else `cmp #1`. With a stack frame, the result stays in A through the epilogue and `cmp #1` comes
  just before the `rts`. Callers branch on the carry (`if (f())`, `!f()`, `&&`, `while`, `do … while (!f())`:
  `jsr _f` / `bcs`); a stored value is `lda #0` / `rol`; `return g(x);` of another `__carry` function
  passes the carry on.
- `__naked __carry` functions and hand-written routines (`.func_flags ret_carry`, or no attributes) work as
  the C declaration says.
- Every declaration agrees, or it is an error. Across files the definition's attributes carry
  `FUNC_FLAG_RET_CARRY` (`ret_carry` in `nm45 -f`, objdump45), calls that read the carry are marked
  `cc45.carrycall.<f>`, and ln45 fails the link when a call and the definition disagree, each way.
- Errors: not a `bool` function, a pointer to a function or a variable, `__interrupt`, `main`, a struct
  method or nested function, and taking the function's address.
- IR format 8 (the function's flag and the module's `__carry` functions): objects compiled before link
  without link-time code generation until they are compiled again.
- Docs: cc45.md (Results in the carry), calling-conventions.md, ca45.md, ln45.md, nm45.md, cp45.md,
  lib45.md. Tests: `test_carry_xemu.c` (both conventions, -O0, -Os, stack frames; with and without
  link-time code generation), `src/test/test_carry.sh`.

### Docs: `__budget` leaves interrupts to the programmer (#773)

- cc45.md's `__budget` section says so outright: `exact` does not turn interrupts off, and no budget counts
  the time of an interrupt taken during its code. Mask them around the code (`sei` / `cli` outside the budget)
  or budget the handler itself. In an `__interrupt` handler IRQs stay masked, so only an NMI can delay it.

### cc45: `__budget` counts loops whose variable a loop inside steps (#773)

- A loop whose variable an inner loop changes (`while (i < 60) { for (j = 0; j < 4; j++) i++; }`) is
  counted when the inner loop is: the inner loop taken as one step, what it adds each time round times
  the times round its count allows (all of them when its count is exact, else from none to all), plus
  what its last pass adds on the way out. Several levels deep too. Exact when every count and step is
  fixed (the example: 16 times, `exact`), else counted at the smallest step as for steps that differ.
- Still not counted: an inner loop that is not counted, or that can add nothing (a `break` before its
  step), or that is entered other than at its top.
- Tests: `test_budget.sh` (16, 61 and 21 passes, an exact budget padded, at -O0/-O2/-Os/-fno-lto/
  -fno-zpcall); `test_budget_steps_xemu.c` (both kinds of loop, steps that differ and steps by a loop
  inside, run and their work checked, an exact one padded; four builds).

### cc45: `__budget` counts loops whose step differs between passes (#773)

- A loop whose variable changes by different amounts on different ways round, all up or all down
  (`if (c) i += 2; else i++;`, a `for` loop that skips one when a condition holds), is counted: at its
  smallest step, as if every pass took it, for a test that ends the loop once the variable passes a bound
  (`<`, `<=`, `>`, `>=`). Every value it can take, at the largest step too, must fit its type. A `do` loop
  whose test is its only way back starts each pass from the value the test read, so its values stay within
  the bound. Never `exact`.
- Still not counted: such a loop tested with `!=` or `==` (a larger step can jump past the bound), and a
  variable changed by a loop inside the loop.
- `exact`'s error for such a loop: *"a loop that can end early or whose step differs between passes: exact
  counts a loop whose only way out is its test and whose step is the same each time"*.

### cc45 / ca45 / ln45: `__budget(total_bytes = n)` (#773)

- `total_bytes = n`: the bytes of the budget's own code and of every routine it can reach, in any file
  or the library, shared with other code or not, each once: the size of the code to copy elsewhere as one
  self-contained unit. A call outside the program (the ROM's) adds nothing; data is not counted.
  `-Rbudget` lists the routines by size. A call or jump through a pointer is an error. Always a maximum
  (`exact` pads to `cycles` and `bytes` only); it leaves optimization to the file's options.
- Checked where the other limits are: by ca45 when every routine is in the object, else by ln45. In
  assembly: `.budget N, cycles, bytes, exact, line, column, "file", stack, zp, total_bytes`; `OPT_BUDGET`'s
  `Z` record carries it. The LTO IR record format is now 7. ca45's budget notes name its procs.
- The list after a call of `__sac_args`, `__zp_args`, `__f32cpy` or `__f32cpz`'s forms is now counted in
  the code's bytes (`bytes = n` too): it was skipped as if it were not there.
- Test: `test_budget.sh` (hand-counted assembly in one object and across two, a routine shared and a ROM
  call, a block, over by one; C with library calls, a helper's list and `putchar` in both conventions, a
  call through a pointer, the syntax's errors).

### ca45 / cc45 / ln45: `exact` with calls into another file or the library (#1185)

- An `exact` cycles budget may now call a routine of another object whose time is fixed: `x * y`
  (`__mul16`, `__mul32`), or a function of another file whose paths all take the same time. Its time
  is counted when the padding is planned; ln45's check after the link has the last word.
- ca45 records in each object the time of each routine its text exports (`OPT_CALLTIME`, `$1B`:
  shortest and longest cycles, or why it is not known) and reads them with `--call-times=FILE`
  (an object or a library, repeatable). cc45 passes the standard library's, those of `-Wl,` objects
  and libraries, and its own `--call-times=FILE`; ln45's link-time code generation passes its inputs'.
- A callee whose time is not fixed is an error that says why: *"calls '__divu16', whose time is not
  known (a loop whose number of iterations is not known)"*, *"a call to '_h', a routine whose paths
  take 13 to 16 cycles: exact cannot pad it"*. A call into an object not named says how to name it.
- Tests: `test_budget.sh` (16- and 32-bit multiplies, one on a single way of an `if`, in both conventions, at `-O0`, `-Os`,
  `-fno-lto`, `-fmul-call`; another file's function in one step and compiled alone, then linked;
  a tail `jmp` into another object; the errors).

### ln45 / nm45 / objdump45: a damaged IR record refused (#1114)

- `irser::validate` (run by `irser::read`) checks a read IR record against what link-time code generation
  assumes of cc45's IR: enums in range, virtual registers below the function's count, branch, switch and
  phi labels that are blocks of the function, unique block labels, the operands an instruction needs
  (a branch's condition and targets, `addr_elem`'s, `addr_uplevel`'s, `trampoline`'s, `assume`'s), as
  many parameter names as types. A record that reads but fails is refused with the reason (*"the IR
  record cannot be read: function '_main': block 'if_then4' twice"*) instead of being generated from;
  `nm45 --ir` and `objdump45 --ir` refuse it too.
- `lto::loadRecord`: `load`'s second half, from a record's stream (with `anyBuild`, another build's too).
- Fuzzing: a new target `lto` (`src/test/fuzz/targets/fuzz_lto.cpp`: the record validated, its base-page
  candidates and its code generated and assembled, its build not checked), seeded from the IR target's
  records. 10 minutes (18,409 inputs) found no crash before `validate`; the 7 regression files in
  `src/test-resources/fuzz/lto/` are records it made that read but are damaged.
- Test: `test_lto.sh` (an object whose record has two blocks of one name: ln45, `nm45 --ir` and
  `objdump45 --ir` refuse it).

### ln45: `cycles` through `__sac_args` and `__zp_args` (#1181)

- A `cycles` budget on a SAC function whose parameters come through a list (`__sac_args` in the stack
  convention, `-fno-zpcall`, or the plain entry used from another file or through a pointer;
  `__zp_args` in the ZP convention), or on code that calls one in another file, failed: the helpers'
  copy loops have no fixed count. Their counts come from the list after the `jsr`: the checker now
  follows the helper's one path through the call's list, instruction by instruction (the list's bytes
  known, a model stack and base page, every other value not known), and charges that path's cycles to
  the call, the same on every path. A branch on a value it does not know, or a return anywhere but
  past the list, stops it with the old "its time is not known".
- Test: `test_budget.sh` (each helper through a list of three against a copy with `.loopbound` counts,
  a long's entry, a helper that does not return past its list, C functions in both conventions within
  and over a budget).

### cc45 / ca45 / ln45: `__budget(stack = n, zp = n)` (#773)

- `stack = n`: the most bytes a path puts below the stack pointer it starts with. Pushes count, as does
  each call's return address with the most its callee uses (in any file or the library), and the frame
  cc45 makes for a function with one. A loop that pushes more than it pulls each time round counts as
  often as its bound; one that pushes as much as it pulls needs no bound. Errors: such a loop with no
  bound, `txs` / `tys` other than cc45's frames (`alloca`, `longjmp`), a call through a pointer,
  recursion.
- `zp = n`: the base-page bytes the code and its callees read or write (a pointer's 2, a quad's or
  `[zp],z`'s 4, the bytes a float copy's list names), listed by `-Rbudget`. A base-page access indexed by
  X or Y is an error (which bytes it reaches is not known). Before the link, a base-page address ln45
  places (a function's block, a `__zp` variable) leaves the budget to ln45.
- Both are always maximums: `exact` needs `cycles` or `bytes` too, and its padding's pushes count. They
  are checked where `cycles` is: by ca45, or by ln45 for code that calls into another object. In
  assembly: `.budget N, cycles, bytes, exact, line, column, "file", stack, zp`; the object's
  `OPT_BUDGET` carries them in a `Z` record. The LTO IR record format is now 6.
- cc45's frame-push loops (a frame of 8 bytes or more) carry `.loopbound`, so budgets count them.
- Every budget walk (cycles too) goes on after the list that follows a call of `__sac_args`, `__zp_args`,
  `__f32cpy` or `__f32cpz`'s forms, instead of reading the list as instructions.
- Test: `test_budget.sh` (hand-counted assembly for each limit and each error, ln45 through another
  object and a helper's list, C functions and blocks with `cycles`, `exact` and an `__interrupt` handler,
  both conventions).

### ca45: an `exact` budget that begins with a loop (#1178)

- An `exact` budget's start padding went after the label at its first instruction. When that label was
  a loop's header (an `exact` block around a loop at `-O0`, where the block's first instruction is the
  loop's test), the jump back ran the padding on every pass: the check then reported the loop's time plus
  its iterations times the padding (`__budget(cycles = 2000, exact) { while (n--) c++; }` with `n = 40`:
  52840 cycles) and failed. The padding now goes before the first label there that a jump from later in
  the code goes back to; the labels before it (a function's entry for its callers) stay before the
  padding.
- Test: `test_budget.sh` (blocks and a function beginning with a loop, nested `exact` blocks, `-O0` to
  `-O3`), `test_budget_exact_xemu.c` (a block beginning with its loop, run).

### cc45: a negative array index (#1173; also v1.8.4)

- `p[c]` with a `signed char` `c` used `c` as an unsigned byte index: `p[-3]` read `p + 253`, at every
  optimization level. The index is now sign-extended to 16 bits before the address is formed.
- `tab[i + 5]`, with an index that may be negative (a `signed char`, an `int`), read `tab + 5 + i` with
  `Y = i`: for `i = -3` that is `tab + 258`, not `tab[2]`, because the `abs,y` and `(zp),y` modes treat Y
  as unsigned. When the index cannot be shown to be non-negative, the constant is now added to Y
  (`clc; adc #c`) and the access is `tab,y`. That is exact for every in-bounds element of an array of at
  most 256 bytes. An index made from unsigned bytes and constants (`u + 5`, `chip * 0x20 + reg`) keeps
  the folded `tab+5,y`, so the common `unsigned char` (plain `char`) case is unchanged. The same applies
  to a computed `goto` through a label table, `jmp (table+c,x)`.
- Size: of the `*_xemu.c` test programs, those indexing with a `signed char` or an `int` plus a constant
  grow by 1 to 57 bytes; others are unchanged. In the library, `tgi_bpsetup.c` and `basic_gfx.c` (a
  `signed char` loop index through a pointer) grow.
- Test: `test_signed_index_xemu.c` (negative indexes into arrays and through pointers, byte and word
  elements, loads and stores; ZP, stack, `-O0`, `-O1`).

### ca45: budgets of rotated `while (n--)` loops (#1174)

- ca45's counted-loop rewrite (`ld n / beq out / body / de<r> / bne`, #1140) left a `__budget`'s
  `.loopbound` on the old test, which is no longer the loop's first instruction: the loop was reported
  as one "whose number of iterations is not known" (by default, under LTO; with `-fno-lto` the rotated
  loop was given up). The bound now moves to the loop's start, one less (a count of 0 ends the loop on
  the way in).
- In an `exact` budget, the same rewrite's exit label was lost when the padding was laid out
  (`undefined symbol '__cnt_loop_0'`).

### cc45: `__assume(e)`, facts for the optimizer (#768)

- `__assume(e)` / `__builtin_assume(e)`: a local variable or parameter compared with constants (joined by
  `&&`), true from there until the variable is next assigned; no code, `e` not evaluated. Other expressions
  are a warning and not used.
- `__budget` counts a loop whose bound or start is such a variable, at its interval's worst end (not
  `exact`): `__assume(n <= 40); for (i = 0; i < n; i++)` (part of #773).
- From `-O1` (`-fassume-facts`): the interval's top bits known 0 for reads of the variable, a 16/32-bit
  variable that fits a byte (16 bits) read in fewer bytes; the code generator indexes with Y when the
  index times the element size stays within 256 bytes, shifts and adds in one byte when the result fits,
  and compares low bytes when both high bytes are 0.
- `-fassume-check`: each `__assume` tested at run time, `__builtin_trap()` when false.
- The code generator's byte-by-byte add no longer counts a carry into a byte after `clc` when the bytes
  below cannot overflow.
- A truncation reads only the bytes it keeps, where they are (not the whole value first), unless A
  holds the value already: the library and examples 1413 bytes smaller at `-O2`.

### cc45 / ca45: a budget's code is optimized for its limit (#1166)

- `__budget(bytes = n)` alone compiles its code as `-Os` (multiplies as calls, in loops too), and
  `__budget(cycles = n)` alone as `-O2` (multiplies inline, loops rotated where no larger), whatever the
  file's level: a function's budget for the function, a block's for its own statements, the innermost
  deciding. ca45 does the same for its `-Os` choice (a loop's read-only byte in a register) inside
  `.budget` regions. Both limits, or none: the file's. `-fmul-call` / `-frotate-loops` (and `-fno-`)
  still win. Kept through link-time code generation. Part of #773.

### cc45: an 8-bit `x > n` / `x <= n` is one branch (#1168)

- An 8-bit unsigned `x > n` against a constant compiled to `cmp #n` / `beq out` / `bcs in` / `bra out`,
  two branches out of a loop, so `__budget(..., exact)` refused a countdown loop written `i > n`
  (*"a loop with another way out than its test"*), whatever its values. It is now `x >= n + 1`
  (`cmp #n+1` / `bcs`), and `x <= n` is `x < n + 1` (`cmp #n+1` / `bcc`, not `bcc` / `beq`), for `n`
  below 255, as 16-bit compares already were; also where a 16-bit value is compared with a constant byte
  (-O0's zero-extended loop variable). As a value (0 / 1), the result is read from the carry, without
  branches. The library and the examples are 316 bytes smaller (56 files of 239; none larger).
- Tests: `test_compiler.sh` (the code), `test_budget.sh` (`exact` with `i > n` and `i <= n` loops, at
  -O0, -O2, -Os, -fno-lto, -fno-zpcall), `test_gt_const_xemu.c` (n = 0, 1, 127, 128, 254, 255 against
  every byte, and 16-bit values to 511, branched on and as values, -O2 and -O0, both conventions);
  `test_budget_uloop_xemu.c`'s countdown loop is padded by `exact` now.

### `__budget`: loops past an unsigned variable's sign bit are counted (#1165)

- A loop was counted only while its variable stayed below its type's sign bit, so
  `for (unsigned char i = 0; i < 200; i++)`, an `unsigned int` stepped to 40000 and
  `for (unsigned char i = 250; i > 130; i--)` were *"a loop whose number of iterations is not known"*. A
  variable tested unsigned (an unsigned compare, or zero-extended for its test, not sign-extended) may now
  take any value of its type, for `for`, `while` and `do` loops, `exact` too. A loop whose variable would
  wrap round before its test ends it is still not counted (`i != 255; i += 2`, `i <= 255`), and signed
  variables keep their rules. Loop unrolling is unchanged; the code emitted is the same (only more
  `.loopbound` tags).
- Tests: `test_budget.sh` (the counts, at -O0, -O2, -Os, -fno-lto, -fno-zpcall; the loops that wrap),
  `test_budget_uloop_xemu.c` (the loops padded by `exact` and run, each convention, -O0, -Os).

### cc45: stores through a constant address plus an offset are absolute (#1164)

- A store to a member of a register overlay (`R->m = v` with `#define R ((volatile struct r *)0xD680)`, as
  `<mega65.h>`'s `sd`, `fdc`, `eth`, `cia1`, `SID1_VOICE()`) or to an element of a constant pointer
  (`((volatile unsigned char *)0xD680)[1] = v`) went through a zero-page pointer (`sta ($30),y`, about 4
  more instructions and two zero-page bytes); loads were already absolute. At -O1 and up the address is
  folded now, as for a load: `sta $D681`. The IR optimizer's constant fold counted a store through an
  address as one of its definitions, so the address was never folded. The library and the examples are
  775 bytes smaller (10 files of 239; none larger).
- Tests: `test_compiler.sh` (the stores at -O2 and -Os), `test_overlay_store_xemu.c` (an overlay written and
  read back at -O2, -Os and -O0, both conventions).

### `<mega65.h>`: the SD card and floppy registers (#1161)

- The SD card's overlay put the command register at `$D681`, which is the sector number's low byte:
  `sd->command = SD_CMD_READ` wrote 1 there and started nothing. `sd->command` and `sd->status` are now
  both `$D680` (write: a command, read: the status), `addr0`–`addr3` the sector number at `$D681`–`$D684`,
  and `bufsel` is `$D689` (bit 7, `SD_BUFSEL`: the SD card's sector buffer in place of the F011's). The
  "buffer address" and `$D690` "read data" members are gone: the hardware has no such registers.
- `SD_CMD_*` and `SD_BUSY` / `SD_RESET` / `SD_ERROR` / `SD_SDHC` take the hardware's values (read 2,
  write 3, busy `0x03`), the ones `<hw_io.h>` and the library already use. `FDC_CMD_WRITE` is `0x80`, not
  the WD177x's `0xA0`; `FDC_CMD_RESTORE` is 0 (the F011 has no such command); the floppy status bits are
  `$D082`'s (`FDC_WRPROT` `0x02`, `FDC_TK0` `0x01`, new `FDC_CRC` and `FDC_LOST`).
- `<mega65.h>` and `<hw_io.h>` can be included together: `<hw_io.h>`'s SD, floppy command and Ethernet
  values are macros now, the same as `<mega65.h>`'s (its `sd_command_t` and the other type names are
  `unsigned char`).
- Tests: `test_compiler.sh` (both headers in one program), `test_mega65_regs_xemu.c` (the new offsets and
  values, with `<hw_io.h>` included).

### `__budget(..., exact)`: a block in a block (#1159)

- An `exact` block whose first statement is another `exact` block compiled to an error: the outer block's
  start padding went in after both `.budget` markers, inside the inner block, which was charged for it
  (*"the longest path takes 488 cycles, 388 over"*). The outer block was also padded in the same round as
  the inner ones, from their time before their padding. Now ca45 pads a block once the `exact` blocks in it
  are padded (a round later), and puts its start padding before the inner block's `.budget`. Code with no
  such nesting is unchanged (byte for byte).
- Tests: `test_budget.sh` (three levels, a function's budget with a block at its start, a counted loop of
  blocks in a block, a raster line of four quarter-line blocks; at -O0, -O2, -Os, -fno-lto, -fno-zpcall).

### `__budget(..., exact)`: delay loops (#773)

- A gap of 19 cycles or more is padded with a delay loop instead of a NOP per cycle: `php` `phx` `ldx #n`
  `dex` `bne *-1` `plx` `plp`, 14 + 5n cycles in 9 bytes (n up to 256; one loop for each 1294 cycles, the
  cycles shared), the rest NOPs before it. No register or flag changes (2 bytes below the stack pointer are
  written). On a branch's shorter way, on a branch turned round, at the start; with `bytes` too, the loops
  join `bra *+2` and `php` `plp` when the cycles are many more than the bytes (*"300 cycles in 14 bytes"*).
  A padding of 182 cycles takes 12 bytes, not 182.
- ca45 gives each loop its exact count (`.loopbound n, exact`, in the object for ln45): `exact` counts it as
  any other loop.
- Tests: `test_budget.sh` (a delay at the start, on a branch turned round, in a mix with `bytes`, three
  loops for a long gap, each checked byte for byte), `test_budget_exact_xemu.c` (a 600-cycle function and a
  lopsided `if` run).

### `__budget(..., exact)`: loops padded (#773)

- A loop in an `exact` cycles budget is padded now (it was an error). It needs its exact number of times:
  `.loopbound N, exact` (new: the loop's first instruction runs exactly N times each time it is entered),
  which cc45 writes for a counted loop whose only way out is its test (no `break`, `return` or `goto` out;
  also the 8-time loops of an `__interrupt` function's entry and exit). The check follows a loop's ways round
  and its ways out apart: each is evened (NOPs, a branch turned round), so that the loop takes N - 1 times
  the one plus the other. Loops in loops, in a block, and in a function called in the same file.
- ca45 checks that such a loop has one way out. Errors: *"a loop that can end early: exact counts a loop
  whose only way out is its test (in assembly: .loopbound N, exact)"*, *"a loop with another way out than
  its test: exact cannot count it"*.
- The exact count reaches ln45 in the count's top bit (`OPT_BUDGET`'s `N` records, the format unchanged).
- Tests: `test_budget.sh` (a loop written by hand, its code checked byte for byte; the two errors; C loops
  at each level and convention, one checked byte for byte), `test_budget_exact_xemu.c` (`for`, `while`,
  `do` and nested loops run, each convention, with and without LTO).

### `__budget`: while and do loops counted (#773)

- cc45 counts a `while` or `do` loop (or a `for` loop its `for` matcher left) whose variable starts at a
  constant, changes by the same constant each time round and is tested against a constant: `while (i < 10)
  { ...; i++; }`, `while (n--)`, `do { ... } while (++i < 10)`, `while (1) { ...; if (++i == 7) break; }`;
  the step may be written on several ways through the body (`i += 2` in both arms of an `if`). From the
  loop's header every way through it is followed with what was added to the variable: the same at each
  block whichever way it is reached, and the same at each jump back. A test that every way back passes
  bounds the loop. Not counted: a step that differs by the way round, or that a loop inside changes, a
  start or a bound in a variable. Its header gets `.loopbound N`, N the times it runs.
- The message for a loop not counted says *"cc45 knows it for a loop whose variable has a constant start,
  end and step"*.
- The code is the same byte for byte (the examples and the test programs at -O0, -O2 and -Os) but for one
  program at -Os, whose two zero-page pointers trade places.
- Tests: `test_budget.sh` (seven loop forms at each level and convention, `while (n--)` counted by hand,
  three loops not counted).

### `__budget(..., exact)`: the code padded to its limits (#773, phase 4)

- `exact` makes a budget's limits exact: with `cycles = n` every path takes exactly n cycles, with `bytes = n`
  the code is exactly n bytes. ca45 pads the code after its optimizer and lays it out again (a few rounds
  while branch sizes settle): NOPs on the shorter way from each conditional branch; a taken way that is the
  shorter, the branch turned round over the NOPs and a `bra` to where it went (a label `__budget_pad_N`); then
  the cycles still missing at the start. With `bytes`, filler after a function's last instruction when it
  cannot run on (no time), else NOPs at the start, or with `cycles` too a `bra` over the filler, or
  `bra *+2` and `php` `plp` for more cycles than bytes. No NOP goes right before a `(zp),z` instruction (it
  would make it `[zp],z`): a `bra *+2` for the last 4 cycles, or the NOPs after that instruction.
- The check (ca45, or ln45 with link-time code generation) wants every path's cycles, and the bytes with the
  filler, exactly at the limits: *"every path takes 60 cycles; its code is 64 bytes"*. The filler reaches
  ln45 in the object (`OPT_BUDGET`, new kind `P`).
- Errors: a path already over the limit (*"its paths evened out take 38 cycles (the longest 36), 18 over"*),
  a limit the padding cannot reach (*"9 more bytes in only 2 more cycles"*), a loop (not yet), a call or jump
  to code of another function whose paths differ, a call into another file or the library. Interrupts are
  left as they are.
- Loops: a `for` loop that declares its variable (`for (unsigned char i = 0; ...)`, its start a truncated
  constant) is counted now; the code is the same byte for byte (the examples, the test programs and the
  library at -O0, -O2 and -Os).
- Tests: `test_budget.sh` (hand-written: the `(zp),z` rule both ways, a branch turned round, the mixes of
  bytes and cycles, the code checked byte for byte; C at each level and convention; the errors),
  `test_budget_exact_xemu.c` in `test_xemu.sh` (every padded path run: if / else, a branch turned round,
  switch with filler, a call, a pointer, a long way turned round with 16-bit branches, a block; both
  conventions, -O0, -Os).

### `__budget`: loops with a known number of iterations (#773, phase 2)

- A loop in a budget's code, or in a function it calls, is counted when its number of iterations is known:
  at most N - 1 times its longest way round plus its longest way out, N the times its first instruction runs
  each time the loop is entered. Loops are the machine code's natural loops (a jump back to an instruction
  every path to the jump passes), found by dominators; nested loops are counted each time round the outer
  one, and the error's line breakdown multiplies the way round by its count.
- cc45 tags each counted `for` loop (a constant start, end and step, a variable only its increment changes,
  the body entered only at its top; up to 2^20 iterations) with `.loopbound N, "@label"` at the function's
  end, at every level; the code emitted is the same byte for byte (checked on the examples, the test
  programs and the library at -O0, -O2 and -Os). A tagged function can still be inlined.
- ca45: `.loopbound N` (the next instruction) and `.loopbound N, label` give a loop's count by hand. Every
  object carries its loops' counts and its self-modified instructions (`OPT_BUDGET`, new kind `N`), so ln45
  counts the loops of another file or the library, budget or not. The library's interrupt helpers
  (`__jsr_isr_save` / `__rc_isr_save` and their restores) are tagged.
- `__interrupt` functions' entry and exit loops (the hardware multiplier's registers) are tagged: a budget on
  an interrupt handler now works.
- Errors: a loop with no known count (*"a loop whose number of iterations is not known ..."*), one entered
  other than at its first instruction, one with no way out.
- ln45 `--gc-inputs`: an object compacted keeps its budgets' offsets in step with its code (a budget had been
  checked at the wrong place).
- Test `test_budget.sh`: hand-written loops (the arithmetic: 136 and 172 cycles, nested), a loop entered in
  its middle, `.loopbound` errors; C nested loops with a break at each level, 300 iterations over a budget,
  a while loop, an interrupt handler, a loop in another file with and without a known count, `--gc-inputs`.

### `__budget`: calls into other files and the library, checked by ln45 (#773, phase 3)

- A budget whose code calls or jumps into another object (another file, the library) is checked by ln45 once
  the program is linked: ca45 puts it in the object (`OPT_BUDGET`, `$1A`: its limits, the line map of its
  code), and ln45 follows its paths through the program, into the functions called. The error names the
  function of another object a problem is in and the line of the call (*"(in '_spin', called on line 6)"*).
  `ln45 -Rbudget` reports each budget met; cc45's `-Rbudget` passes it.
- With link-time code generation (the default from `-O1`) ln45 checks every budget, on the code it generates
  for the program: cc45 passes ca45 `--budget-at-link`, so a budget is checked once, on the code that runs, and
  `cc45 -c` reports budgets only with `-fno-lto` or at `-O0`.
- Still errors: a loop (also in the function called; an `__interrupt` function's entry and exit loop over the
  hardware multiplier's registers), a call through a pointer, `exact`.
- Test `test_budget.sh`: hand-written objects calling each other (the arithmetic), C calling into another file
  (at -O2, -ffunction-sections with --gc-inputs, -flto) and the library, each budget reported once.

### `__budget`: limits on a function's or a block's cycles and bytes (#773, phase 1)

- cc45: `__budget(cycles = n, bytes = n)` in front of a function (or its prototype) or of a block in one. The
  build fails when the code emitted can take more cycles (the 45GS02 at 40 MHz) or is larger than stated. ca45
  checks it once the object's code is final (ln45's link-time code generation included): every path from the
  function's entry or the block's start, through the machine code, to a return or the block's end; a call into
  the same file adds the callee's longest path, a taken branch its extra cycles, an unknown page crossing one.
  The error gives the longest path's cycles by source line; `-Rbudget` (cc45 and ca45) reports each budget's
  values as notes. A budgeted function is not inlined.
- Not checked yet, each an error that says so: a loop in a budget, a call to another file or the library (an
  `__interrupt` function's entry calls `__jsr_isr_save`), a call through a pointer, and `exact` (#774, merged into
  #773: the code padded to exactly the limit).
- ca45: the directives `.budget N, cycles, bytes, exact, line, column, "file"` and `.endbudget N` (no code).
  The IR record's format is 4 (a function's budget; the block markers are a new IR operation, `mark`).
- Test `test_budget.sh` (the arithmetic on hand-written code, cc45's notes and errors at -O0 / -Os /
  -ffunction-sections / -fno-zpcall / -flto, the syntax's errors).

### fopen("$", "rb") reads the directory (#1092)

- `fopen` of `"$"`, `"$0"`, `"$:PATTERN"` or `"$0:PATTERN"` in a read mode sends the name to the DOS as given
  (no `0:`, no `,T,M`) on secondary address 0: the program reads what `LOAD"$"` gives, the load address and the
  listing's lines; `"$:a*"` lists only the names that match. In a write or append mode it fails with `EINVAL`.
  `"0:$"` and `"$x"` stay files' names (#785). `cbm_opendir` / `cbm_readdir` are unchanged.
- Test `test_fopen_dir_xemu.c` (a D81 with two files, both conventions).

### Size: 16-bit `x += y` on globals, a smaller startup, two pass-order fixes

- cc45: `x += y` / `x -= y` with 16-bit globals is `lda x / clc / adc y / sta x / lda x+1 / adc y+1 / sta x+1`
  (19 bytes, was 33): the right-hand global is read where it is also when the load of `x` comes between (neither
  volatile), and the sum is stored byte by byte straight into the global when the result has no other use
  (not volatile, far, on the base page or a parameter's storage). Test `test_global_addsub_xemu.c`.
- crt0: `main(argc, argv)`'s setup moved into the library's `mainargs.s45` (linked only when `main` takes
  parameters: it leaves argc / argv in `$10-$13` and pushes them under its return address); crt0's weak
  `__mainargs` is an `rts`. The BSS fill's count is ln45's new `__bss_size` (never 0: the base page is in BSS),
  not computed and tested at run time. Every program 66 bytes smaller (hello_world 507 -> 441).
- ca45: quad moves (`sta x / stx x+1 / sty x+2 / stz x+3` -> `stq x`) run before SeqExtract, which took such
  runs into routines as four stores; the constant-store scan (#1138) knows `ldax #v` writes A and X.
- The examples 4300 bytes smaller (all 52), the library's code 2059. The guides' sizes updated.

### ca45: a constant's load dropped when another register holds it (#1130, from #1138)

- `ld<r> #k` (A, X, Y or Z) with another register q holding k: when every read of r until it is written again (or
  an `rts` that does not read it, per `cc45.retx` / `rety`) is a plain base-page or absolute store, those stores
  become `st<q>` and the load goes. `ldx #1 / stx m` with A 1 is `sta m`; `lda #0 / sta m / sta n` with X 0 is
  `stx m / stx n`. q unchanged up to the last store, no label (but one just before the `rts`), branch or call
  between, the flags the load set not read; a store among the four of an `stq` run is left to that.
- #1138's tests: `test_const_store.s45` (three cases where it fires, six where it must not) and its xemu test as
  `test_const_store2_xemu.c`.
- The examples 73 bytes smaller (26 of 52; 9 are 1-3 bytes larger, a SeqExtract run no longer shared), the
  library's code 231 bytes. The getting-started tutorial's program 2368 bytes.

### cc45 / ca45: the examples that did not shrink (size follow-ups to #1130 / #1140)

- SeqExtract takes runs of 3 to 8 instructions (6+ bytes), not only 4, ranked by the bytes all their occurrences
  save: `bitfield_demo`'s `ldy #0 / sta ($36),y / sty $30` (6 times) shared again (it was 9 bytes larger after
  #1130). The library 13 KB smaller.
- const-store (#1130) also when the store is a few instructions on: `lda #k / ldx #j / sta m / stx m+1` (a word
  constant) with a register holding k is `st<R> m / ldx #j / stx m+1` (only X, Y, Z loads and stores between,
  immediate or base page and not m; m a base-page byte).
- 16-bit unsigned `<` / `>=` by subtraction, C = not less: `cmp #lo / txa / sbc #hi` (5 bytes, not `cmp.16`'s
  `cpx / bne / cmp` 6), or `lda lo / cmp #lo / lda hi / sbc #hi` from where the operand is kept (X not used);
  `<=` / `>` a constant as `<` / `>=` the next one. Signed `<` / `>=` from where the operand is kept the same way.
- A `__regparm` `char` argument is loaded into A alone in the ZP convention too (no `ldx #0`).
- A string's (a global's) address passed to a stack-convention call, `printf("...", ...)`, is pushed by
  `phw #sym`, not loaded, stored in a temporary and pushed as `phx` / `pha`.
- The examples against main before #1142: 814596 → 807464 bytes (48 of 52 programs smaller; `overlays`'s
  `.ov1` 867 → 839, `hello_world` all runtime assembly, `far_scroller` +1).

### ca45: constants stored from a register that holds them (#1130)

- `lda #k / sta m` with X, Y or Z holding k (the machine state's, through labels) is `stx` / `sty` / `stz m`, 2
  bytes less, when nothing reads A after the store before it is written again nor the flags the `lda` set.
- A constant stored again further on in straight code, with no register holding it: the first `lda #k` becomes
  `ld<R> #k` for an X, Y or Z not read after it (Z first; the same size and flags), and the stores of k from there
  on use it: a job or struct filled field by field with zeros between other values is `ldz #0` once and `stz`
  for each zero.
- Stalingrad's `read_sector`: 199 → 193 bytes (the `ldx #0` already there serves every zero of the DMA job).
- Not on the second path of a `?:` / `&&` diamond (`lda #j / sta m / bra L / lda #k / sta m / L: lda m`) when m
  dies after the reload (stored again, or a call reached first): there the reload goes and each path keeps
  `lda #k`, which `st<R>` would stop (ext_tour: 4 bytes). The examples: 814596 → 814209 bytes in all (33
  smaller, 1 larger: `bitfield_demo` +9, a tail no longer shared), the library unchanged.

### cc45 / ca45: loop-invariant bytes in a register, inc / dec pairs cancelled (#1140, follow-up)

- A ZP-convention function's byte parameters (`$10`-`$2F`) are loop-register candidates (#827): one only read in
  a loop is loaded into a free register once on the way in (`ldx $12` ... `txa`, not `lda $12` each pass), and a
  byte the loop only reads is not stored back after it. With `-Os` only where that is no larger. A loop's store
  back is also left out where the byte is dead (an `rts` after the loop).
- Counted loops (`while (n--)`): the counter may be in Z (`lda b / taz`, when the body uses X and Y or the result
  is in X), and the register is picked from those not read after the loop. A counter the body reads (`tab[n]`) is
  kept in a register by #827 instead (`dey` ... `tya / bne`). The rewrite now also requires A not read where the
  body starts.
- `++n; ... n--;` and `--n; ... n++;` on a base-page byte (a parameter or a register-pool local) with straight
  code between that does not write it: both go, a load of `n` between them becomes the load and `inc a` / `inx` /
  `iny` (`dec`...), and nothing reads the flags after. Globals keep both (a global may be volatile, which the
  assembly does not say).
- Stalingrad's `fill_span`: 49 bytes at `-O2` (48 before, `v` in X now: 1 byte for no load in each pass), 49 at
  `-Os` as before.

### cc45 / ca45: far pointers in a 16 MB segment, counted loops in a register (#1140)

- Far pointer arithmetic (`p + n`, `p += n`, `p[i]`) may leave the address's top byte alone: an object reached
  through a far pointer stays in one 16 MB segment, as every MEGA65 memory does (64 KB banks are crossed as before).
  A byte added in place is `lda/clc/adc/sta/bcc/inw` (11 bytes, not 15); in Q, `inx/bne/iny` without `bne/inz`.
  `-ffar-span` or `#pragma cc45 far_span` carries through all 32 bits. The IR records it (`Inst::inSeg`; IR object
  format 3: objects of an earlier build link without link-time code generation).
- ca45: cc45's `while (n--)` over a byte the body does not use keeps the counter in X (or Y), tests it once on the
  way in and loops with `dex / bne` (1 byte less, and no `dec`/`lda` of memory in each pass). A function's
  parameter bytes (`$10`-`$2F`, ZP convention) count as its own for it.
- ca45's register liveness takes `ldq` as writing X, Y and Z (Z read only as its index).
- Stalingrad's `fill_span` (#1128's example): 53 → 48 bytes; Stalingrad's own is 34 with the pointer kept in
  base page by its caller (#1140).

### <ssh.h>: a channel without a terminal, its stderr apart (#1126, #1127)

- `ssh_exec(&c, command)` and `ssh_subsystem(&c, name)` open a session channel with an `exec` or `subsystem` request
  and no pseudo-terminal, so the bytes are not changed (line ends, echo, control keys): what sftp and scp need.
  `ssh_subsystem(&c, "sftp")` works with an sshd that has only `internal-sftp` or a restricted shell, which the
  shell-and-`stty` workaround did not.
- `ssh_eof(&c)` sends CHANNEL_EOF: the command sees the end of its input (`cat` ends; scp's upload ends with it).
  `ssh_send` fails with `ENOTCONN` after it.
- On such a channel `ssh_recv` gives the command's output only: stderr can no longer corrupt an SFTP packet or an
  scp record. Stderr is passed over unless the program calls `ssh_recv_stderr(&c, buf, len)`, which gives what has
  come on stderr without waiting and, from its first call, keeps it: `ssh_recv` then fails with `EAGAIN` while
  stderr waits. A shell's stderr still comes through `ssh_recv`, as a terminal shows it.
- `ssh_t` has two bytes more (`tty`, `ext`; 239), and the client's work area two more (1203 bytes; `SSH_LOW_RAM`'s
  is `$0400`-`$08B2`). A channel opened again after the server closed one starts with its end, exit status and
  window count reset.
- `test_ssh_xemu.c -DEXEC` (zp, stack, `SSH_LOW_RAM`): the conversation from `gen_ssh_test.py exec`, the client's
  bytes checked; `src/test/hw/sshexec_hw.c`: the issues' checks against OpenSSH on a MEGA65.

### cc45 / ca45: conditions branched on, dead pool stores (#1131)

- A `for` or `do`-`while` condition with `&&` / `||` (also under `!`) branches on each side, as `while` and `if`
  did, not 0 / 1 made in `$30` and tested (12 bytes). The right-hand side still runs only when the left does not
  decide.
- ca45's base-page liveness (the dead-store pass) no longer takes `#<sym` / `#>sym` of an imported symbol or of the
  file's code, data or bss as the address of a pool byte, and takes `sta $30+1` (an expression) as the store it is.
  A store into `$30`-`$7F` that every path overwrites goes across those too.
- A parameter read only before the first call was already used where it arrives (item 3 of the issue: the copies
  in its example are of parameters read after calls).
- In the reconstruction of the MEGA65 game's disk routines: 647 bytes to 621 (`fdc_seek` 97 to 83, `find_file`
  234 to 222).

### cc45: address arithmetic folded (#1132)

- `(unsigned)&sym & 0xFF` and `(unsigned)&sym >> 8` made a byte are `lda #<sym` / `lda #>sym` (a relocation), not
  the address loaded into A:X and then masked or shifted: a DMA job's address bytes 10 bytes to 5 each.
- `p[k + i]` with `p` a pointer, `i` a byte and `k` a positive constant reads and writes element `i` of `p + k`:
  `(p'),y` with `Y = i` (27 bytes to 20), not `i + k` worked out in 16 bits and added to `p`. (`i + k` may pass 255,
  so `Y = i + k` alone would be wrong.)
- In the reconstruction of the MEGA65 game's disk routines: 678 bytes to 647 (`read_sector` 217 to 199, `find_file`
  247 to 234).

### ca45: dead ldx #0 before same-file calls, cmp #0 before rts, quad stores before a label (#1129, #1133)

- The dead-`ldx #imm` liveness follows a call from a cc45 function to another (not weak) of the same file into the
  callee instead of taking the call as reading X and the flags, and passes over cc45's `.loop`, `.loop_vars`, `.sac`, `.local`, `.zar` and
  `.dbg_var` lines (no code), which stopped it in every loop and at every function entry. A call to another file's
  function, or in hand-written assembly, still counts as reading them.
- `cmp #0` goes before the `rts` of a cc45 function whose caller reads no flags (`lda $D082 / cmp #0 / bmi`).
- The flag-reload removal (#821) no longer uses its record of the flags in a round after another rewrote the code:
  `ldx $zp / txa` made `lda $zp` in the `txa`'s place could lose that load before a branch. It was hidden while `.loop`
  lines stopped the analysis.
- `sta x` / `stx x+1` / `sty x+2` / `stz x+3` becomes `stq x` when the next instruction sets N/Z without reading
  them, a label on it too (12 bytes to 5 for an absolute `x`); an `ldq x` right after `stq x` goes when a `stq`
  follows it.
- In a reconstruction of a MEGA65 game's disk and fill routines: 736 bytes to 711 (a far-pointer fill loop 82 to 67).
### cc45: tighter loops (#1128)

- `while (n--)`: the loop tests `n` and decrements it at the start of the body (and after the loop only when `n` is
  read there): `dec n` and `lda n` / `bne`, where the old value had to be kept apart from the new (11 bytes).
- A global that a loop reads and writes is kept in a temporary for the loop (LICM's scalar promotion): loaded before
  it, stored on each way out. Only in a loop with no call, inline asm, return, or near-pointer load or store, and for
  a non-volatile scalar accessed whole. Far-pointer stores are taken not to reach it (#1128's proposal).
- A long global is loaded and stored with one `ldq` / `stq` (5 bytes, not 12). A base-page long plus a byte
  constant in place is `lda / clc / adc / sta / bcc / inw / bne / inc` (15 bytes, not 20).
- Far stores one after another through the same pointer keep A when it holds the byte already (a non-volatile
  value's base-page byte) and step Z with `inz`.
- The issue's `fill_span` is 53 bytes (67 after #1133, 82 before); its loop is 34 bytes an iteration (79 before).
- The library is 500 bytes smaller (30 objects, none larger); the examples 495 bytes (28 of 52 programs smaller,
  none larger: mandelbrot 105, ntptime 82, ext_tour 48).
- Test `test_loop_globals_xemu.c` (both conventions). `test_compiler.sh`'s `__zp` check: a `__zp long` is read with
  `ldq` in base-page mode now (`R_LOWX`); an indexed `__zp` array keeps the absolute check (`R_WORD`).

### crt0: the BSS fill's DMA job is data (#1119)

- crt0 built the 12-byte DMA job that fills BSS on the stack at every start, then pulled it off again. The job is now
  12 bytes in crt0's init code (RAM, outside the BSS it clears), with only its count stored at start, in both
  conventions' crt0. Every program is 21 bytes smaller (an empty `main`: 367 bytes, now 346).

### ca45: fewer reloads after a store; tail calls past cc45's line info (#1121, #1122)

- `sta x` / `lda x`: the reload goes when the N/Z flags are already A's. They now are after `adc`, `sbc`, `and`,
  `ora`, `eor` and the accumulator's shifts, `inc a`, `dec a` and `neg`, as well as after a load. The reload also goes
  for a variable's symbol (a relocatable address, a function's base-page block), which the machine state does not
  follow, with other stores of the register between. An I/O register (`$D000`-`$DFFF`) is always read again, and the
  existing store-forwarding of absolute addresses now leaves those alone too.
- `TailCall` looks past `.loc` lines: cc45's `jsr x` / `.loc` / `bra @__return` (the `bra` an `rts` by then) is a
  `jmp x`.
- The examples are 266 bytes smaller in all (glamlambs 67, musicgen 44, invaders 16, the TGI demos 14 each).

### cc45: smaller code of its own, without ca45's clean-up (#1118, #1121, #1122)

- A call with nothing after it but the return is emitted as `jmp f` (the callee returns to the caller's caller), in a
  function whose return is a plain `rts`: not in an `__interrupt` function or one with a stack frame.
  `-fno-tail-call-optimization` (and `CC45_NO_TAIL_CALL=1`) keep the `jsr`.
- No `lda X` right after `sta X` (a base-page byte or a function's static storage, never I/O): A holds the value. The
  flags then count as not A's, so a following branch tests A first. An `lda` in inline assembly is kept as written. The
  stores of a byte to a global or through a pointer take the value from A when the instruction before stored it.
- `x & 0xFF` is `ldx #0` alone; in the byte-by-byte AND / OR / XOR, a byte with `& $FF`, `| 0` or `^ 0` is just loaded.
- An array element's address with a byte index into bytes: `ldx #>base / clc / adc #<base / bcc / inx`, and a scaled
  index plus the base without going through scratch.
- ca45's passes do the same for hand-written assembly (#1123). The examples are 429 bytes smaller than with those
  passes alone (rogue 102, glamlambs 78, musicgen 60).

### ln45: link-time code generation in parallel; a faster base-page plan (#1110)

- ln45 generates and assembles the objects with IR at once, in worker processes (one per core, larger objects first).
  `CC45_LTO_JOBS=N` sets how many; `1` does the work in ln45 itself. An `-Os` object's size trials (#1086) run in the
  same workers.
- The base-page plan (`--zp-plan-out`, and LTO's choice of blocks) checks each candidate on indices and a reach
  matrix. Before, every candidate re-sorted and re-placed every block through maps keyed by name.
- The output is the same bytes as before, and the same with any number of workers (`test_reproducible.sh` links with
  4 and with 1). With the machine busy, astrocrash's link took 20 s instead of 60 s, its `--zp-plan-out` link 17 s
  instead of 74 s, and the `-Os` game's 9 s instead of 16 s (`link-time-codegen.md` B.11).

### Tests: the file readers fuzzed (#1099)

- `make fuzz` / `make fuzz-run` (`src/test/fuzz/fuzz.sh`) build and run fuzz targets for the `.o45` reader (with the
  IR record in it), the `.lib` reader, the IR record on its own, pack45's decoder, the overlay description, and
  objdump45 and nm45 as a whole on objects, archives, PRGs, binaries and overlay files. The seed corpus is the
  toolchain's own output. With clang they use libFuzzer; without it, `src/test/fuzz/fuzz_main.cpp`, a mutator of our
  own. Both build with ASan and UBSan. An input that crashes is kept in `src/test-resources/fuzz/<target>/`, and a
  `make test` step replays those (with `make SANITIZE=1`'s flags under `make sanitize-test`).
- Fixed what it found:
  - An `.o45` option with a length byte of 1 was read as a reversed range. That is undefined behaviour, and here it
    threw an exception nm45, objdump45 and ln45 did not catch, so they aborted. Such an option is now an error.
  - The IR record's element counts came from the file unchecked, so a damaged record could ask for gigabytes. A count
    larger than the bytes left in the record is now an error.
  - `nm45 --ir` / `objdump45 --ir` read past an instruction's operands, or a function's parameter names, when a damaged
    record gave too few.

### cc45: a self-call that starts a loop saves the values live around it (#1107)

- A function that calls itself as the first instruction of a loop, with static allocation, did not save the values
  live around the loop's back edge across that call, so the inner call overwrote them (`emitSelfCall`, the same strict
  comparison #1107 fixed in the register allocator). Test: `test_selfcall_loop_xemu.c`.

### Tests: builds are reproducible (#1100)

- `src/test/test_reproducible.sh` (a `make test` step) compiles and links multi-file programs twice, the second time
  in another directory with another `TZ`, locale and `TMPDIR`. They are the `lto_*` tests' programs in both
  conventions and at `-Os`, and an overlay program, copied and mapped. It checks that the objects, PRG, map, overlay
  files and `--lto-report` are the same bytes. It also builds the library twice, into directories of its own, with
  `-j1` and with a job per core, and checks that every library and object matches. Everything matched; so did
  astrocrash, sshterm and a 23-object game linked twice by hand.

### ln45 `--lto-report`: the work and its time (#1104)

- The report ends with the number of objects with IR, how many times their code was generated, the base-page rounds
  and any `-Os` size trials. Its last line is the seconds spent generating and assembling, and in link-time code
  generation altogether. `doc/architecture/link-time-codegen.md` B.11 records the times of the largest programs.
  astrocrash's link takes 17.5 s with LTO, against 8.6 s to compile all its files and 0.2 s without LTO. The fixes are
  #1110.

### An `__interrupt` handler keeps the math unit's inputs (#1108)

- A handler that multiplied or divided could corrupt a multiplication or division the interrupted code was in the
  middle of. The math unit's inputs (`$D770`-`$D777`) feed both the product and the quotient, and the prologue did not
  save them. It now pushes the eight bytes, and the epilogue writes them back before anything else. In a test with
  three raster interrupts a frame, 126 of 600 interrupts had given a wrong product. Test `test_isr_math_xemu.c`
  (both conventions).

### Tests: cross-file cycles given frames, with an interrupt handler and overlaid storage (#1103)

- `src/test-resources/lto_isr` (in `test_lto.sh`, both conventions): a raster interrupt runs a cross-file call cycle
  that LTO gave stack frames (B5) while the main program is in it, with a cross-file function inlined into the handler
  (B7). A static-allocation function keeps its array across a call through the cycle into another one, and their
  storage is not overlaid. A handler that reaches a static-allocation function through the cycle is still the link's
  error. It found #1108.

### Tests: every IR and `CodegenOptions` field is in the LTO record (#1102)

- `src/test/check_ir_serialized.py` (a `make test` step) reads the members of the IR's structs (`Operand`, `Inst`,
  `Block`, `Function`, `Module` and the structs in it) and of `CodegenOptions` from their headers. It fails naming any
  member that `IRSerializer.cpp` does not both write and read, unless the script lists it as not needed, with the
  reason. Before, a missing field showed only when some test program used it and its LTO build differed.

### al45 `mega65-bp-unreserved`: fixed base-page bytes where ln45 places blocks (#1101)

- A follow-up to #1075. al45 warns when a cc45-profile module uses a base-page byte in `$80`–`$F1` at a fixed
  address (an equate or a number, in base-page mode) without a `.bpreserve` that keeps it clear. ln45 places the
  functions' base-page blocks and the `__zp` variables there. Code on page 0 (after `tab`, or between `__bp_rom` and
  `__bp_prog`) is not reported. An audit of the library's assembly (`lib/stdlib_asm`, crt0) and the C library's
  inline asm found no such use: the only fixed bytes there are BASIC's and the KERNAL's, used on page 0. `make
  lint-lib` keeps it so. Test `test_al45.sh` (`bp_unreserved.s45`, `bp_reserved.s45`).

### `$C000`-`$CFFF` is every program's RAM; `MEGA65_RAM_C000` removed (#1090)

- crt0 maps the ROM at `$C000`-`$CFFF` out for every C program, as `<mega65.h>`'s `MEGA65_RAM_C000` (#1020) did:
  the program, its data and BSS may reach `$CFFF`, and the default CPU stack top is `$CFFF` (the heap ends at
  `$C000`), 4 KB more for each program. `MEGA65_RAM_C000` is gone (a program naming it no longer compiles: delete
  the line). crt0 defines `___ram_c000` and links `ram_c000.s45`; ln45's RAM top is `$D000` for a program with crt0;
  the library's `__stack_top` is `$CFFF`.
- The ROM comes back wherever the KERNAL needs it: `__rom_call` (disk and file I/O, `cbm_k_*`, `__jsr` to the ROM)
  as before; the bell (`CHR$(7)` from `putchar`, `puts`, conio), whose code is in that ROM, through `__chrout`
  (`chrout.s45`: on the page-1 stack, since the 16-bit stack is under the ROM); `__basic_call`'s return to BASIC
  (`basic45 --link`: `__ramc_exit` on each return, so BASIC's disk commands work between `SYS` calls); a compiled
  BASIC program's `DLOAD` chain. Code that runs with the ROM mapped in (`__basic_call`, basic45 `--link`'s thunks,
  `__chrout`) is in the `init` sub-segment, below `$C000`.
- Not available: the RESTORE key (the NMI only returns) and `BRK` into the monitor, as with `MEGA65_RAM_C000`.
  ln45 warns of an `__interrupt` handler placed at `$C000`-`$CFFF` (an interrupt during a ROM call would run the ROM).
- Every program is 57 bytes larger (`ram_c000.s45`: the ROM out and back, the NMI vector), one that prints 125
  (`__chrout`); `__rom_call`'s gate, which maps the ROM in around a ROM call, is linked with `__rom_call` only
  (`rom_call.s45`, in the `init` sub-segment).
- Tests: `test_ram_c000_xemu.c` without the macro, and the bell; `test_basic45_link_c000_xemu.bas`: `SYS` into C with
  data at `$C200`, a disk file written and read in BASIC, the `SYS` again, `PEEK` of the variable in `BANK 0`. The
  test scripts' "never ran" check reads `$CFF0`-`$CFFF` as well as `$BFF0`-`$BFFF` (`run_xemu_hw.sh`'s datagram
  carries both). On a MEGA65: 64 of `make test-xemu`'s tests (`run_xemu_hw.sh`: the stack, printf, floats, the
  heap, interrupts, setjmp, conio…), and programs with data, code and the stack at `$C000`-`$CFFF` and the bell, in
  both conventions and the 8-bit stack, and the `basic45 --link` case (`SYS`, the ROM back in BASIC, `PEEK`); its
  disk reads were not checked there (a program started by etherload reads nothing from drive 8 with or without
  this change), only in xemu.

### ln45 LTO at `-Os`: inlining across files only where the code is no larger (#1086)

- An `-Os` object's record says so (`CodegenOptions::linkInlineNoGrow`), and ln45 inlines another object's function
  into its code only where that code is no larger: the object's code generated and assembled with and without each
  callee. A small function called from 17 places (each inlined copy 9 bytes over its `jsr`) made a program 153 bytes
  larger at `-Os`; it is now as large as without LTO. `--lto-report` lists the calls kept and the bytes inlining
  would add. `-O2` and up inline as before.

### ln45 LTO: no inlining of a function that reads a file-static struct's member (#1084)

- B7's check for a callee naming its file's statics compared the operand's whole name, so a static read at an offset
  (`@_closet+2`, a struct member) passed, and the inlined code named a symbol the caller's object cannot reach
  (`undefined symbol '_closet'`, the link failed). It now compares the symbol, as it does for the externs the copied
  code needs: a global struct's member (`@_shelf+3`) inlined made `_shelf+3` an extern; now `_shelf`.

### disk45 `create --dir-sectors N`: files on the directory track (#1082)

- The directory keeps `N` sectors of its track (marked used in the BAM, recorded in two bytes the format leaves
  unused), and files use the track's other sectors once the rest of the disk is full. D64, D71, D81, D65, D80, D82
  (X64, G64, G71); `add`, `copy`, `validate`, `repair`, `dir-shrink` and `dir-ensure` follow it, a full directory is
  an error, `list` and `info` show the extra sectors (`0 blocks free (+7 on the directory track).`). A D81 made with
  `--dir-sectors 6` has 31 more sectors for files. The MEGA65's DOS reads the files (`test_dir_sectors_xemu.c`).

### ca45 `.bpreserve`: base-page bytes an asm module keeps at fixed addresses (#1075)

- `.bpreserve lo[, hi]` says which base-page bytes an object uses at fixed addresses (its variables as equates). ln45
  keeps the functions' base-page blocks, the `__zp` variables and the ZP segments below the lowest such range, with or
  without link-time code generation: with LTO's program-wide choice the blocks could reach `$F1` and overlap them. A
  range over the compiled code's own bytes (register pool, parameters, scratch, the temps from `$F2`) is a link error.
  Test `test_lto.sh`.
### disk45 mount: files are the mounting user's, dated as the image (#1094, #1093)

- The fix of v1.8.2 (from the maintenance branch `v1.8.x`): `getattr` left the owner and the times at 0, so every entry
  was root's and dated 1 January 1970, and on macOS macFUSE refused the mounting user's writes. Every file and directory
  is now owned by the mounting user (its uid and gid at mount time) and dated with the image file's modification time.

### disk45: FUSE 3 support builds on macOS with macFUSE (#1077, #1074)

- The fix of v1.8.1 (from the maintenance branch `v1.8.x`): `disk45_fuse.cpp` includes `<fuse.h>` (pkg-config's include
  path for fuse3 is the `fuse3` directory itself; macFUSE's headers are not below a default include path), and on Darwin
  the Makefile defines `FUSE_DARWIN_ENABLE_EXTENSIONS=0` (macFUSE's Darwin API extensions change `statfs` and `readdir`).

### Link-time code generation, stage B5: call cycles across files under static allocation (#1054)

- A static-allocation function on a call cycle that crosses objects is generated with a stack frame when its object
  has IR, as cc45 gives one to a function on a cycle within a file: such programs link without
  `#pragma cc45 recurse`. A function of the cycle without IR (machine code, `-fno-lto`) is still the link error.
  `--lto-report` lists them (`frame _f`). Test `test_lto.sh` (`src/test-resources/lto_cycle`, both conventions, xemu).

### Link-time code generation, stage B7: inlining across files (#1056)

- ln45 inlines a small function from another object into its callers, by cc45's own rule for inlining within a
  file (`-fmax-inline-ir-size`, at `-O2`): cc45 records which functions it would inline (`Function::inlineCandidate`
  in the IR record) and whether a file inlines at all (`-fno-inline-small-functions` turns it off). A function that
  uses a file-static of its own file, has a static local, is weak or is defined by two objects is not inlined; code
  stays in its overlay (only between objects of the same overlay or resident ones, never out of a `--far-object`).
- The inlining is on the IR (`IRInline.cpp`: cc45 inlines from the syntax tree, which ln45 does not have); each object
  is still generated on its own, keeping its options, overlay and sections. The IR passes then run again on the
  functions that took the code (`ir::runPasses`, the pipeline cc45 runs, now shared).
- `ln45 --lto-report` lists the calls inlined; `CC45_NO_LTO_INLINE=1` turns it off. glamlambs: 9 calls inlined, 121
  bytes larger (cc45's `-O2` inlining trades size for fewer calls the same way); the single-file examples are
  unchanged. Test `test_lto.sh` (`lto_inline`, both conventions and mixed).

### Link-time code generation, B3 step 1: the base-page candidates from the IR; every value live across a call (#1052)

- A static-allocation function that makes calls now has every `char`, `int` and pointer temporary live across one of
  its calls as a base-page candidate, not only the pointers dereferenced: the test programs are 5,966 bytes smaller
  (366 programs, 126 smaller, none larger).
- The candidate analysis is one function (`IRCodeGen::zpCandidatesOf`); `cc45cg::zpCandidates` runs it over a module's
  IR, and ln45 chooses from it for the objects it generates again, instead of reading their `cc45.zc.*` records
  (which stay, for `--zp-plan-out`). The IR record keeps the loop rotations cc45 kept (format 2), so ln45 sees the
  same IR without the trial assemblies; an LTO build is still byte for byte the two-pass plan's (`test_lto.sh`).
- Loop depth from the CFG was not added: the choice is by size, and loop weights would trade size for speed.

### cc45: a function's base-page block shares its bytes between locals never live together (#65)

- A static-allocation function's `.zar` block (the variables it keeps across its calls) is laid out as a stack
  frame's locals are (#65): those never live together share bytes, so the block, and the base page the program
  needs, is smaller (the library's blocks 3,366 → 3,286 bytes). The variables chosen for the block, and the records
  ln45's program-wide plan reads, do not change. `-Ralloc` names the locals that share. Off with
  `-fno-sac-slot-sharing`. Test `test_zar_share_xemu.c`.

### Link-time code generation, stage B6: calls between calling conventions without thunks (#1055)

- ln45 gives the code generator every function's calling convention (`ProgramFacts::zpConv`, from each input's
  attribute records, with IR or not); a direct call in an object with IR is generated in its callee's convention.
  A ZP-convention file and a `-fno-zpcall` one call each other with no thunk (`--no-thunks` links them); an object
  without IR keeps its calls' thunks. `ln45 --lto-report` lists the calls made that way.
- Code is generated again when the machine code's link bridges a call, as well as when there are base-page blocks.
- Tests: `test_lto.sh` (`src/test-resources/lto_conv`, with and without IR on one side; a test program whose plan build
  has a thunk differs from it only there), `test_cc_interop.sh` Test 2c (Test 2, the thunks, now built `-fno-lto`).

### cc45: ca45's warnings on the generated assembly shown, at the C line; ca45: each warning once (#1067)

- The loop-rotation trial assembly (#138), which gives the output object, ran ca45 with its messages sent to
  `/dev/null`: a warning on any file with a loop was lost (#1064's `ldy #317` went unseen). The kept trial's
  messages are now shown, as the assembly stage shows them.
- Both paths put the C source position first (the `.loc` before the line), with the function and the assembly line:
  `f.c:5: warning: 8-bit operand overflow (value 300 truncated to 44) [cc45's assembly line 65, in _f]`.
- ca45 printed each warning once per generation pass (twice with `-c`): now once.
- ln45's link-time code generation printed ca45's warnings on the code it generated again, raw (`line 153:
  warning: ...`), after cc45 had shown them for the same source: they are no longer shown; an error on that code
  names the source line as cc45's do. Test: `test_lto.sh`.
- Test: `test_asm_diag.sh`.

### cc45: stack-frame fixes: trampolines, floats past frame offset 255 (#1064); a loop body folded away (#1068)

- A nested function's trampoline built in a stack frame was written to a wrong address: the static link, loaded
  from the frame (`ldax.local`, its high byte kept in `$08`), overwrote the buffer's address in `$08`. The link is
  now loaded first, kept in `$0A/$0B` (GTE nestfunc-3 with `-fno-staticalloc`).
- A float (5-byte) local past frame offset 255 was reached with `ldy #off`, its offset cut to 8 bits: it landed on
  the locals 256 bytes lower. Past 255 it goes through ca45's `lda.local` / `sta.local`, which add the high byte
  (GTE 20021120-1 with `-fno-staticalloc`; GTE now passes 551 in both conventions with it).
- cc45 crashed on a loop whose body the constant folder removes (`while (1) if (0) ;`; also a label's statement, a
  switch body, an if's then branch): the folder gives such a slot an empty block (#1068).
- Test: `test_frame_nofsac_xemu.c` (both conventions, `-fno-staticalloc`).

### Link-time code generation, stage B3: the base page chosen for the program; LTO by default (#1052)

- cc45 keeps the IR in every object from `-O1` (`-fno-lto` turns it off, `-O0` writes none; `-flto` at `-O0` warns), and
  ln45 generates the code again with the base-page blocks chosen for exactly the program it links: `--zp-plan-out`'s
  greedy pass, in memory, no cap per block, the area the only limit; rounds while the code's register pool grows. No
  plan file, no second compile; the program is byte for byte the two-pass plan's build. astrocrash's three targets
  link with no plan and no wrappers (without the plan the main program does not link at all).
- `-fzp-locals-max` / `-fno-zp-locals` have no effect with LTO (cc45 warns); an object compiled with `-fzp-plan` is
  generated again with the link's choice. The library is built with `-fno-lto` (machine code, its blocks fixed sizes).
  The one-step build passes `--no-lto` to ln45 with `-fno-lto`.
- `ln45 --lto-report=FILE` (the choice: each function's variables, what each saves, where the blocks went), `-M` marks
  regenerated objects `(lto)`, an error in the code generated at link time names its source line; `nm45 --ir` /
  `objdump45 --ir` print an object's IR record (`cc45cg::printFacts`, `cc45cg::printIrRecord`).
- A link takes about as long as compiling its files again (one more code generation of each object with IR); an
  object is about 3 times as large.
- Tests: `test_lto.sh` builds the test programs with LTO and with the two-pass plan and wants them identical;
  `LTO=0 make test-xemu` / `LTO=0 run_gte_all.sh` run the suites with `-fno-lto`.

### cc45: vector operations in stack-frame functions read a wrong address (#1063)

- In a function with a stack frame, `vec_bin` (`+ - & | ^` on GCC vectors) put the first operand's address in
  `__zp_scratch` and then loaded the second's from the frame with `ldax.local`, which keeps its high byte in
  `__zp_scratch`: the first operand was read from a wrong address (GTE 20050604-1 with `-fno-staticalloc`). The
  pointers are now set with `__zp_scratch` last. Test: `test_vec_frame_xemu.c`.

### ln45: no thunk on a ZP-mode stack-convention call to a stack-mode object (#1060)

- A ZP-convention object calling a variadic function, or one with more than 32 bytes of parameters, defined in a
  `-fno-zpcall` object got a wrong result: cc45 made the call in the stack convention, but ln45 judged the call by the
  caller object's mode and bridged it with a ZP-to-stack thunk.
- A ZP-mode object now marks its stack-convention calls `cc45.stackcall.<callee>` (as a stack-mode object marks its
  `__fastcall__` calls `cc45.zpcall.<callee>`), and ln45 takes them as stack calls. The marker is also what LTO's
  stage B6 (#1055) needs. Test: `test_cc_interop.sh` Test 2b.

### cc45: a stack frame's locals never live together share its bytes (#65)

- A function with a stack frame (recursive, an `__interrupt` handler, `-fno-staticalloc`) colours an interference
  graph of its named locals' liveness: locals never live at the same time take the same frame bytes
  (`-fframe-slot-sharing`, on from `-O1`). `char`, `int`, pointer, `long` and `float` locals whose address is never
  taken take part. Static-allocation functions already shared their blocks (#324).
- The frame is smaller (less stack, a `plz` fewer at each return per byte): in the test, two branches' locals
  20 bytes to 10, a switch's cases 16 to 10, two scopes' longs 14 to 10.
- `cc45 -Ralloc` says which locals share a local's bytes, as for static allocation.

### Link-time code generation, stage B2: the IR in the object (#1051)

- `cc45 -flto` keeps the module's IR in the object (a new option record, `OPT_IR`), and ln45 generates the object's
  code again from it, with the back end cc45 uses, and assembles it as `ca45 -c` does (ca45's object path is now a
  function both call, `Ca45Object.cpp`). Objects without the record link as before; `ln45 --no-lto` ignores it.
- The program is the same, byte for byte (the xemu tests' 726 programs and GCC's 1,140, both conventions): this
  stage proves the record holds everything. The whole-program choices come next (#1052: the base page chosen for
  exactly the program linked, then LTO on by default except at `-O0`).
- A record is used only by the toolchain build that wrote it (a hash of the sources, `obj/buildid.h`); another
  build's object is linked as compiled, with a warning. An object with the record is about 3 times as large.
- `src/test/test_lto.sh` (`make test`): a third of the test programs both ways (`--all`: every one), mixed links,
  another build's record, a damaged one; `LTO=1 make test-xemu` runs the runtime tests with `-flto`.
- The old summary record it replaces is gone: `O45IRSerializer` / `O45IRMetadata` (never written: its use in
  `O45Writer` was commented out), the IPO hints option `$50` (never written; a `$50` option is now skipped as
  unknown) and the code that only read them (`IRCodeGen`'s per-function IR tracking, `O45Linker`'s
  `analyzeIRMetadata` / `analyzeIPOHints` / `applyIPOHints` / `analyzeSpecializations` / `analyzeCallRouting`).
  Nothing a tool writes changes.

### ln45: a base-page plan that does not fit the link is named (#1026)

- A two-pass base-page plan (`--zp-plan-out`, `cc45 -fzp-plan`) fits the link it was made from. Used for another
  program (astrocrash's m65keys and m65bench builds with the main program's plan), its blocks can be wrapped there,
  silently until now. cc45 records the plan an object was compiled with and the functions it planned; ln45 warns,
  naming the planned functions it had to wrap, and when objects were compiled with different plans.
- The design of link-time code generation, which replaces the plan: `doc/architecture/link-time-codegen.md`.
- Its first stage: the code generator takes all its settings in one struct (`include/CodegenOptions.hpp`), reads no
  environment, and is a library, `libcc45cg.a` (`include/cc45cg.hpp`: `cc45cg::generate`), which cc45 and basic45 link
  and ln45 will. The code is the same, byte for byte.

### ca45: the optimizer's time (#946)

- A 14,000-line file cc45 writes (`basic_gfx.c`) assembles in 0.7 s instead of 16 s, and `make lib` takes 7 s instead
  of 51 s; every object is the same, byte for byte (the library's 558 objects, the xemu tests' 726 programs).
  - Pass 2 went on to its limit of 100 iterations on many files, the optimizer asking for one more sweep for the
    registers at a backward branch it could never take (no reset point before the branch, or the loop's label
    itself the reset point). It asks now only for one the next sweep takes.
  - A name defined twice (`E_DX = 8` ... `E_DX = 4`, `basic_gfxa.s45`) looked changed in every iteration: each
    definition is now compared with its own value the iteration before.
  - Two searches of the whole file per local label (whether anything names it) are now one pass over the file.
  - `MachineState::invalidateAllMem` resets only the entries that are not already unknown.
- A file that still does not settle in 100 iterations gets a warning (*pass 2 did not settle*); ca45's command line
  printed nothing before.
- cc45 `--save-temps` (also GCC's `-save-temps`) keeps the loop-rotation trials' assemblies too,
  `temp_<pid>.trial<N>.s45`.

### examples: sshterm's password with a capital letter (#914)

- sshterm turned the typed user and password into ASCII, but `<ssh.h>` sends cc45's (PETSCII) strings' letters as
  ASCII itself: a capital was converted twice (`Secret1` arrived as `secret1`) and the login refused. They are now
  kept as typed. Found checking #914's known-hosts steps on a MEGA65 (a new host kept, a known one let through, a
  changed key refused: all as intended).

### ssh: a known-hosts file; ln45 --far-object (#914)

- `<ssh.h>`: `ssh_known_host` / `ssh_known_host_add`, OpenSSH's `known_hosts` lines in a sequential file on a
  drive: a host's key checked (known, new, changed) and kept. Assembly, about 1.4 KB, linked only when used.
- `examples/c/sshterm` checks the server's key against `KNOWN_HOSTS` on drive 8: a new host's key is kept after
  `y`, a changed one refused. The program now comes with an overlay file, `SSHTERM.OV1`, on its disk.
- ln45 `--far-object=NAME[,NAME...]` puts an object's code (a member or file name, or a symbol it defines) in the
  automatic mapped overlays, as `__far` functions are; sshterm keeps the known-hosts file, the key file reader and
  Ed25519 signing there.

### cc45: `__striped` arrays (#767)

- `T __striped a[N]` (at most 256 elements, static storage) keeps the array as one byte plane per byte of the
  element: `a[i].hp` is `ldx i` and one `lda` / `sta abs,x` per byte, with no multiply and no pointer. Members,
  member arrays at constant indexes, whole elements, compound assignments, `++` / `--` and constant initializers all
  work; `sizeof` is unchanged. The keyword had no effect before.
- **Upgrading:** an element of a striped array has no address, so code that used `__striped` while it did nothing,
  and takes `&a[i]` or uses the array as a pointer (`memset(a, ...)`), is now an error. So are local (not `static`)
  arrays, more than one dimension and over 256 elements. Remove the keyword there.
- New IR ops `striped_load` / `striped_store`. Test `test_striped_xemu.c` (both conventions).

### ln45: resident code under the mapped overlays' window (#944)

- Mapped overlays (`--overlay-map`, and every `__far` function) needed the whole resident program below their window
  (`$6000` or `$4000`), so a program over about 16 KB could not have a `__far` function. A program that would reach
  the window now keeps there resident code that never runs while an overlay is mapped, and goes on after it; its
  data, BSS and base page go above `$8000`. ln45 decides from the relocations, per function (a section) or per
  file: no overlay code, overlay runtime or `__interrupt` handler reaches that code, and its address is never
  taken. The map's `UNDER` line shows what is there.
- `__ovl_ret` maps the window back to bank 0 on a return to resident code in such a program (`ovl_map.s45`'s
  `__ovl_munmap`), so a far call made from code under the window returns into it. Other programs leave the
  overlay mapped, as before.
- Test `src/test-resources/under/` (`test_xemu.sh`, both conventions).
- Fixed: a program that fits below the window got this layout anyway, its data and BSS above `$8000` (onto a
  `#pragma section` there: *"section HI ($8000-$BE15) overlaps the program"*), because ln45's estimate of the
  program's end counted a stub for every overlay function and BSS before the SAC overlay. ln45 now links the program
  as usual first and lays it out around the window only when that does not fit. Test `under/fits.c`.

### cc45: subscript of a value neither array nor pointer is an error (#1033)

- `x[i]` where neither operand is an array or a pointer (`int k; k[1]`, or a local hiding a global array of the
  same name) compiled to a read of garbage. It is now an error, as in C11 6.5.2.1 and GCC:
  `subscripted value is neither array nor pointer`, naming the global when a local hides one.

### cc45: `&&` / `||` used as a value copy a last operand that is a `_Bool` (#932)

- A `_Bool` variable, element or member, or the result of a function (or function pointer) returning `_Bool`, as
  the last operand is copied into the result on the path that reaches it, instead of branched on to set 1 or 0:
  `return x && flag;` 2 bytes smaller, `return x && is_set(y);` 6. A comparison or `!` there is still branched on.
- An assembly function declared to return `_Bool` must return 0 or 1.
- Test `test_andor_bool_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

### cc45: range-based `for` over arrays (#809)

- `for (T v : a)` runs over the elements of an array whose size is known (a global, local, member or row): `v` each
  element by value, or, with `T` a pointer to the element's type, a pointer to each one (`for (u8 *p : buf) *p = 0;`).
  It is an index loop over `sizeof a / sizeof a[0]` elements (a byte index up to 255), as large as that loop written
  out. A pointer or an array parameter is an error.
- `sizeof (x)[0]` (and `sizeof (p)->m`) is `sizeof ((x)[0])` as in C; it was a syntax error.
- Test `test_range_for_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

### cc45: struct constructors (#814)

- A method named after its struct, with no result type, is the struct's constructor, `<Struct>__ctor(this, ...)`. It
  runs for a local declared with arguments (`struct Point p(3, 4);`, through a typedef too) and for `Point(args)` used
  as a value (a temporary: an initializer, argument, return value, `Point(2, 3).sum()`), after the object's `__vt`
  and default member values are set. `: Base(args), member(value)` calls the parent's constructor and assigns members
  first. Default arguments work. A global or `static` object constructed with arguments, a second constructor and a
  `virtual` one are errors; there are no destructors.
- Test `test_ctor_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

### cc45: namespaces (#813)

- `namespace snd { ... }` at file scope (reopened, nested, `namespace a::b`): its functions and variables are the
  symbols `snd__name`, named `snd::name` (`a::b::f()`, `::x` the file's) and found by their plain names inside it,
  the enclosing namespaces and then the file. Types and enum constants stay the file's; `using namespace` and an
  unnamed namespace are errors.
- Test `test_namespace_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

### cc45: character encodings as types (#778)

- `__petscii`, `__screen` and `__ascii` qualify a character type (variables, members, parameters, results, typedefs,
  casts); `p"…"`, `s"…"`, `a"…"` / `@"…"` and the prefixed character constants have those types. Converting one
  encoding to another (an initializer, assignment, argument, return, or comparing two pointers) is an error; a cast
  converts, and plain `char` mixes with all. `<stdio.h>`'s `puts`, `printf`, `fopen` and `cbm_open` take `__petscii`
  text, so `puts(s"HELLO")` is an error. No change to the code.
- Test `test_encoding_types_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

### cc45: packed BCD integers, `__bcd(D)` (#771)

- `__bcd(D)`, D = 2, 4 or 8 digits (1, 2, 4 bytes, the low digits first; `bcd8_t`, `bcd16_t`, `bcd32_t` in `<bcd.h>`,
  included automatically). Constants are encoded when compiled; a run-time integer converts by `__bin2bcd16/32`, a
  BCD value to an integer only by a cast (`__bcd2bin16/32`). `+ - += -= ++ --` add in decimal mode inside
  `php; sei; sed; … plp` (a MEGA65 does not clear D on an interrupt), wrapping at 10^D; comparisons are the bytes';
  other operators are errors. `bcd_str`, `bcd_digit`.
- Test `test_bcd_xemu.c` (`test_xemu.sh`, both conventions), `test_compiler.sh`.

## [v1.8.0] - 2026-12-06

The release after v1.7.0. Its main changes:

- **Recursion without a stack frame (#1013):** a function that only calls itself keeps static allocation. It
  saves what it still needs around each self-call. Addresses of its locals, arrays and structs given to the
  self-call get a static copy for the call. A float result is fine too.
- **Floats:** constant expressions folded (#1002); multiplying or dividing by a power of two adjusts the exponent
  (#1011); copies with a base-page side made calls where smaller (#1003, `-ffloat-copy-call`, #1008); floats
  through far pointers by a loop (#1010).
- **Far and near pointers** reach any type, and `__bank(n)` variables can be of any type (#988). Fixes for 1-byte
  structs (#991), pointers to pointers through a typedef (#990), `&` of a non-lvalue (#986) and a local named like
  an earlier global array (#992).
- **`<mega65.h>`'s `MEGA65_RAM_C000`:** `$C000`-`$CFFF` as the program's RAM (#1020).
- **SSH and crypto:** Ed25519 key pairs and signing, OpenSSH key files, public-key login; sshterm logs in with a
  key; the sshkeys, chat and fortune examples; a networking tutorial (#938, #939, #940, #1019, #890).
- **`examples/`** is a repository of its own, used as a git submodule (#934).

### `examples/` is a repository of its own, used as a git submodule (#934)

- The examples moved, with their history, to [m65compiler-examples](https://github.com/CTalkobt/m65compiler-examples),
  used here as the git submodule `examples/`, pinned to the commit this tree builds and tests. `git clone
  --recurse-submodules` fetches it; in an existing clone, `git submodule update --init` once after the pull.
- Each example's Makefile includes `examples/tools.mk`: this tree's `bin/` and `lib/`, or an installed toolchain on
  `PATH` (the examples' repository built on its own); the programs built in the tree are byte for byte the same.
- Without the submodule the compiler builds and tests as before; the steps that use the examples skip, saying so.

### Examples: sshkeys, sshkeygen and sshcopyid (#940)

- `examples/c/sshkeys`: `sshkeygen` makes an Ed25519 key pair in OpenSSH's files on drive 8 (or shows a key file's
  public line) with OpenSSH's fingerprint; `sshcopyid` logs in with a password and adds a public key's line to the
  server's `~/.ssh/authorized_keys`, as `ssh-copy-id` does.
- `make test` runs sshkeygen's demo in xemu and checks its files with `ssh-keygen -y`; `demo.sh` checks sshcopyid on a
  MEGA65 against sshterm's container (password login, the copy, a key login).

### sshterm logs in with a key (#939)

- `examples/c/sshterm` asks for a private key's file on drive 8 (an Ed25519 key without a passphrase, as
  `ssh-keygen` or `examples/c/sshkeys` write it) and logs in with it, the password asked only without a key or when
  the server refuses it. The 4 KB at `$C000` (`MEGA65_RAM_C000`, #1020) and calls in place of copies of its small
  functions (`max_inline_ir_size(0)`) make the room. The demo logs in with a test key (about 3 s on a MEGA65).

### A function that calls itself keeps static allocation when it gives its self-call the addresses of its locals (#1013, step 2)

- `void hpos(u8 i, s32 *x, s32 *y, s32 *z) { s32 rx, ry, rz; ... hpos(p, &rx, &ry, &rz); *x = rx + ... }` kept a
  stack frame (an address of its own locals taken). A local whose address the function only gives to its self-call
  and reads and writes through now gets a second static buffer (`<f>__srt_<id>`): the local is copied into it before
  the call and back after, the call given the buffer. Every buffer is saved around every self-call too (a pointer
  parameter of an outer call may point into one). Not with another pointer given to the self-call. Such a function's
  most used variables can be in its base-page block, as other SAC functions'. A function returning a float that calls
  itself (`fdepth`) keeps static allocation too, and so do local arrays and structs given to the self-call and
  indexed after it (astrocrash's `sim_state`: `st(oprim[i], pp, vp)`, then `pp[k]`); an array also given to another
  function, stored, or given as `&a[1]` keeps the frame. `hpos` (astrocrash's shape): 1,300 bytes of code with a frame, 702.
  Test: `test_selfrec_xemu.c` checks 11 and 12 (depths 0-3, both conventions), `test_compiler.sh`.

### `<mega65.h>`: `MEGA65_RAM_C000`, `$C000`-`$CFFF` as the program's RAM (#1020)

- `MEGA65_RAM_C000;` at file scope gives a C program the 4 KB at `$C000`-`$CFFF`, which read as ROM in C65 mode:
  crt0 maps the ROM out at the start and in again at exit (`stdlib_asm/ram_c000.s45`), ln45 lets the program reach
  `$CFFF` and moves the default stack top to `$CFFF`, and the KERNAL calls through `__rom_call` (file I/O,
  `cbm_k_*`, `__jsr` to the ROM) map the ROM in for the routine only (`__romc_gate`). `cbm_read` / `cbm_write`'s
  loops call the KERNAL through the gate, so buffers may be up there too.
- Not while it is out: the RESTORE key, the bell, `BRK` into the monitor, `__basic_call`.
- Test `test_ram_c000_xemu.c` (both conventions and the 8-bit stack).

### `<ssh.h>`: logging in with a key, `ssh_auth_publickey` (#939)
- `ssh_auth_publickey(&c, user, &key)` logs in with an Ed25519 `ssh_key_t` (RFC 4252 7, RFC 8709): the request is
  signed (`ed25519_sign`, #938) and sent at once; 0, or -1 `EACCES` when the server refuses the key (another key or
  the password may follow on the same connection). `stdlib_asm/ssh_pubkey.s45`, linked only when used, so that a
  program logging in with a password does not link the signing. ssh_core's password request is now built from the
  shared `___ss_auth_start` / `___ss_auth_finish`.
- `test_ssh_xemu.c -DPUBKEY` (zp, stack, `SSH_LOW_RAM`): a key refused, a second taken, every byte the client sends
  checked (`gen_ssh_test.py pubkey`).
- On a MEGA65 against OpenSSH (`src/test/hw/sshkey_hw.c`, `examples/c/sshterm`'s container, whose
  `authorized_keys` now has a test key): an unknown key refused, the known one logged in in about 5.7 s.

### `<ssh.h>`: the private key reader in assembly (#1019)
- `ssh_key_parse` and `ssh_key_load` decode and check the key file's text as it comes
  (`stdlib_asm/ssh_keyrd.s45`, about 950 bytes, in place of 4.6 KB of C): the fixed bytes of an unencrypted
  Ed25519 `openssh-key-v1` compared as they are decoded, the key and seed kept, the comment converted into the
  caller's buffer. `ssh_key_load` reads the file 64 bytes at a time (no 640-byte buffer, no size limit:
  `EMSGSIZE` is gone) and is a member of its own, apart from the writing (`ssh_key_save` …), so a program that only
  reads a key links about 2 KB less. The same errors as before (`EINVAL`, `EOPNOTSUPP`).
- `test_ssh_key_xemu.c`: a comment cut to its buffer, a text cut short, CR LF line ends.

### Fixed: a function that calls itself in static allocation could save the wrong bytes (#1013)

- The self-call saves of #1013 step 1 address the function's static block by offset (`<f>__ar+n,x`). The slot
  sharing pass (#324, `SacSlotShare`), run later over the assembly, does not see those references and could give
  slots of such a function one storage, moving the others: the saves then pushed and pulled the wrong bytes, and a
  value kept across the self-call came back wrong (a function with temporaries in static slots before the call).
  A function marked `cc45.selfrec.<f>` is now left as it is by that pass (a few bytes of RAM more, the same code).
  Test: `test_selfrec_xemu.c` check 10, `test_compiler.sh`.

### Examples: chat (UDP) and fortune (a TCP server) (#890)

- `examples/c/chat`: UDP messages between the MEGA65 and a PC (`nc -u`), the keyboard and the socket served in one
  loop by `net_select`; `RUN "CHAT" : REM host [, port]`.
- `examples/c/fortune`: a TCP server on port 23 for `telnet`: a fortune, then an echo until `quit`; `listen` /
  `accept`, three connections at once, a fourth told "Busy", telnet's options refused.
- Each has a `-DDEMO` build and `demo.sh` (`make demo`) that checks it on a MEGA65 from the PC (etherload); both
  passed there. `make test` builds them and runs each to its usage / banner in xemu.

### `<ssh.h>` / `<crypto.h>`: Ed25519 key pairs, signing and OpenSSH key files (#938)

- `ed25519_public(pub, seed)` and `ed25519_sign(sig, msg, len, seed, pub)` (RFC 8032 5.1.5, 5.1.6):
  `lib/stdlib_asm/ed25519_sign.s45`, 650 bytes on `ed25519.s45`'s point formulas and field, constant time (the
  scalar multiplication adds B or the neutral point by a mask; `ed25519.s45`'s reduction mod L is now masked
  too), the work areas cleared afterwards; about 2.7 s each in xemu.
- `ssh_key_t`, `ssh_key_generate`, `ssh_key_public_line` (`ssh-ed25519 AAAA... comment`), `ssh_key_format` /
  `ssh_key_parse` (OpenSSH's `openssh-key-v1` private key file, unencrypted; a passphrase-protected key is
  `EOPNOTSUPP`, #941), and on a drive `ssh_key_save`, `ssh_key_save_public`, `ssh_key_load`
  (`lib/stdlib/ssh_key.c`, `ssh_keyfile.c`).
- Tests: `test_ed25519_sign_xemu.c` (RFC 8032's vectors), `test_ssh_key_xemu.c` (a key from `ssh-keygen` loaded,
  a key saved; the PC's `ssh-keygen -y` reads the file the MEGA65 wrote), both conventions.

### A function that calls itself keeps static allocation (#1013, step 1)

- A function whose only cycle is a direct call of itself, taking no address of its own parameters or locals
  (no arrays, `&x`, its own float result kept through an address; calls of other functions returning floats, such as
  `sqrt` or `fabs`, are fine; step 2 below allows addresses of locals, arrays and structs given to the self-call,
  and a float result), with no call through a pointer, inline asm
  or nested functions, now uses static allocation instead of a stack frame (with the warning "recursive function
  uses a stack frame"). Before each self-call it pushes the bytes of its static block still needed after the call
  (a loop for each run of three or more), and pulls them back after storing the result. In the stack convention a
  self-call whose argument reads another parameter (`f(b, a)`) pushes its arguments instead. The function exports
  `cc45.selfrec.<f>` and ln45 accepts its self-call; other cycles are still errors. `CC45_NO_SELFREC_SAC=1` turns
  it off.
- A function that calls itself is no longer inlined into its own body (one copy more around the same call) or into
  its callers.
- astrocrash's shapes (-O2): `vmax_x` 1,055 → 332 bytes (305 without the self-call), `rrange` 1,643 → 509 (447).
  Test: `test_selfrec_xemu.c` (both conventions: results at depths 0–3 and 40 against loops, swapped parameters, a
  float kept across, a call of another function between, a loop around the self-call, calls of functions returning
  floats before and after the self-call).

### Optimization: a float read or written through a far pointer by a loop (#1010)

- A float element of a `__bank` array (or through a `T __far *`) was five unrolled `ldz #n / lda [bp],z / sta`
  (35 bytes) into a base-page temporary, then copied into `__float_a` (11 bytes) for the next float operation.
  When the value's place has an address it is now a loop (`ldx #4 / ldz #n+4 / lda [bp],z / sta place,x / dez /
  dex / bpl`, 12-13 bytes), and a value read once by the next float operation goes straight into `__float_a` /
  `__float_b` (the next element's address computed between: integer code, which writes neither), or into the
  variable the next instruction stores it to. A function with a stack frame keeps the unrolled bytes. The index
  multiply stays the `__mul16y32` call (7 bytes, the smallest form). The issue's `fa_[i] * fb_[i]`: 41 bytes
  smaller. Tests: `test_far_float_xemu.c` (both conventions), `test_compiler.sh`.

### Optimization: a float times / divided by a power of two adjusts the exponent (#1011)

- `x / (real)8388608.0` called the ROM's divide (the slowest float operation), `x * (real)0.5` its multiply, with
  the constant copied into `__float_b`. A constant power of two 2^k (|k| <= 127) on either side of `*` or on the
  right of `/` is now `lda #k` / `jsr __f32scale` (`lib/stdlib_asm/f32scale.s45`): the exponent adjusted, a few
  cycles. Exact: zero stays zero, underflow 0, overflow the largest float with its sign, as before. The ROM's
  divide gave the same bytes; its multiply could be a unit high in the last byte (`3.14159 * 0.5`), which the
  exact result corrects. astrocrash: 52 of its 104 float divides. Tests: `test_f32scale_xemu.c` (both
  conventions), `test_compiler.sh`.

### Optimization: `stq X / clc / ldq X` loses the reload (#1012)

- ca45's `RedundantLoad` left `ldq X` right after `stq X` (only `clc` between, as cc45's 32-bit address sums
  have it), though Q holds what was stored: 4 bytes and 5-6 cycles each (astrocrash: 211 of them). The `ldq` goes
  when only flag instructions are between and the next instruction sets N/Z without reading them; not for an I/O
  register (`$D000`-`$DFFF`) or across a label. Test: `test_compiler.sh`.

### Added: `-ffloat-copy-call=auto|always|never` (#1008)

- `float-copy-call` decides per file, as if the file paid for the helpers alone: a file with few float copies keeps
  its loops though the program links the helpers for its other files. `-ffloat-copy-call=always` makes every such
  copy a call whatever the count (astrocrash's `secular_s.c`: 15,046 → 14,289 bytes); `=never` is
  `-fno-float-copy-call`; `=auto`, as `-ffloat-copy-call`, the rule by the count (the default from `-O1` to `-Os`).
  Tests: `test_compiler.sh`; `test_f32cpz_xemu.c` and `test_float_copy_xemu.c` built with `=always` too.

### Optimization: float constant expressions folded (#1002)

- A float constant expression was computed at run time: `s * (real)(1.0 / 4096.0)` called `__float_div` then
  `__float_mul`, `(real)(1.0 / 16)` `__float_utof` too (astrocrash: 23 of them). The AST folder now folds
  `+ - * /` and the comparisons of two constants one of which is a float (an integer one converted), a cast of a
  float constant to a float or an integer type (truncated) and a negated float constant, as it did integer ones:
  each is one constant (`__fk`). Computed as a double, then the 5-byte float. Tests: `test_float_fold_xemu.c`
  (both conventions), `test_compiler.sh`.

### Optimization: float copies with a base-page side as calls (#1003)

- `float-copy-call` (#485) made calls only of float copies between places outside the base page; one with a side in
  the base page (a register-pool temporary, a function's base-page block), most of them in float code, stayed an
  11-byte loop (astrocrash: 1,359 of them, 6.4% of its code). A file whose such copies save more than the helpers'
  125 bytes now calls `lib/stdlib_asm/f32cpz.s45`: `__f32ldaz` / `__f32ldbz` / `__f32staz` / `__f32stbz` (to and
  from `__float_a` / `__float_b`), `__f32cpzz`, `__f32cpwz`, `__f32cpzw`, the base-page address one byte after the
  `jsr` (4 to 6 bytes; about 150 cycles a copy more). astrocrash's overlay code is 6.8 KB smaller (195,119 →
  188,330 bytes). `CC45_NO_F32CPZ=1` keeps the loops.
- ca45: `.bpbyte addr[, n]`, a base-page address as a byte of data, relocated into a function's base-page block
  and counted in `cc45.bptop` as an operand reaching `n` bytes is.
- Tests: `test_f32cpz_xemu.c` (both conventions, and with the calls off; each helper also called by hand),
  `test_compiler.sh` (`.bpbyte`).

### Changed: an unknown `-O` level is warned about (#1004)

- cc45 (and cl45) compiled at `-O0` without a word for an `-O` it did not know: `-Ospace` (meant as `-Os`) made a
  program 31% larger. It still means `-O0`, now with a warning naming the level used and, for another compiler's
  spelling, the one meant: `cc45: warning: unknown optimization level '-Ospace' (using -O0; did you mean -Os?)`
  (`-Ospace`, `-Osmall`, `-Oz` → `-Os`; `-Ofast` → `-Ospeed`; `-Og` → `-O1`). `-O` alone (`-O0` here, `-O1` in gcc
  and clang) and extra characters after the digit (`-O2x`, `-O10`) are warned about too. basic45 ignored any other
  `-O` silently: now with a warning. Test: `test_compiler.sh`.

### Tests: `make bench-optimizer` checks its results in xemu; `make bench-stdlib` (#982)

- `make bench-optimizer` checked `bench_optimizer.c`'s results with mmemu (skipped without it), the last use of
  mmemu in the build. It now runs the `-O2` and `-O0` programs in xemu and checks their 16 result bytes at `$C0C0`,
  their exit status and that they ran, and exits 1 when one fails; the sizes are the programs' (the library
  linked).
- `bench_stdlib_critical.c` timed with `$D711` (the audio DMA's enable register, not a timer) and was in no target.
  Its benchmarks are now timed with `<time.h>`'s `clock_us()`, each with its results checked (its `qsort`
  comparator subtracted unsigned ints), and `make bench-stdlib` (`src/test/bench_stdlib.sh`) runs it in xemu and
  prints the time per call; stdlib_optimizations.md has the numbers.

### Fixed: `hw_get_cycles()` counts: BASIC 65's TI counter (#983)

- `<hw_peripherals.h>`'s `hw_get_cycles()` read `$D7E4`-`$D7E7`, which is the math unit's iteration counter
  (`MATH:ITERCNT`), not a cycle counter: it moved only while the math unit worked (on a MEGA65 it could read the
  same across a 100 ms sleep), and xemu gave `$FFFFFFFF`. The MEGA65 has no 32-bit CPU cycle counter; it now
  returns the ticks of the counter BASIC 65's `TI` reads, CIA 2's timers A and B chained (phi2, about 0.98 MHz),
  started by the ROM at reset, read as the ROM does (`stdlib_asm/hw_cycles.s45`; timers that do not run are
  started). Test: `test_hw_peripherals_xemu.c` [3] (the ticks against the frames across `hw_sleep(100)`, 2000
  reads that never go back, stopped timers started again).

### Library: `lib/src/` removed; the float runtime is `stdlib_asm/float_rom.s45` (#981)

- `lib/src/` held 14 files of which the library built one, `float_rom.s45`. It is now
  `lib/stdlib_asm/float_rom.s45` (the same object, laid out as af45 does, lint-clean). The 13 others (the
  `idiom_*.s45` routines, `float_rom_indirect.s45`, `intwide_rt.s45`, old copies of `dma_controller.c`,
  `far_malloc.c`, `far_ops.c`, `stdlib_overloads.c`, and `joystick.c`, `test_joystick.c`, `sprites.c`) and
  `lib/stdlib/malloc_opt_hints.md` are removed, and `test_phase108_validation.s` (a stray compiler output at the top of
  the tree, calling `__idiom_sum16`) with its source `src/test-resources/test_phase108_validation.c`, which no test ran. `doc/archive/lib-src-removed.md` lists them and how to read them
  from git history.

### Fixed: al45: `mega65-flag-stale` on an arithmetic result's flags after a `stq` (#984)

- A branch on the N / Z of an arithmetic result (`sbcq`, `adcq`, `adc`, `sbc`, `and`, the shifts, `inc`, `inq`,
  `negq`, ...) that a `stq` sets again from A (the low byte) is now reported: `sbcq k_t` / `stq k_d` / `bpl` (the
  #865 pattern, found again in a program's `kepler.s45`). Another instruction that sets N / Z there (an `lda`) is
  the writer's own choice and is not reported; `php` / `plp` keeps the flags.
- The simulated `neg.16`, `neg.32`, `not.16`, `not.32` (registers) are no longer taken as reading every flag, which
  hid a stale comparison before one (`cmpq` / `stq` / `bpl` / `neg.32`).
- `opcodes.md`: xemu now sets N / Z after `stq` as a MEGA65 does.

### Fixed: `&` of a value that is not an lvalue is an error (#986)

- `&g(1)`, `&gi()`, `&(a + b)`, `&(a = 3)`, `&a++`, `&-a`, `&(T)x`, `&(c ? a : b)` compiled without a word to a
  pointer that was not an address (a float call's result converted to an integer, the sum of two addresses, `a`
  incremented as an address). They are now the error `lvalue required as unary '&' operand`, as C11 6.5.3.2 wants
  (gcc and clang say the same). A compound literal is an lvalue: `&(float){ g(1) }` is the way to a temporary's
  address. Test: `test_compiler.sh`.

### Fixed: a parameter or local named as an earlier global array was indexed with the array's type (#992)

- With `static signed int p[4];` above `void f(unsigned char *p) { p[1] = x; }`, `p[1]` took the global's element
  type and dimensions: a 16-bit store at `p + 2`. The global's dimensions and pointee type are now looked up only
  when no local or parameter has the name. Test `test_shadow_array_xemu.c`.

### Fixed: pointers to pointers through a typedef, and far pointers to pointers (#990)

- `typedef char *cp; cp *x;` was compiled as a `char *x` (the typedef's pointer level dropped when the declarator
  had a `*` of its own): `x[i]` read one byte at a 1-byte stride, `sizeof(*x)` was 1. A far or near pointer to
  pointers can now be declared, `char * __far *pp` (`__far` after a `*`, not accepted there before) or
  `cp __far *pp`: `pp[i]` is a 2-byte pointer, `pp[i][k]` indexes it, `pp[i] += n` / `++` move it. Test
  `test_far_ptrptr_xemu.c`.

### Fixed: a 1-byte struct or union was stored as 2 bytes (#991)

- `*p = s`, `s = *p` and the other moves of a 1-byte struct or union (`struct { char a; }`) read and wrote 16 bits,
  overwriting the byte after the object. It is now held and moved as one byte. Test `test_struct1_xemu.c`.

### Added: any type through a far or near pointer, and in `__bank(n)` variables (#988)

- Floats (`float` / `double`), whole structs and unions (`s = *p`, `*p = s`, `p[1] = p[0]`, passed by value,
  returned; `long long`), and bit-fields are now read and written through `T __far *p` / `T __near *p` and in
  `__bank(n)` objects, with `=`, `op=`, `++`/`--`, as integers already were; before, each was an error ("only
  integers and pointers can be read through a far pointer", "a struct or union through a far pointer is not
  copied", "a bit-field through a far pointer is not supported"). A float is its 5 bytes moved with `[bp],z`; a
  struct up to 8 bytes is moved by loads and stores, a larger one by a DMA job (`__dma_copy_far`); `op=` / `++` of
  a pointer, a bit-field or a struct reached that way work on a hidden copy written back. Test
  `test_far_any_xemu.c`.

### Added: a networking tutorial, `doc/guide/networking.md`

- `<net.h>` from the start: the network up by DHCP, a TCP echo server for one client, then one for several clients
  and UDP with `net_select` (the keyboard stops it), a client (DNS, `connect`, ASCII and PETSCII text), the memory
  the stack takes (`NET_SOCKETS`, the frame buffers, `net_irq`) and the network examples (ping, traceroute,
  chat, fortune, ntptime, wget, weather, https_get, sshterm, sshkeys). Its programs are built by `make test` (`test_guides.py`).

### Fixed: `bind` refused a TCP and a UDP socket on the same port

- `<net.h>`'s `bind` failed with `EADDRINUSE` when a socket of the other type held the port (a TCP listener and a
  UDP socket both on port 7); TCP's ports and UDP's are now apart, as in POSIX (`stdlib_asm/net_sock.s45`). A port
  `bind` or `connect` chooses (49152 up) is still one neither type uses. `test_tcp_listen_xemu.c` checks it.

## [v1.7.0] - 2026-12-05

The release after v1.5.0. It includes the changes of 1.5.1, an internal version that was never released (its
section is below, under v1.7.0's heading).

### Changed: the check for a run-time divisor of 1 in 32-bit division is off by default; `-fdiv1-fix` (#795)

- The MEGA65's hardware divider gives one less than the quotient for a divisor of 1 and a dividend over
  `$88000000`, in every core to date (mega65-core #987) and in xemu. Since 1.5.1, every 32-bit `/` and `%` with a
  divisor known only at run time checked for 1 (+31 bytes in a typical program's `__divu32` / `__modu32`, more where
  ca45 expands them inline). That check is now opt-in: `cc45 -fdiv1-fix` (ca45 `.div1_fix`; the library's new
  `__divs32_fix`, `__divu32_fix`, `__mods32_fix`, `__modu32_fix` in `stdlib_asm/div32_fix.s45`). A constant divisor
  of 1 stays exact (cc45 reads the dividend). Without the switch, a divisor of 1 at run time with a dividend over
  `$88000000` gives the divider's result: a known issue, in cc45.md's Known Limitations and the troubleshooting guide.
- Tests: `test_div1_default_xemu.c` (the default: constant 1 exact, run-time 1 below `$88000000` exact);
  `test_divmod_sweep_xemu.c` built with `-fdiv1-fix`.

### Library: `scanf`: `%[`, `%c`, `%n` and the integer prefixes linked only when used (351 bytes less)

- **Split out of the `scanf` engine:** `%[set]` (`stdlib_asm/scanf_set.s45`, with its 32-byte set), `%c` (`scanf_c.s45`), `%n` (`scanf_n.s45`), and the prefixes of `%i %o %x %X %p` (`0x`, `$`, a leading 0: `scanf_prefix.s45`). Each is now a hook with a weak stub in `scanf_core.s45`, whose helpers became global procs (`___sc_*`).
- **cc45:** scans the `scanf` family's literal format strings, as it does `printf`'s, and links each hook a format uses. A format that isn't a literal, or a `scanf` function used as a value, links them all.
- **Size:** `sscanf(s, "%d %s", ...)` is 351 bytes smaller (2344 → 1993 bytes), plus 33 bytes less BSS.

### Fixed: `--help` text out of date in six tools (#978)

- deploy45: `.g71` among the u64's disk images. disk45: `-v` is the version only as the only argument.
- tune45: the `trace` command and `--frames`, `--seek`, `--check`/`--count`, `--ask`, `--all`, import's `--voices`.
- asmCvt45: `--metrics`, `--parallel`, `--threads`, `--clear-cache`, `--init-config`, `--show-config`, `-h`/`-?`/`-V`.
- al45: `-?`/`-h`/`--help`, `-V`/`--version`. ca45: "Environment variables" without the stale "(Phase 4.3)".
- The manuals already described them (checked in the doc audit, #976).

### Fixed: cc45/cp45 search the `-I` directories before the library's headers (#977)

- The order was `CC45_INCLUDE`, the library's headers, then `-I`, so a program could not stand its own header for a
  library one. It is now GCC's: the including file's directory, `-I` (in order), `CC45_INCLUDE` (as `CPATH`), the
  library's headers. `test_compiler.sh` checks it; cc45.md, cp45.md and stdlib.md describe it.

### Tests: `test_audio_xemu.c` masks the audio DMA's read-only `sample_valid` bit (#971)

- Bit 2 of a channel's control register (`$D720` + 16 × ch) is `audio_dma_sample_valid` (mega65-core
  `gs4510.vhdl`): set once the channel's DMA has fetched a sample, kept through stop, re-enable and reset, 0 only
  from power-on; not in the MEGA65 Book's table; 0 in xemu. Check [6] compared the whole register, so on a MEGA65 it
  failed once any sample had played since power-on. It now masks the bit; `<audio_digi.h>` and stdlib.md describe
  it; `src/test/hw/digi_hw.c` shows the registers raw.

### Fixed: ca45: jump threading dropped a label only a `bbs` / `bbr` named (#972)

- The JmpBra pass's last step drops an RTS after an unconditional jump, with its labels, when nothing names them. It
  looked for the labels in operands and directive arguments, not in a `bbs` / `bbr`'s target (kept apart, in
  `bitBranchTarget`): the label and the RTS went, and the `bbs` branched past its function's end, into the next
  one's data. `test_tgi_bitplane_xemu.c` (stack convention) has such a far `bbs7` since #958, so on a MEGA65 it hung
  at that branch (in xemu the bytes there happened to do no harm).
- `test_assembler.sh`: every label a `bbs` / `bbr` in that test names is kept.

### Tests: the runtime tests on a real MEGA65 (`src/test/hw/run_xemu_hw.sh`, #782)

- (crt0's `___exit_hook` lines laid out as af45 wants; the getting-started guide's program is 3 bytes longer with
  the hook's `jsr`: 2265 bytes.)

- `make test-xemu`'s tests run one at a time on a MEGA65 and checked as xemu's are: the cases from `test_xemu.sh`'s
  new list mode (`XEMU_CASE_LIST`), each test linked with `xemu_hw/hw_save.s45`, crt0's new weak `___exit_hook`
  (called by `__exit` with the status in A:X; empty by default), which sends the results to the PC as one UDP
  datagram; `etherload -5 -r` to run each; 60 s for an answer. `src/test/hw/README.md` describes it.
- `run_hw.sh` and `run_xemu_hw.sh` give etherload 30 s (`ETHERLOAD_TIMEOUT`); `run_hw.sh` waits `HW_TIMEOUT` (60 s).
- The first full run found #949-#957 and #960, all fixed.

### Fixed: cc45: a cast of an integer to a wide integer type read memory at the integer's value (#960)

- `(__int128)0`, `(long long)k` and the like (an explicit cast to an `<intwide.h>` type) took the integer as the
  struct's address: `(__int128)0` copied the 16 bytes at `$0000`, zero in xemu but not on a MEGA65 (the cause of
  `test_wide_shiftdiv`'s [2] failing on hardware; the 64-bit operations themselves were right). The cast now converts
  the integer as an initialization (`__int128 z = k;`) does, sign-filled when it is signed.
- `test_wide_shiftdiv_xemu.c` [4]: the casts, as arguments and in comparisons, with `$0002`-`$000F` set to `$FF`;
  `src/test/hw/wide64_hw.c` runs the test on a MEGA65.

### Tests: `test_input_xemu.c`'s modifier keys pressed a frame before the key (#956)

- On a MEGA65 a modifier (`$D616`) and a key (`$D615`) pressed at the same moment are sometimes scanned key first,
  so LSHIFT+DOWN gave cursor down and LSHIFT+F1 gave F1 (`src/test/hw/input_hw.c`; xemu takes both together). The
  keys themselves come one per tap, with no repeats. The test presses the modifier a frame earlier; [1] and [2]
  start from an empty queue, so keys left behind by one failed check no longer fail the next.

### Tests: `test_hw_raster_xemu.c`'s frame by the video standard, xemu's or a MEGA65's (#955)

- Check [0] wanted the raster's lines 0-311 (xemu's PAL frame). A MEGA65's, measured
  (`src/test/hw/raster_hw.c`): PAL 0-312, NTSC 6-261 (xemu: 0-262). The check takes the standard's range
  (`$D06F` bit 7), xemu's or the hardware's; `<hw_raster.h>` gives the measured ranges.

### Tests: `test_romram_xemu.c` checks the ROM area's protection by its writes (#951)

- On a MEGA65 `$D67D` reads `$00` outside the hypervisor, whatever the protection (xemu shows bit 2), so checks
  [1], [3] and [4], which wanted the bit set, failed there. The protection itself works on the hardware, for DMA and
  CPU writes alike (`src/test/hw/romram_hw.c`). The test now checks that a write is ignored or takes, as
  `romram_enable` does; stdlib.md says so.

### Tests: `test_basic_ti_xemu.c` on a MEGA65: the ROM's divide, the video standard's switch (#957)

- Check [0] compared basic45 `--compile`'s TI conversion (`__bas_tconv`: the count's exponent - 20, times the scale)
  with the former C (`/ 1048576.0`, through BASIC 65's FDIV) byte for byte. FDIV uses the hardware divider, which a
  real MEGA65 rounds differently from xemu (`b65.src` notes it at `fdivt`): on hardware 23 of 116 results were 1-2
  units off in the mantissa's last byte. The conversion was right (exact); the check now allows 2 units.
- The second pass flips `$D06F` bit 7 for the other standard's scale: on a MEGA65 that switches the video standard,
  so the test waits until the bit reads back and a frame after (and when it puts it back).
- `src/test/hw/basic_ti_hw.c`: the check on a MEGA65, each difference logged (`run_hw.sh`).

### Tests: `test_hw_peripherals_xemu.c` checks against the hardware, on any machine (#954)

- It expected xemu's revision (R3), no SDRAM, its missing cycle counter and attic RAM. Now: the revision `$D629`'s,
  SDRAM exactly on an R6, the cycle counter moved on across `hw_sleep` (or xemu's `$FFFFFFFF`), `hw_get_sysinfo` as
  the calls say, 384 KB (+ 8 MB with attic RAM); xemu's own values still when its ID reads "Xemu".

### Tests: `test_mega65_version_xemu.c` checks against the registers, on any machine (#953)

- It expected xemu's model (R3) and firmware ID ("Xemu"); on a MEGA65 the model and ID are the machine's own. Now the
  revision must be one the library names, the firmware ID the registers' `$D632`-`$D635`, the printed line the one
  for them; xemu's values are still required when the ID reads "Xemu".

### cc45: `&&` / `||` used as values branch like conditions; booleans and sign tests shorter (library 514 bytes smaller)

- **`&&` / `||` used as a value** (`ok = a || b && c`): the chain now branches as an `if` condition does (`emitConditionBranches`), and only its two ends set the 0/1 result. Before, each operand was made into a 0/1 byte and branched on (`IRBuilder.cpp`). A last operand that's already 0/1 now costs a few bytes more (#932).
- **A comparison stored as an 8-bit 0/1 value** no longer sets the high byte (`ldx #0`). The branching form sets it once, after the join, when it's needed (`IRCodeGen.cpp`).
- **`x < 0` / `x >= 0` on a signed value** whose top byte is in the base page, branched on directly: `bbs7` / `bbr7` on the byte, with no load. A `bbs` / `bbr` test whose true block comes next branches to the false one instead (one instruction, no `bra`).
- **Fixed: the dead base-page store pass** (`pruneDeadPoolStores`) read the comma in `bbs` / `bbr`'s `$30, label` as indexed addressing and gave up on the whole function. It also counted them as reading 8 bytes. `bbs`, `bbr`, `smb` and `rmb` now read one byte, so functions that test `__zp __bit` variables keep their dead-store removal.
- **Fixed: `sext` of a byte to a pointer** emitted no extension, leaving a stale X as the high byte (a ternary of a comparison and a pointer used as a condition; #952).
- **Size:** the C library's code is 514 bytes smaller (153686 → 153172; 39 files smaller, 4 larger by 2-4 bytes).

### Tests: `test_stack16_xemu.c` checks the stack's width by what a push does (#949)

- Check [1] read the E flag from `PHP`'s bit 5, which a real 45GS02 always pushes as 1 (xemu pushes E): it failed
  on a MEGA65 with the 16-bit stack working. It now sets SPL to `$00`, pushes and reads SPH: one lower is the 16-bit
  stack, unchanged an 8-bit one (wrapped in its page). The expected bytes are the same.

### ca45: `bbs` / `bbr` out of range assembled as a long branch, no longer wrapped (#948)

- `bbs0`–`bbs7` / `bbr0`–`bbr7` have only an 8-bit offset. A target further away used to assemble silently with the offset wrapped, so the branch went to the wrong place.
- **Now:** it's the opposite test skipping 3 bytes, then a 16-bit `bra` to the target (6 bytes), like the other long branches. A near one stays 3 bytes.
- **Who it affects:** cc45 emits `bbs` / `bbr` for `__bit` and single-bit tests, and ca45's optimizer makes them from `bit` / `bvs`, so a program could break after an unrelated change moved its code.
- Test: `test_assembler.sh` (`test_bbs_range.s45`).

### Tests: `test_builtin_trap_xemu.c` clears the byte it checks (#950)

- Result byte [4] is written only by code that must not run after `__builtin_trap()`, so its expected `00` came from
  xemu's RAM, zero at boot; a MEGA65's keeps what an earlier program left (`01` from another test). `main` now clears
  it first.

### Build and tests faster: the tools built with -O2, `-MD` dependency files, a parallel library build, the examples beside the test steps

- **The tools are built with `-O2`** (`CXXFLAGS` had no optimization level, so g++'s `-O0`: every tool, release
  archives too). ca45 on a 13,600-line file the compiler wrote: 102 s before, 15 s now; its output byte for byte
  the same, and the 532 library objects the `-O2` tools build identical to the `-O0` tools'.

- **`-MD` / `-MF <file>`** for cc45, cp45 and ca45 (GCC's form): a make dependency file listing the output's source and
  every file it read (`#include`, `#embed`; ca45's `.include` and `.incbin` too), with an empty rule for each.
- **`lib/Makefile`:** each object depends on its own `.d` file instead of every header in `lib/include` (changing
  `net.h` rebuilt all ~400 objects), and on a hash of cc45 / ca45 (`build/cc45.sum`), so a tool relinked unchanged
  rebuilds nothing.
- **`make lib`** runs the library's make a job per core unless the outer make has `-j` (it was serial).
- **`make test`** runs the examples at the same time as the test steps (each parallel), their output after.
- `src/test/test_depfile.sh`.

### ca45: a `.zar` block's bytes relocated in `bbs` / `bbr` operands (#935)

- In `bbs` / `bbr`'s `$84, label`, ca45 took the branch target, a relocatable label, as part of the byte's operand. It then left the byte unrelocated (as an operand naming a symbol is), so `bbr7 $84` tested a fixed `$84` wherever ln45 placed the function's base-page block. The operand scan now stops at the comma.
- `smb` / `rmb` were already right. Test: `test_assembler.sh` (`test_zar_bitops.s45`).

### <net.h>: net_select, waiting on several sockets and the keyboard (#886)

- `net_select(fds, n, timeout)` (`stdlib_asm/net_select.s45`, as `poll()`): `net_pollfd_t` entries (`fd`, `events`
  `NET_READ` / `NET_WRITE`, `revents`), `net_poll` called until one is ready or `timeout` frames have passed (0: one
  look; `NET_FOREVER`). Readable / writable as `recv`, `accept` or `send` would not wait (a listener: a connection to
  accept); `NET_ERROR`, `NET_INVALID`; `NET_KEYBOARD` readable while a key waits. Returns the entries ready, 0 at
  the timeout.
- `test_net_select_xemu.c` (both conventions); `src/test/hw/select_hw.c` on a MEGA65 with the new
  `src/test/hw/run_hw.sh` (any `net_log` test program: built, the helper started, sent with etherload, logged).

### <net.h>: multicast and IGMPv2: net_join / net_leave (#887)

- `net_join(group)` / `net_leave(group)` (`stdlib_asm/net_mcast.s45`, linked only when called): up to 4 groups for
  the host; while joined the controller takes multicast frames and datagrams for the group reach the UDP socket
  bound to their port; sending to a group goes to its multicast MAC. IGMPv2 reports on joining and to queries, a
  leave to 224.0.0.2 on leaving. The core's part is three weak hooks and the multicast MAC check (about 35 bytes).
- `test_net_mcast_xemu.c` (both conventions); on a MEGA65 `src/test/hw/mcast_hw.c`: a group's datagram from the PC,
  and an mDNS responder for `mega65.local` that the PC's avahi resolves.

### Library: an SSH session and its terminal in one program (`SSH_LOW_RAM`, `vt_screen`)

- **`SSH_LOW_RAM;`** (`<ssh.h>`, at file scope like `NET_FRAME_SIZE`): the SSH client's work areas go below the
  program instead of in its BSS, 3.7 KB: the client's (1201 bytes) at `$0400`, X25519's (867) at `$08C0`,
  Ed25519's (752) at `$0C40`, SHA-512's (451) at `$1170`, SHA-256's (439) at `$1340`; the base page at `$1C00`.
  These are BASIC 65's run-time stack, the text screen and BASIC's variables, so such a program moves the screen,
  does not print through the KERNAL and does not return to BASIC. Without the macro nothing changes: each module's
  area is a BSS member of its own (`fe25519_ram.s45`, `ed25519_ram.s45`, `sha512_core_ram.s45`, `sha_core_ram.s45`,
  `ssh_core_ram.s45`), and the modules address it from one base symbol (an `.assert` in each keeps its size and
  the macro's layout in step).
- **`vt_screen(addr)`** (`<vt100.h>`): the screen the VIC-IV shows at a 28-bit address, for example 2 KB
  `far_malloc`'d in bank 5, so that `$0800` is free. `vt_init` keeps it there: its write to `$D031` (the VIC-III
  attributes) makes the VIC-IV set its screen address again from the VIC-III's registers, back to `$0800`, so it
  puts the address it read back (`test_vt100_xemu.c` [13]).
- **`examples/c/sshterm`:** the SSH terminal as an example (formerly `src/test/hw/sshterm_hw.c`): `RUN "SSHTERM"`
  asks for host (`a.b.c.d[:port]`), user and password, shows the host key's SHA-256, opens a shell; resets the MEGA65
  at the end. `make test` builds it (both builds must fit bank 0); `demo.sh` / `make demo` checks it on a MEGA65
  against OpenSSH in a container (`-DDEMO`: window sizes, the `ls` and vi screens, the exit status, sent to the PC).
  `src/test/hw/README.md`: examples needing the hardware are only built by `make test`.
- **`src/test/hw/sshterm_hw.c`:** SSH, `NET_FRAME_SIZE(590)`, the terminal and the 8-bit stack in one program in
  bank 0 (it ends at `$BF99`), checked on a MEGA65 against OpenSSH: `stty size` before and after `ssh_window`,
  `ls --color` scrolling, vi's screen; `-DINTERACTIVE` makes it a terminal for the keyboard. At the end it shows
  the last screen for 3 seconds, points the VIC at `$0800` again and resets the machine (`jmp ($FFFC)`: the
  KERNAL's cold start sets up BASIC's memory again).
- **`test_ssh_xemu.c -DLOW`:** the client's whole test with the areas low (filled with `$FF` first), both calling
  conventions.

### Library: `printf`: floats, `%n` and `#` linked only when used (186 bytes less)

- **Split out of `__vformat`:** the float conversions (`stdlib_asm/vformat_float.s45`), `%n` (`vformat_n.s45`) and the `#` flag's integer prefixes (`vformat_alt.s45`). Each is now a hook with a weak stub, like the digit hooks.
- **How they're linked:** the float printf and sprintf link the float part. cc45's format-string scan links `%n` and `#` when a literal format uses them, and both for a format that isn't a literal.
- **Size:** a `printf` program without them is 186 bytes smaller (2501 → 2315 bytes).
- **Tutorials:** `doc/guide`'s program sizes and the heap example's addresses updated.

### <net.h>: TCP out-of-order data, keep-alive, simultaneous open, TIME_WAIT 30 s (#885)

- **`NET_TCP_FULL;`** (opt-in, `stdlib_asm/net_tcp_full.s45`, about 530 bytes; left out by default so programs tight
  on bank 0 such as `wget` still fit) links two extras:
  - **Out of order:** a segment ahead of the next byte expected is kept in the receive ring where it belongs (one
    range per socket, widened by segments that join it); once the gap is filled the ring moves past it, no copy.
    Without it, it is dropped and sent again by the peer.
  - **Simultaneous open** (RFC 9293 3.5): a SYN while in SYN_SENT goes to SYN_RCVD; their SYN-ACK or ACK establishes
    it.
- **Keep-alive:** `setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on)` (new, `stdlib_asm/net_sockopt.s45`;
  `ENOPROTOOPT` in `<errno.h>`): a connection silent for 60 s is probed every 10 s and dropped after 5 unanswered
  (`ETIMEDOUT`); a listener's connections inherit it. Its code is linked only with `setsockopt` (weak hooks).
- **TIME_WAIT** is 30 s (was 2 s); a listener's SYN, like `socket`, takes back a closed connection's slot in TIME_WAIT
  when none is free.
- **No window scaling:** rings are at most 16 KB, so a window never needs more than 16 bits (documented).
- The socket table has 8 more rows (69 bytes a socket). Tests: `test_tcp_xemu.c` [12]-[15], `test_tcp_listen_xemu.c`
  [8], the new `test_tcp_ka_xemu.c`; `src/test/hw/tcp885_hw.c` (`run_tcp885_hw.sh`) with `net_hw_peer.py`'s UDP `D5 07` / `D5 08` and port 4572.

### Library: `<vt100.h>`, a VT100 / xterm terminal on the text screen (#913)

- **`vt_init`, `vt_write`, `vt_putc`, `vt_key`, `vt_reply`:** shows what a remote shell sends, for example from an
  `<ssh.h>` session's `ssh_recv`, on the screen the VIC-IV shows, and turns keys into the bytes a terminal sends
  (`lib/stdlib_asm/vt100.s45`, assembly: 3.8 KB of code, 170 bytes of BSS; conio is not linked).
- **Understood:** ASCII as the nearest PETSCII on the lower-case set; CR, LF, BS and TAB; cursor movement and
  addressing; save and restore; erase in line and erase in display; deferred wrapping in the last column (mode 7
  turns it off); scroll regions (CSI `r`), scrolling up and down (`S`, `T`, `ESC D` / `M`); inserting and
  deleting rows and characters (`L`, `M`, `@`, `P`, `X`); repeating the last character (`b`); DEC line drawing
  (`ESC ( 0`, SO / SI); a shown cursor (mode 25); the alternate screen (modes 1049, 1047, 47: the main one kept
  in far memory); application cursor keys (mode 1). Answers to the status and position reports (`CSI 5n`, `6n`)
  and to device attributes (`CSI c`) for the program to send back, `vt_reply`. Attributes: bold, underline and
  blink through the VIC-III's attributes, reverse, and the 16 foreground colours.
- **Read and ignored:** OSC / DCS strings, other private sequences and background colours.
- **`ssh_window(&c, cols, rows)`** (`<ssh.h>`): the `window-change` request, for a terminal whose size changes.
- **`textcolor`:** keeps bits 4-7, the VIC-III's attributes (blink, reverse, bold, underline), instead of masking
  them off.
- **Tests:** `test_vt100_xemu.c` checks the screen and colour RAM after each kind of sequence;
  `test_vt100_rec_xemu.c` plays what `ls --color`, vi, vim, nano and less sent in an 80x25 tmux pane (recorded by
  `src/test/gen_vt100_test.py` in the OpenSSH test container) and compares the screen with tmux's, cell by cell;
  both in both calling conventions. `src/test/hw/sshwin_hw.c` checks `ssh_window` against OpenSSH on a MEGA65.

### cc45: a call with too few arguments reports the count, not a parameter undeclared (#922)

- `f(1)` for `int f(int a, int b)` reported `'b' undeclared` at the use of `b` in `f`'s body: the call was inlined
  with `b` unbound before the argument count's error was seen. A call whose argument count is wrong is no longer
  inlined, so the error is the call's: `too few arguments to 'f': 1 given, 2 expected` (and `too many` likewise).
  `test_default_args.sh` checks both.

### Library: `<stdio.h>`: the file path in assembly; file programs ~1.2 KB smaller, reads and writes faster

- **In assembly:** `fopen`, `fclose`, `fgetc`, `fputc`, `cbm_read`, `cbm_write`, `_kernal_open` and the buffer helpers (`stdlib_asm/stdio_open.s45`, `stdio_getput.s45`, `cbm_rw.s45`). They're `__fastcall__`, so programs in either convention call them without thunks.
- **Faster reads and writes:** `cbm_read` / `cbm_write` make one `__rom_call` per buffer instead of one per KERNAL call per byte. In xemu, writing 4000 bytes takes 3 clock ticks instead of 8, and reading them back with `fgetc` 6 instead of 10.
- **`cbm_seek`:** now in its own member (`cbm_seek.c`). The name, device and secondary address it reopens a file with (390 bytes of BSS) are kept only when it's linked.
- **Sizes:** a program writing and reading a file with `fprintf` / `fgets` goes from 9075 to 7844 bytes, and its BSS from 1971 to 1573 bytes.
- **`test_objdump45.sh`:** the overlay message check masks the program's end address, which moves with the library's size.

### ca45: a symbol named as a mnemonic assembled as the base page (#912)

- A label or variable named as an instruction or a simulated op (`ZERO`, `plx`, `pop`) is a symbol in an operand: an
  absolute address with a relocation. It was lexed as an instruction everywhere: the expression evaluator still
  found the symbol, but nothing else saw one, so an operand whose value was under 256 in its segment became a
  base-page operand without a relocation (`adcq ZERO`: `adcq $00`). Two library files were hit: Poly1305
  (`poly_core.s45`) added base-page bytes `$00`-`$03` to the reduction (right only while they were zero: TLS and
  SSH failed on a MEGA65), and BASIC's PAINT (`basic_gfxa.s45`) kept `plx` at `$C0`/`$C1`, not in its stacked
  span. `poly1305_init` also clears the high bytes of the 2^128 term.
- `src/test/test_assembler.sh` (a relocatable operand for `ZERO`, `plx`, `pop`; `plx` and `pha` still instructions).

### Library: `<ssh.h>`, an SSH-2 client (#912)

- `ssh_connect(&c, s)` over a connected TCP socket: curve25519-sha256 key exchange (OpenSSH's strict key exchange
  when offered), the server's ssh-ed25519 host key and its signature checked, chacha20-poly1305@openssh.com both
  ways; `ssh_fingerprint` for the program to decide whether to trust the key. `ssh_auth_password`, `ssh_shell(&c,
  term, cols, rows)`, `ssh_send`, `ssh_recv` (non-blocking too), `ssh_close`, `c.exit_status`. Assembly
  (`ssh_core.s45`, 5 KB); packets of up to 35000 bytes in a far buffer (bank 5, else 4). Ed25519's points share
  X25519's ladder variables (544 bytes of BSS less).
- `test_ssh_xemu.c`: the program plays the server (`src/test/gen_ssh_test.py`), every byte the client sends
  checked (both conventions); `src/test/hw/ssh_hw.c` against OpenSSH on a MEGA65.

### Library: `<crypto.h>`: SHA-512 and Ed25519 signature verification (#912)

- `sha512_init` / `sha512_update` / `sha512_final` / `sha512` (FIPS 180-4), in assembly (`sha512_core.s45`).
- `ed25519_verify(sig, msg, len, pub)` (RFC 8032): 0 or -1; on X25519's field arithmetic (`ed25519.s45`; fe25519's
  table runner is now `___fe_run`, exported); about 2.4 s. For SSH's host keys (#912).
- `test_sha512_xemu.c`, `test_ed25519_xemu.c` (both conventions).

### Library: `<stdio.h>`: `r+`, `w+`, `a+` on the disk, not in memory; `fopen` 665 bytes smaller

- The `+` modes no longer read the whole file into the heap: any size of file works.
  - **Without `fseek`:** the stream switches between a reading channel (`,R`) and a writing one at the end (`,A`, or `@0:…,W` for a new file).
  - **Positioned (`fseek`, `rewind`, `fsetpos`):** the stream reads and changes the file's blocks in place through a direct-access channel (`U1`, `B-P`, `U2`). That code, `stdio_update.c`, is linked by `fseek` alone.
- **Sizes:** a program writing a file with `fopen`, `fprintf` and `fclose` is 665 bytes smaller (8976 → 8311), because the memory streams are gone. A program calling `fseek` carries the block code and is about 3.9 KB larger.
- **`tmpfile()`:** a `w+b` file on drive 8, scratched by `fclose` (was a memory stream).
- **`fread`:** fixed a pushed-back (`ungetc`) byte being counted twice.
- **ROM V920413:** the DOS fails to append to a file of two blocks or more (71, DIR ERROR; found in xemu and on a MEGA65). This affects `a` and a reopened `+` stream written at the end. The docs say a newer ROM is needed.
- `test_stdio_seq_xemu.c` and `test_stdio_update_xemu.c` are new (both conventions).

### Library: smaller `<time.h>` and DNS

- `strftime` (`stdlib_asm/strftime.s45`) and `time`, `rtc_read`, `gmtime`, `localtime`, `mktime`
  (`stdlib_asm/time_cal.s45`) in assembly: 1.6 KB and 1.1 KB, the C was 5.1 KB and 3.2 KB. A program printing the date
  (`time`, `localtime`, `strftime`) is 3.5 KB, was 9.8 KB; one with `asctime` 3.5 KB, was 5.4 KB. The same results:
  `test_time_asm_xemu.c` checks them against the C (`time_ref.h`) across the `time_t` range, `mktime`'s
  normalizing and every `strftime` conversion. `asctime` / `ctime` are `strftime` (`stdlib/asctime.c`); `<time.h>`
  declares the assembly functions `__fastcall__`.
- `gethostbyname` receives the answer into the frame buffer and parses it there: 384 bytes of BSS less (the query has
  a 128-byte buffer of its own: names of up to about 105 characters).

### cc45: default member initializers (#810)

- `struct Ball { int x = 160, y = 100; char colour = 1; };`: an object created without an initializer for a member
  gets its default, as an object's `__vt` is set: locals when declared, globals and statics in their initial data,
  array elements and nested members too. An explicit initializer for a member overrides it (`{ .x = 0 }` keeps the
  others); derived structs inherit the base's defaults. Constants only (integer and float constant expressions, a
  string for a pointer or `char` array); errors for a union member, an array, a struct-typed member, a flexible array
  member and a value that is not constant.
- `test_member_defaults_xemu.c` (both conventions), `src/test/test_member_defaults.sh`.

### cc45: default function arguments (#808)

- `int f(int a, int b = 2)`: a call with fewer arguments gets the trailing parameters' defaults, put in at the call
  and evaluated there each time (no change to the calling conventions). In prototypes and definitions, struct
  methods (`.`, `->`, a base's, static ones) too; a later declaration may add defaults but not give one again; a call
  through a function pointer passes every argument. Errors for a parameter without a default after one with, a
  default given twice, `...` with defaults.
- `test_default_args_xemu.c` (both conventions), `src/test/test_default_args.sh`.

### cc45: `auto` type deduction and `typeof(expression)`'s real type (#811)

- `auto x = expr;` (C23; GCC's `__auto_type` too): with no type specifier and an initializer, the variable takes the
  initializer's type after lvalue conversion (arrays and strings decay to pointers). At file scope, in blocks, `static
  auto`, a `for` declaration; `const auto p = &x` makes the pointer const. Clear errors for no initializer, a braced
  one, `auto *p`, and types cc45 cannot write (a pointer to an array or a function). `auto int x` is C's storage class.
- `typeof(expression)` gives the expression's C type with cc45's signedness, where it gave `int` for anything but a
  variable, a cast, `&x`, `*p`, `p[i]`: a call's result, members (`.`, `->`, a base's), an array (as an array: `typeof(buf)
  b;`), the usual arithmetic conversions, pointer arithmetic, `?:`, `_Generic`, statement expressions.
  `sizeof(typeof(expr))` is a constant for those.
- `test_auto_xemu.c` (both conventions), `src/test/test_auto.sh`.

### Library: TCP's zero-window probing (#885); `TLS_BUFFER_AT`

- `<net.h>`'s TCP probes a peer whose window is 0 when nothing is in flight and data waits (RFC 9293 3.8.6.1): the
  ACK that opens the window again may be lost, and the connection would wait for ever. An ACK one below SND.UNA, no
  data, after the retransmission timeout and again at 2, 4, 8 s; the peer answers with its window, and sending goes
  on once it opens. 80 bytes. `test_tcp_xemu.c` check 10 (a simulated peer whose window opens only in its answer to
  the second probe); on a MEGA65 against Linux (`src/test/hw/tcp_persist_hw.c`: its window 0 for 5 s, 2 probes, all
  8000 bytes).
- `<tls.h>`'s 256-byte receive buffer in bank 0 can be placed: `TLS_BUFFER_AT(addr)` / `#pragma cc45
  tls_buffer_at(addr)` (`examples/c/wget` puts it at `$1D91`, which keeps it at `$BE00` with the probing added).

### Library: `<net.h>`: `socket()` takes back a closed connection's slot in TIME_WAIT (#911)

- A TCP connection closed from our end keeps its slot 2 s in TIME_WAIT; when no slot is free, `socket()` now takes
  such a slot (closed by `closesocket`, not one only `shutdown`) instead of failing with `EMFILE`: a program with
  few sockets (`NET_SOCKETS`) can open connections back to back. `test_tcp_xemu.c` check [10].

### cc45: `enum class` and an enum's underlying type (#812)

- `enum class Dir : char { Up, Down };` (also `enum struct`): enumerators named `Dir::Up` only, so two enums may have
  the same names; a value converts to or from an integer or another enum only by a cast; its operators are the
  comparisons with its own type (and `switch`). Conversions, arithmetic and conditions without a cast are errors.
- An underlying type for any enum (C23, `enum E : long { ... }`): the enum's size and signedness (`char` one byte);
  a plain enum's enumerators then have its type. `E::A` names a plain enum's enumerator too.
- `test_enum_class_xemu.c` (both conventions), `src/test/test_enum_class.sh` (the errors, what is allowed, `enum E : 3`
  bit-fields).

### Fix: `cbm_rdtim`'s 12 o'clock hours (#908)

- The MEGA65 KERNAL's RDTIM turns CIA 1's 12-hour clock into 24 hours by adding 12 for PM, so 12:xx PM came back as
  `$24` and 12:xx AM as `$12`. `cbm_rdtim` corrects the two (`$24` is 12, `$12` is 0: they come from no other hour).
  `cbm_k_settim` stays the KERNAL's, whose SETTIM sets hours 0 and 12 wrong in the same way (documented in `<cbm.h>`).
- `test_cbm_xemu.c`: CIA 1's clock set to 12:30 PM, 12:30 AM and 1:30 PM and read back (its check of the time of day no
  longer fails from 12:00 to 12:59). Checked on a MEGA65: the KERNAL's `$24` / `$12` without the fix, `$12` / `$00` with it.

### cc45: a struct, union or enum tag as a type name (#807)

- `struct P { int x; P *next; }; P p;`, as in C++: the tag names the type without `struct` / `union` / `enum`, in
  declarations, casts, `sizeof`, `typeof`, a base (`struct Dog : Base`), parameters and results, while no ordinary
  identifier (variable, function, parameter, enumerator) of the name is visible. C's `struct stat stat;` and
  `struct tm *tm` keep their meaning: such a declaration hides the tag (at file scope for the rest of the file, in a
  block until its end), with a warning when the tag had been used as a type.
- `test_tag_types_xemu.c` (both conventions), `src/test/test_tag_types.sh` (the warning, C's uses of tag names).

### Library: `<http.h>`, an HTTP/1.1 client; `examples/c/wget`, `examples/c/weather` (#880)

- `http_get(url, body, ctx)`: GET over TCP, or over TLS for `https://` when the program links it with `HTTP_HTTPS;`
  (without it a program fetching `http://` carries no TLS). Redirects followed (5 at most), chunked transfer coding
  undone, `Content-Length` or the server's close; the headers to `http_header`, the body to the program's callback
  a piece at a time; the status code, or -1 and errno. `http_info()`. In assembly (1.9 KB); its buffers can go in
  `$1600`-`$1EFF` with `HTTP_BUFFERS_AT(addr)` / `#pragma cc45 http_buffers_at(addr)`.
- `examples/c/wget`: `RUN "WGET" : REM HTTPS://EXAMPLE.COM/` shows the headers and the page, or saves the page to a
  file. `examples/c/weather`: the weather in a line from wttr.in.
- `test_http_xemu.c`: `http_get` against a simulated HTTP server (`tcp_sim.h`'s `TCP_SIM_HTTP`).

### Library: `<net.h>`: the socket count and ring size chosen at link time, `NET_SOCKETS(n, buf)` (#883)

- `NET_SOCKETS(n, buf)` (or `#pragma cc45 net_sockets(n, buf)`) at file scope: *n* sockets (1 to 12), each with
  a receive ring and a send ring of *buf* bytes (512 to 16384; *n* × 2 × *buf* at most 57344, in bank 4 ending at
  `$4FFFF`). Without it: 4 sockets and 1536-byte rings, as before (`stdlib_asm/net_socks.s45`, weak).
- More sockets for a server; one for a program that only pings or uses DNS, giving bank 4 back; larger rings for
  faster TCP bulk transfers (the window is the receive ring's free room). Each socket takes 61 bytes of BSS.
- The socket table is now laid out field by field, a row of *n* bytes per byte of a field (`___sk_<field><byte>`),
  its size and the ring's link-time symbols (`___net_nsk`, `___net_sock_buf`).
- Tests: `test_net_xemu.c` with 12 sockets of 1024 bytes (both conventions; check 10 echoes through the last
  socket's ring), `test_tcp_xemu.c` with 6 of 4096, `test_tcp_listen_xemu.c` with 2 of 512.
### Library: `<net.h>`'s `net_irq`, frames received by interrupt (#882)

- `net_irq(1)`: the controller's RX interrupt copies each frame by DMA into a ring in far memory (16 KB;
  `NET_IRQ_RING(n)` / `#pragma cc45 net_irq_ring(n)`) as it comes, and `net_poll` takes them from there: a program
  busy elsewhere no longer loses the frames that come meanwhile (the controller holds 4). Its handler is chained in
  the KERNAL's IRQ vector, beside `<hw_raster.h>`'s; `net_irq(0)` and the program's exit take it out. Frames lost to
  a full ring are counted in `net_stats()`'s new `rx_lost`. On a MEGA65, 100 datagrams sent while the program was
  busy for 2 s: 1 received without it, all that the network delivered with it.
- The `__dma_copy` / `__dma_fill` builtins start their job with interrupts held off, as ca45's DMA operations and
  the library do: an interrupt handler starting a DMA job of its own between their register writes would have moved
  the job (`test_dma_builtin_xemu.c`).

### Fix: `tls_close` frees its record buffer

- `tls_close` (and a failed `tls_connect`) passed `far_free` the far pointer's bytes instead of its address, so the
  16 KB record buffer was never given back: a program making connections one after another ran out of far memory
  after about seven. `test_tls_xemu.c` (#878 follow-up).

### Library: `<tls.h>`, a TLS 1.3 client; `examples/c/https_get`; a smaller network and crypto library (#878)

- `tls_connect` / `tls_send` / `tls_recv` / `tls_close` over a connected TCP socket: TLS 1.3 with
  TLS_CHACHA20_POLY1305_SHA256 and X25519, SNI, no certificate check (private from someone listening, not from someone
  answering in the server's place). In assembly (4.8 KB); records into a far buffer, each authenticated before it is
  decrypted; `tls_keylog` for NSS key log lines. Checked on a MEGA65 against `openssl s_server` (its key log's secrets
  equal) and example.com.
- `examples/c/https_get`: `RUN "HTTPSGET" : REM EXAMPLE.COM/` prints a page fetched over HTTPS.
- Bank 0 room for it: `<crypto.h>` all in assembly (the C wrappers too; every function `__fastcall__`), X25519 compact
  (1.6 KB, was 6.1; 1.44 s a call, was 1.04), `clock_us` in assembly, `far_heap_ext.s45` (the rarer far heap calls
  apart), `<net.h>`'s TCP and core 218 bytes smaller, and the frame buffers moved and sized at link time: the frame in
  at `$1600` by default (the area BASIC 65 leaves to programs' machine code), `NET_FRAME_SIZE(n)` both at `$1600`
  (590: nothing from the program's own memory), `NET_FRAMES_AT(n, addr)`, `NET_FRAMES_IN_BSS(n)`, and the same as
  `#pragma cc45 net_frames(n)` / `net_frames_at(n, addr)` / `net_frames_bss(n)`.
- errno: `EPROTO`, `EBADMSG`.

### Examples: `comets`, particles with bobs (#757, step 3)

- `examples/c/comets`: five balls (`<bob.h>` bobs on `bob_blit`, save-under) bounce, each dragging a fiery tail (an
  emitter following it, a copy of `particle_fire` pointed away from its way); two that touch (`bob_hit`) blow up in
  `particle_explosion` bursts. Tails, balls and explosions are drawn in that order and erased in the reverse. Its
  check build (300 frames, then everything taken away: the picture as it was) is example test `unit_40`; on the
  demos disk and in `doc/examples`.

### Library: `<net.h>`: `net_hostname`, `net_release`; DNS keeps the last answer (#884)

- `net_hostname(name)`: the host name `net_dhcp` sends (DHCP option 12), so routers list the MEGA65 by name.
- `net_release()`: DHCPRELEASE to the server, and the address dropped.
- `gethostbyname` keeps the last answer for its TTL: the same name again (any case) is answered without a query.
- Names in DNS queries are now sent all lower case: PETSCII capitals came out as ASCII capitals before.
- The rest of #884's first plan (more DHCP options, gratuitous ARP, a second DNS server, a larger cache,
  `gethostbyaddr`) moved to #899.
- Test: `test_net_xemu.c` check 13.

### Library: `<net.h>`: ICMP destination unreachable and time exceeded; `net_ping_ttl`; `examples/c/traceroute` (#881)

- The stack takes ICMP errors for what it sent instead of dropping them. A connected UDP socket's next call fails with
  `ECONNREFUSED` (port or protocol unreachable) or `EHOSTUNREACH`; a TCP `connect` fails at once instead of after
  its retries.
- `net_ping_ttl(ttl)`: the TTL of the echo requests. `net_ping_reply_t` has `type` and `code`: a request a router
  answers with time exceeded or destination unreachable gives a reply from that router (`net_ping`: the round trip
  to it).
- `net_icmp_error(from, type, code, orig, len)`: defined in a program, it sees every ICMP error with the original
  datagram's header (the library's does nothing).
- `examples/c/traceroute`: `RUN "TRACEROUTE" : REM WWW.CNN.COM`. `examples/c/ping` prints ICMP errors as ping does.
- Fragmentation needed (path MTU discovery) is not acted on.
- Tests: `test_net_xemu.c` check 12, `test_tcp_xemu.c` check 9.

### Library: `<net.h>`'s `net_sntp`, network time; `examples/c/ntptime` (#879)

- `net_sntp(server, &ts)`: the time from an NTP server (SNTP, RFC 4330) as `<time.h>`'s `time_t` (seconds since
  2000) and nanoseconds, half the round trip added, ready for `clock_settime(CLOCK_REALTIME, …)`. A name or
  "a.b.c.d"; NULL asks the server DHCP gave, else `pool.ntp.org`. Answers for another request, from another address
  or unsynchronized (a kiss-o'-death) are passed over; the request is sent again every second until `net_timeout`
  (`ETIMEDOUT`). NTP's era 1 (after 2036) comes out right.
- `net_dhcp` asks for and keeps the network's NTP server (option 42): `net_info()->ntp`, a new last field of
  `net_info_t`.
- `examples/c/ntptime`: `RUN "NTPTIME" : REM POOL.NTP.ORG, -5`: the network's time beside the RTC's in the RTC's time
  zone, how far apart, and the RTC set at the start of the next second when asked.
- `test_net_xemu.c`'s simulated router is also an NTP server (check 11).
### Library: `<particle.h>` on every TGI driver; `particle_draw_with`; three more presets (#757, step 2)

- `particle_draw` / `particle_erase` on the 640x200 drivers (the pixel's nibble, in assembly; the whole byte
  saved, so two particles in one byte come back right) and on the generic drivers (bitplanes, VIC-II bitmaps,
  text screens: through `tgi_getpixel` / `tgi_setpixel`, the colour under the particle put back at its pixel,
  so erase before the update, as the frame's order does).
- `particle_draw_with(&e, f)`: each live particle to the program's function (characters, sprites, bobs).
- Presets `particle_smoke`, `particle_rain`, `particle_explosion`, each its own library member.
- Test `test_particle_drv_xemu.c` (both conventions).

### deploy45: m65ether's -i IPv6 only, --no-reset documented, timeouts stop the tool's children (#895)

- `m65ether -i` with an IPv4 address is refused with a message naming the IPv6 form etherload takes
  (`fe80::…%eth0`, as `etherload -D` prints it); etherload refused it with "Invalid IP address and interface format".
- `--no-reset` with `m65ether`: documented that etherload (20251015) resets anyway, choosing the mode from the load
  address.
- A timeout stops the tool's whole process group (a wrapper script's children too); Ctrl-C is passed on to it.
  Without a limit (`m65mount --virtual`) the tool stays in deploy45's group.

### Library: particle emitters, `<particle.h>` (#757, step 1)

- `particle_init`, `particle_spawn`, `particle_burst`, `particle_update`, `particle_erase`, `particle_draw`,
  `particle_clear`, `particle_seed` / `particle_rand`: a pool the program gives (16-byte particles,
  `__fixed(12, 4)` positions and velocities), styles as `const` data (rate, life, direction and spread,
  speed, acceleration, drag, a colour ramp, `PARTICLE_KILL_OFFSCREEN`, `PARTICLE_BOUNCE`,
  `PARTICLE_NO_SAVE`). The frame's three calls are assembly (`stdlib_asm/particle_core.s45`; drag and the
  ramp by the hardware multiplier and divider); spawning is C (`stdlib/particle.c`).
- Drawing on the 320x200 full-colour TGI drivers: a pixel each, the byte under it saved and put back in
  reverse order. Other drivers, `particle_draw_with` and the other presets are step 2.
- Presets `particle_fire` and `particle_sparks`, each its own library member.
- Test `test_particle_xemu.c` (both conventions); example `examples/c/particles` (a fire, two torches and
  random fireworks; its check build runs 300 frames and finds the picture as it was).

### Library: `<crypto.h>` — X25519, ChaCha20-Poly1305, SHA-256, HMAC, HKDF, random bytes (#877)

- The cryptography TLS 1.3 needs (#878), in assembly where it is hot, on the Q register and the 32-bit multiplier:
  X25519 (RFC 7748, constant time, 1.08 s a call on a MEGA65), ChaCha20 and Poly1305 and their AEAD (RFC 8439, about
  50 KB/s), SHA-256 (FIPS 180-4, 25 KB/s), HMAC-SHA256 (RFC 2104), HKDF (RFC 5869), and `crypto_random` (the
  hardware random number generator conditioned by SHA-256).
- Each checked against its standard's test vectors in xemu (both conventions) and on a MEGA65.
- `src/test/hw/report_hw.c`: a test program run on a MEGA65 with its printed lines sent to the PC by `net_log`.

### cc45: `__builtin_memcpy` and the other `__builtin_` library functions need no header (#891)

- `__builtin_memcpy`, `memcmp`, `strlen`, `strcpy`, `strcmp`, `strncpy`, `strcat`, `strchr`, `strstr`, `malloc`,
  `calloc`, `realloc`, `free`, `puts`, `putstr`, `putchar`, `exit` and `abort` were errors without their header
  (*"implicit declaration of function 'memcpy'"*) though `__has_builtin` reported them and `__builtin_memset` /
  `__builtin_memmove` worked: as in GCC they now need no declaration (the library function declared as its header
  does, on the first such call). A plain `memcpy(...)` still needs `<string.h>`.
- An implicit-declaration error for a `__builtin_` call names the function as written, not the library function.
- The constant folder kept no record of the name a call was written with (`FunctionCall::builtinName`).
- Test `test_builtin_nodecl_xemu.c` (both conventions).

### Library: `<net.h>`'s ping (`net_ping_send`, `net_ping_recv`); `examples/c/ping`

- ICMP echo requests from a program: `net_ping_send(ip, seq, size)` and `net_ping_recv(&reply)` (who answered, the
  sequence number, the size, the TTL), and `net_ping(ip, size, &reply)`, which sends, waits for the reply (ARP and
  `net_timeout` handled) and returns the round trip in microseconds. The core hands echo replies to a weak hook, so a
  program that does not ping links none of it.
- `<time.h>`'s `clock_us()`: microseconds since power-on, the frame counter refined by the raster line (tens of
  microseconds; `clock()` counts whole frames).
- `examples/c/ping`: `RUN "PING" : REM WWW.CNN.COM` (host and count from the BASIC line in `argc` / `argv`): DHCP, DNS,
  a request a second (`net_ping`), each reply's time and the statistics. Checked on a
  MEGA65 (4 replies, 0% loss).

### Library: the bitplane drivers' bars and lines by DMA; BASIC and C on one screen tested (#656)

- `tgi_bar`, and `tgi_line` along an axis, on the bitplane drivers (`mega65-bp320.tgi` & co.): each plane's
  bytes the bar covers whole filled by DMA (whole character rows as one run, the full width's rows
  together), only the bytes at the ends read and written, instead of a pixel at a time
  (`__tgi_bp_bar`, `stdlib/tgi_bpsetup.c`; the hook weak in `tgi_gendraw.c`).
- Test `test_tgi_bp_basic_xemu.bas` (`basic45 --link`): BASIC 65's `LINE`, `BOX`, `DOT` and C's
  `<tgi.h>` drawing the same figures on one bitplane screen give the same plane bytes;
  `test_tgi_bitplane_xemu.c` checks bars and axis lines on each driver pixel by pixel.

### Library: `bob_rrb`, software sprites on the raster rewrite buffer (#756, step 3)

- `<bob.h>`'s third back-end: bobs written as GOTOX tokens and characters in cells after each row of the TGI screen,
  which the VIC-IV draws over the picture as it builds each raster line, so nothing is drawn into the page and
  nothing is erased. Images are columns of full-colour (or, at 640x200, nibble-colour) characters with a blank at
  each end (`BOB_FMT_CHARS`, `bob_chars_from_rows`), placed to the pixel vertically by the token's Y offset (the
  upward offset every core has). Depth order within a set; a set made later is in front of one made earlier; the
  clip rectangle by the token's row mask and by columns, the right one trimmed. `<tgi.h>`: `TGI_IOCTL_RRB` gives
  each row n cells (CHRCOUNT, LINESTEP), `TGI_IOCTL_SCREEN` the draw page's screen (`tgi_screen_t`); each page now
  has its own colour RAM. Test `test_bob_rrb_xemu.c`, example `examples/c/bob_rrb`.

### Library: software sprites, `<bob.h>` (#756, step 2)

- Bobs: a set of the program's bobs, a table of images and a back-end. `bob_blit` draws into the TGI draw page with
  `tgi_putimage` (a DMA job a column) in depth order, and erases by save-under (`BOB_ERASE_SAVE`), from a clean copy
  of the page (`BOB_ERASE_RESTORE`, e.g. in attic RAM) or not at all (`BOB_ERASE_NONE`), in reverse drawing order
  through a chain of what was drawn; `bob_hw` puts up to 8 bobs on the hardware sprites in depth order. Hot spots,
  a clip rectangle (`bob_clip`), animations (loop, ping-pong, once with `BOB_ANIM_DONE`), collisions by hit box
  (`bob_overlap`, `bob_hit` with groups, `bob_at`), `bob_image_from_rows`. The frame (`bob_draw`, `bob_erase`,
  `bob_animate`, `bob_update`) is assembly, each back-end linked only with its driver. `<tgi.h>`'s images gained a
  clip rectangle and a rectangle copy from another page for it. Test `test_bob_xemu.c`, example
  `examples/c/bob_demo`. The raster-rewrite-buffer back-end (`bob_rrb`) is step 3.

### Library: images in `<tgi.h>` (#756, step 1)

- `tgi_imagesize`, `tgi_getimage`, `tgi_putimage` (`TGI_PUT_COPY`, `TGI_PUT_MASK`) and `tgi_putimage_scaled`, after
  BGI's: an image (`tgi_image_t`) is w x h pixels at a 28-bit address in vertical stripes, the draw page's own
  layout, so on the 320x200 drivers each visible column is one DMA job (the mask the DMA's transparency, scaling its
  fractional source step) and on the 640x200 ones a 4 bpp image at an even x a job a column of byte pairs; the
  generic drivers and the other cases a pixel at a time. Clipped to the screen; `tgi_getimage` reads 0 off it.
  `stdlib_asm/tgi_image.s45` (linked only when used), `stdlib/tgi_imgsize.c`. Test `test_tgi_image_xemu.c`, example
  `examples/c/tgi_images`. The software sprites of `<bob.h>` draw with them (steps 2 and 3).

### Library: `<conio.h>`'s `videomode`; the far heap keeps the KERNAL's 80x50 screen

- `videomode(mode)` (cc65's): `VIDEOMODE_40x25`, `VIDEOMODE_80x25`, `VIDEOMODE_80x50` (also `VIDEOMODE_40COL` /
  `VIDEOMODE_80COL`) by the screen editor's ESC 4 / ESC 8 / ESC 5; the mode before, or `VIDEOMODE_ERROR`.
- The KERNAL keeps the 80x50 screen in bank 4 at `$40000`-`$41FFF`, which the far heap did not know: the first blocks
  `far_malloc` gave out in bank 4 overwrote it. `videomode(VIDEOMODE_80x50)` keeps that region from the far heap
  (`far_reserve`) and gives it back when the size changes again; and the far heap leaves out the 8 KB regions the
  KERNAL's masks (`$02A5`, `$02AB`, `$02AD`; bank 5's `$02AC`, `$02AE`, `$02AF`) show in use when a bank is first used
  (a program started in 80x50, BASIC's graphics screens). A program that calls only `videomode` links no far heap.

### cc45 / ca45 / al45: STQ sets N and Z from A (#865)

- On a MEGA65 STQ's `NEG NEG` prefix leaves N and Z set from A (the low byte), not unchanged as the Book's STQ entry
  and xemu then had it (xemu now does the same): measured, storing `$00000600` sets Z, `$00000080` N. In `<net.h>`'s assembly TCP a `sbcq` /
  `stq` / `beq` took every ACK whose difference had a low byte of `$00` or `$80`+ as old. The tools now model it:
  cc45's flag-restore pruning counts `stq` as setting N/Z, al45's `mega65-flag-stale` reports a branch on a
  comparison's N/Z after a `stq` (`php` / `stq` / `plp` keeps them), and ca45's tracked flags forget N/Z at a `stq`
  (C and V kept). `opcodes.md` lists it. Neither cc45's code (the library, the runtime and GCC torture tests in both
  conventions) nor the library's assembly branches on flags across a `stq`.

### ca45: a proc may not reuse a label's name (#864)

- `proc twice` after `twice: .res 4` (or before it) was accepted, and every use of the name took the proc's address:
  `lda twice` read the proc's code. In `<net.h>`'s assembly a BSS variable and a routine both named `__nt_ack` made
  the stack send RSTs and garbage flags and hit a BRK on a MEGA65. Now a `proc` named like a label, equate, `.const`,
  `.var` or another `proc` is an error, `duplicate symbol 'twice': proc 'twice' and a label of that name (line 3)`,
  and so is an equate or `.var` named like a proc; a label after a proc of its name already was ("Duplicate label").

### ca45 / library: `negq` warns, the library negates Q without it (#863)

- `negq` (`$42 $42 $42`) is a 32-bit negate only on newer MEGA65 cores (mega65-core #645). On older ones, as on a
  MEGA65 measured, those are three `NEG`s, which negate A alone; xemu runs them as a 32-bit negate, so the runtime
  tests passed. ca45 now assembles `negq` with a warning saying so; `neg.32` negates Q on every core.
- `clock()` (2^24 minus the KERNAL's frame counter) jumped back 255 frames whenever the counter's low byte was 0. On
  hardware that broke every `<net.h>` timeout (DHCP gave up early, the lease looked expired). `strtol` / `strtoul`
  and `scanf` gave wrong negative 32-bit values. All three now complement and add 1 (`clock` is 46 bytes).
- The mandelbrot example uses `neg.32 .q`. `opcodes.md`, `ca45.md` and the language server's opcode data say
  which cores have NEGQ.

### ca45: `#>(buf + N - 6)` and `#<(N + buf)` are relocated (#861, the related limit)

- A byte-selected immediate or `.byte` value naming the label and a constant name (`#>(buf + DNS_MAX - 6)`) was
  refused, "it holds the address of a label … in part": the check moved the selected byte, not the expression it is
  taken from. It now checks the expression under `<` / `>`. And the label no longer has to come first
  (`#>(N + buf - 6)`, `.byte <(N + buf)`, an `.extern` label too): it was taken from the first name in the parentheses.
  `2*buf` and `buf + buf` are still errors.

### ca45: an equate of a relocatable label keeps its relocation (#861)

- In `ca45 -c`, `AL = buf` took `buf`'s offset in its segment as a plain constant: `lda AL+12` was assembled without
  a relocation, and in base-page form when the offset was under 256 (`lda $0c`, the program's base page, not `buf`),
  with no error. It was not a matter of the order or the pass (the value is evaluated again as addresses settle): the
  equate's symbol never had a segment. Now an equate of a relocatable label plus or minus constants takes that
  label's segment, so its uses are relocated and absolute like the label's, before or after the label and through an
  equate of an equate (`C_MAC = CFG+16`). A constant difference (`end - buf`) stays a constant; any other relocatable
  value (`buf*2`, `-buf`, `buf+buf`) is an error, `'X = ...' can't be relocated`.
- The library's `___builtin_alloca = _alloca` (`alloca.s45`) was exported as an absolute 0: it is now `_alloca`'s address.

### cc45: a local declared twice in one block is an error (#859)

- `int x; int x;` (or `int x; char *x;`) in one block was accepted, the later declaration silently winning: in
  `net_tcp.c` that surfaced only as "Member 'state' not found in struct 'char'" on a later use. Now cc45 reports
  `redeclaration of 'x' (previous declaration at line N)` at the second (C11 6.7p3), for a block's declarations, a
  parameter declared again in the body's outermost block, and two in a `for`'s initializer. Declaring the name again
  in an inner block (shadowing), `extern` twice, and a `for` variable declared again in the loop's body (an inner
  scope, C11 6.8.5p5) are still allowed.

### Library: `<net.h>` in assembly; its rings kept by `net_init`; one Ethernet driver; `net_link`, `net_stats`, frame taps, `net_log`

- The network stack (`stdlib/net_*.c`) rewritten in assembly (`stdlib_asm/net_*.s45`): 12.8 KB of code against
  28.6 KB (TCP 5.0 KB against 12.0); the ZP convention in either library (`__fastcall__` in `<net.h>`). The socket
  table is parallel arrays (`__net_sk`: a field of socket *s* at `F + 4 * byte + s`).
- The sockets' rings are one block `net_init` keeps with `far_reserve`, `$4D000`-`$4FFFF`, socket *s*'s at
  `$4D000 + s * $C00`: no allocation per socket, and clear of the KERNAL's 80 x 50 screen in bank 4, which the far
  heap gave out before. `net_init` returns -1 `ENOMEM` when that block is taken already.
- One Ethernet driver: `<hw_io.h>`'s `hw_eth_*` (was `stdlib/hw_io.c`) and `<net.h>`'s are `stdlib_asm/net_drv.s45`
  (`__fastcall__`). Frames with a bad CRC, over 1518 bytes or under 14 are dropped and counted; a frame is cut to 1514
  bytes (the controller counts the CRC on hardware). New `hw_eth_mii_read(phy, reg)`: PHY registers by MII
  management, waited for and read until two reads agree (a MEGA65 returns one a bit out now and then).
- `net_init` waits for the link and autonegotiation (PHY register 1 bits 2 and 5; the link comes up once after the
  reset and drops again), so the first DHCP request is answered.
- New in `<net.h>`: `net_link()` (1 up, 0 down, -1 no PHY), `net_stats()` (frames in, dropped by cause, out, busy),
  frame taps (`net_tap_rx` / `net_tap_tx`: a program defines either and sees every frame), and `net_log(fmt, ...)` /
  `net_log_to(ip, port)` (a line as a UDP datagram, broadcast to port 6666 at first, as Linux's netconsole).
- Verified on a MEGA65 with the hardware tests in `src/test/hw/` (etherload; PC helper `net_hw_peer.py`): DHCP, DNS,
  UDP, TCP client and server; the diagnostics use the taps, the counters and `net_log`.

### Library: `<net.h>`'s TCP (#855, second part)

- **TCP** (`SOCK_STREAM`): `connect`, or `listen` (a backlog of up to 3) and `accept`; `send` / `recv` (0 at the end
  of the stream), `shutdown`, `closesocket` (a FIN after what is still to send; the slot comes back when the
  connection has closed). RFC 793's states; segments taken only within the window and in order, RSTs only at exactly
  the next sequence and SYNs on a connection answered with a challenge ACK (RFC 5961); random initial sequence
  numbers; the MSS option; a send ring in the far heap, sent again from the oldest unacknowledged byte after a timeout
  (1 s doubling to 8 s, the connection dropped after 6: `ETIMEDOUT`); the window advertised is the receive buffer's
  free room. TCP's code (about 12 KB) is linked only by a program that names `SOCK_STREAM`.
- New `errno` values: `ECONNREFUSED`, `ECONNRESET`, `EINPROGRESS` (a non-blocking `connect`), `EISCONN`, `EOPNOTSUPP`.

### Library: `<net.h>`, TCP/IP over the Ethernet port (#855, first part)

- **`<net.h>`**: a socket API (`socket`, `bind`, `connect`, `send` / `recv`, `sendto` / `recvfrom`, `closesocket`,
  `net_nonblock`; `NET_MAX_SOCKETS` 4) with UDP, and the stack under it: the controller (`net_init`), ARP, IPv4, ICMP
  echo, DHCP with lease renewal (`net_dhcp`; or `net_config`), DNS (`gethostbyname`), `net_poll`, `net_timeout`,
  `net_info`; `htons` & co., `inet_addr`, `inet_ntoa`. Socket buffers in the far heap. TCP is the next step.
- New `errno` values for sockets (`EAGAIN`, `ETIMEDOUT`, `EHOSTUNREACH`, ...), known to `strerror`.
- **Fix** (`<hw_io.h>`'s Ethernet): the reset waits 100 ms each way; `hw_eth_init` sets the filters (our address and
  broadcast, no bad CRCs, which also made the MAC read back wrong, no multicast); `hw_eth_send_packet` takes 14-1514
  bytes and pads odd lengths; `hw_eth_recv_packet` drops bad-CRC frames, keeps the interrupt enables and refuses a
  negative length.
### Library: `font_draw_tgi` (#656); the TGI drivers' `$D011` restore

- **`font_draw_tgi(f, x, y, s)`** in `<font.h>`: a string on the installed TGI screen, any driver, coverage levels in
  `font_ramp`'s colours, clipped to `font_clip` and the screen. With the bitplane drivers a glyph row's run is written
  into each plane's bytes at once; other drivers draw through `tgi_setpixel`.
- **Fix**: the full-colour and bitmap TGI drivers saved `$D011` at `tgi_init` and wrote it back at `tgi_done`, but
  `$D011` bit 7 reads the raster's bit 8: when `tgi_init` ran below line 255, `tgi_done` moved the raster compare past
  the KERNAL's line and its interrupt (keyboard, cursor, clock) stopped. Bit 7 is now cleared when saved.

### Library: `<mouse.h>` and `input_paddle` (#851)

- **`<mouse.h>`**: cc65's mouse API with a built-in driver for a 1351 mouse (or an Amiga mouse the MEGA65 reads as
  one) on port 1 or 2: install / uninstall, hide / show, box, move, buttons, position, info, ioctl. The position is
  updated from a handler chained into the KERNAL's IRQ vector (below `$4000`, put back at uninstall and exit) or, with
  `MOUSE_IOCTL_POLL`, by `mouse_poll()`. `mouse_def_callbacks` show an arrow on hardware sprite 0; a program's
  callbacks move its own pointer from `mouse_poll`.
- **`input_paddle(port, n)`** in `<input.h>`: a paddle's value (`$D620`-`$D623`).

### Library: the headers kept for the future removed (#850, closes #645)

- The 29 headers in `lib/include` whose contents were inside `#ifdef CC45_FUTURE` (the 16 `sprite_*.h`, `uart.h`,
  `lightpen.h`, `paddle_mouse.h`, `audio.h`, `simd.h`, `cache_opt.h`, `persistence.h`, `procedural_content.h`,
  `resource_manager.h`, `scripting.h`, `test_harness.h`, `ui.h`, `world.h`) and their sources (`lib/src/*.c`, never
  built; 10 of the sprite ones did not compile) are removed, with the two GoogleTest files that tested them. What is
  wanted of them has an issue: #756, #757, #847, #848, #849, #851.
- The stale `lib/stdlib/*.s` and `lib/stdlib_asm/*.s` (`strcspn`, `strdup`, `strlcpy`, `strnlen`, `strpbrk`, `strspn`,
  `strstr`, `uart`: never built, the C / `.s45` versions are the library's) are removed.
- `stdio.h` no longer declares a `fileno` function; `fileno(stream)` is the macro it always was.

### Library: bitplane screens for C (#656); `far_unreserve`

- **#656**: `<tgi.h>` drivers for the VIC-III's bitplanes: `mega65-bp320.tgi` (320x200, 256 colours),
  `mega65-bp640.tgi` (640x200, 16), `mega65-bp320i.tgi` (320x400 interlaced, 16), `mega65-bp640i.tgi` (640x400, 4);
  `tgi_ioctl(TGI_IOCTL_PLANES, &n)` before `tgi_init` sets fewer planes, `TGI_IOCTL_BASIC_SCREEN` gives the screen's
  number in BASIC's table; installed with `tgi_install` (`tgi_load_driver` does not name them: it links every driver
  it names). The planes are laid out as BASIC 65's graphics kernel lays them out (8 KB segments, even
  planes in bank 4, odd in bank 5) and the screen is entered in its screen table at `$1F00`, so a program part BASIC,
  part C sees one screen. The segments come from the far heap (`far_reserve`), given back at `tgi_uninstall`.
- **`far_unreserve(first, last)`** gives a `far_reserve` range back to the far heap; `far_reserve` now returns 2
  (not 1) when part of the range was allocated or kept already.

### cc45: `[[attribute]]` syntax (#803); `constexpr` variables (#804)

- **#803**: `[[...]]` attribute lists, rewritten by the parser to `_Noreturn` / `__attribute__((...))`: `noreturn`,
  `nodiscard`, `deprecated`, `maybe_unused`, `fallthrough`, `unsequenced`, `reproducible`, `gnu::x`, `cc45::x`; an
  unknown one warns. New effects (for the GCC forms too): `nodiscard` / `warn_unused_result` warn when a call's result
  is dropped, `deprecated` at each use (with its message), `maybe_unused` / `unused` silence the unused warning.
- **#804**: `constexpr` objects: the initializer must be a constant the type holds exactly (errors otherwise); a
  scalar's value is a constant in later constant expressions (array sizes, `case`, `_Static_assert`, enums,
  initializers) and its reads fold to it. Scoped as variables are.

### cc45: `using` type aliases (#798); `if` and `switch` with an initializer (#805)

- **#798**: `using Name = type-name;` declares the typedef it is the same as (`using fp = int (*)(int);` is
  `typedef int (*fp)(int);`), at file scope and in a block: scalars, pointers, function pointers and function types,
  arrays, structs (defined there too), far pointers, `typeof`. The parser rewrites the tokens to the typedef, the name
  where an abstract declarator's goes. `using` stays an identifier elsewhere.
- **#805**: `if (init; cond)`, `switch (init; value)` and C++'s `if (T x = e)`: the initializer's names in scope in
  the statement only (`{ init; if (cond) ... }`).
- **Fix**: a local declared in a block kept, after the block, the array dimensions (and pointed-to type) the
  IRBuilder records by name; a later block's local of the same name without them was taken as that array:
  `{ unsigned int r[2]; ... } { struct P *r = &a; r->y; }` read `r`'s own bytes, not `a.y`. A declaration now clears
  them first.

### cc45: pointer-to-volatile members (#840); stored values at global addresses and unread arguments (#841)

- **#840**: a struct whose member is a pointer to `volatile` (`volatile unsigned char *reg`) is no longer taken as
  `volatile` as a whole: its other members' stores are forwarded to the loads that follow (#825). The parser records a
  member as `volatile` only when the member itself is: no `*` and `volatile` in its type, or `volatile` after its last
  `*` (`char *volatile p`); a pointer a typedef made stays `volatile` when the typedef's type was.
- **#841**: a load of `g+o` takes what a store in the block wrote there, across stores into other globals and other
  bytes of the same one (new pass after `foldGlobalOffsetAccess`, where the addresses are known; not for a
  `volatile` global, not across an overlapping store, a store through a pointer, a call or asm). The issue's `p8`
  stores `#7` instead of reloading `a[l]`.
- **#841**: a direct ZP-convention call of a static function does not store an argument for a parameter the function
  never reads (one `-fconst-args` made a constant, or one not used); the other arguments keep their slots. The issue's
  `main`: `jsr _p8__p8` alone (20 bytes of argument stores before). `p8` with its caller: 70 → 42 bytes.
### Library: `mega65.h`'s VIC register bits (#842)

- **Fix**: five bit macros selected the wrong bit of their register (mega65-core's `iomap.txt`): `VIC3_ROME` is
  `$D030` bit 7 (`0x80`, was bit 6, `CROM9`, now `VIC3_CROM9`); `VIC4_SPRH640` is `$D054` bit 4 (`0x10`, was bit 6,
  VFAST). `VIC4_FCM` and `VIC4_MCM2` were `$D031` bits 2 and 1, H1280 and MONO, not full-colour or multicolour modes:
  removed, the bits are `VIC3_H1280` / `VIC3_MONO` (full-colour characters are `VIC4_FCLRLO` / `VIC4_FCLRHI` in
  `$D054`). `VIC4_VIC400` (`$D054` bit 4) removed: 400 lines are `VIC4_V400` in `$D031`. New `VIC4_VFAST` (`$D054` bit 6).
- **Fix**: `vic4_fast()` set only `$D031`'s FAST (3.5 MHz); it sets VFAST too, for the 40.5 MHz it promised, with the
  hot registers off meanwhile (as `hw_set_cpu_speed`). The comments of `VIC4_FAST`, `VIC3_PAL`, `VIC4_SMTH` and the
  header's usage example (it enabled H1280) are corrected.
- **Fix**: `vic4_unlock()` wrote the VIC-III knock (`$A5`, `$96`), which leaves the C65 I/O: the VIC-IV's registers
  (`$D040`-`$D07F`, so `$D054` and `$D05D`) hidden, until the next MEGA65 knock (xemu stopped on a dialog back at
  BASIC). It writes `$47`, `$53` (new `VIC4_KEY1` / `VIC4_KEY2`), the MEGA65 I/O crt0 sets.
- `src/test/check_reg_bits.py` (`make test`) checks each bit macro of `mega65.h`'s `$Dxxx` bit sections against the
  register map's field for that bit; `test_vic4_xemu.c` reads `vic4_fast()`'s bits back.

### cc45: compound assignment on signed variables in memory (#837)

- **Fix**: `x >>= n`, `x /= n`, `x %= n` and `x *= n` on a signed global, file static, static local, array element
  or struct member were unsigned operations (`lsr`, an unsigned division): the target's signedness came from what
  visiting it left behind, which a global's load never set. It is now the target's type (`x = x >> n`, locals and
  `*p >>= n` were right).
- **Fix**: an arithmetic shift of a byte (`asr i8`, from `gc >>= 1` of a `signed char`) was a 16-bit shift of the
  byte zero-extended: the sign lost. It is now `asr` on A (a variable count: the byte sign-extended first).

### cc45: store-to-load forwarding through pointers (#825); element addresses a constant apart (#824); constant variables and global addresses (#823)

- **#825**: CSE gives a load through a pointer the value a store in the same block just wrote to the same address,
  when nothing between may write memory (`a[l + 1] = a[l]` right after `a[l] = w` stores `w`; `s->b = v; return
  s->b`). Only through addresses into objects that are not `volatile`: a pointer parameter or local whose target type
  is not `volatile` (IRBuilder records them, `Function::plainPtrVregs`), a global or local, element addresses and
  pointer arithmetic on them; never through a cast constant, a pointer loaded from memory or a call's result. The
  parser now records `volatile` on struct members and typedefs (both were dropped; the constant folder's copy of a
  struct lost the member's too), so a struct with a `volatile` member is taken as `volatile` (its loads are never
  reused, also by #320's) and `typedef volatile unsigned char vu8; vu8 *p` is a pointer to `volatile`.
- **#824**: `&B[x + c]` with `&B[x + c']` computed in the block (a 16-bit index, `B` not a global) is that address
  plus `(c - c')` elements, and a row of a row (`&b[l + 20][l]`) the element of the other row plus 20 rows: each one
  constant from the element computed in full, which its access takes as the `y` of `(p),y`. The issue's `p8` (not
  static): 298 → 186 bytes, one multiply for `b`'s rows instead of two.
- **Fix**: CSE took two element addresses of the same base and index but different element sizes for one (`p[i] +
  ((int *)p)[i]` read the int at `&p[i]` of a char); the element size is now part of the key.
- **Fix**: a ZP-convention function's entry that copies its parameters through `__zp_args` (which uses Y) declared
  only its body's clobbers; a caller through that entry kept Y across the call (`sta ($32),y` with no `ldy`) once the
  body used no Y. Such functions now clobber A, X and Y.
- Forwarding (#825) leaves a read-modify-write alone (the address stored again later in the block: `__bit` flags'
  `tsb` / `trb`), as #320's load reuse does.
- **#823** (the rest): a variable assigned one constant before any read (`l = v + 5`, `v` a constant argument) is
  that constant at every read and is not stored; a load or store through a temp holding a global's address and
  pointers made from it by adding constants is absolute (`sta _A1+18`). The issue's `p8` with its constant arguments:
  259 → 70 bytes with its caller, only absolute stores left.
- Tests: `test_store_forward_ptr_xemu.c` (a pointer parameter, a local pointer, `p->field`; not across a store
  through another pointer, a call, a narrower load, a pointer changed between), `test_elem_offset_ptr_xemu.c`
  (`p[i ± c]`, rows of a 2D array, a struct member's array, the index changed between, elements of 1, 2 and 5
  bytes, a char and an int element through one pointer), both conventions; `test_optimizations.sh`: forwarding and
  its `volatile` cases (`volatile T *`, a `volatile` typedef, a struct with a `volatile` member, a cast address,
  another pointer), `p8`'s sizes and its absolute stores.

### cc45: a function defined after its caller is inlined (#822); a static function's constant arguments (#823)

- **#822**: a small function was inlined only when its definition came before the call, so in the common layout
  (prototypes first, `main`, then the definitions; c-bench-64's Dhrystone) nothing was. IRBuilder now builds such a
  function before the function that calls it (callees of callees first), so it is an inline candidate when the call
  is built, under the same rules (size, recursion, `#pragma weak`, `optimize(off)`, …); the module's functions keep
  their source order. Only when nothing but function declarations lies between the two: an object, a pragma or a
  type between them would be missing from the callee's build, which then stays in order (and is called).
- **#823**: a new IR pass, `-fconst-args` (on from `-O1`): a parameter of a `static` function (its address never
  taken) that every call passes the same constant for, an integer or a global's address, and that the body never
  assigns or takes the address of, is that constant in the body; the passes after fold it (Dhrystone's
  `Proc_8(Arr_1_Glob, Arr_2_Glob, …)`: the element addresses from the globals). The issue's `p8` is 259 bytes for
  294.
- Tests: `test_inline_later_xemu.c` (a callee after its caller, a chain in reverse order, a static local, `#pragma
  weak`, mutual recursion, a global between), `test_const_arg_spec_xemu.c` (pointer and integer constants, a
  parameter another call passes something else for, an address-taken function, a parameter assigned or whose address
  is taken, recursion, a non-static function), both conventions; sizes in `test_optimizations.sh`.

### ca45: a load that only re-sets N/Z is dropped (#821)

- cc45's loop tests reloaded a counter only to set Z, right after the instruction that changed it had set N and Z
  from the same byte: `dec $30 / lda $30 / bne`, `dex / txa / bne`. ca45 now drops such a load of a base-page byte
  (or a transfer) when the register it loads is not read after it on any path and every path into it already has
  N / Z from that byte or register (a forward analysis in Pass 2b: what the flags were last set from, through stores
  of that value; at a label, what all its paths agree on). The entry path of a rotated loop counts too: `lda #8 /
  sta $30 / bra @test` has the flags of `$30` already, and so has `ldx #8 / bra`. Not for an absolute address (an
  I/O register is read again), after `inw` / `dew` (Z of the word), or at a label anything but branches refers to.
  The count-down loops `for (j = 8; j; j--)` and `do … while (--c)` end in `dex / bne` and `dec $30 / bne`.
- **`stq` sets N and Z** (an existing error in ca45's flag tracking, found by this): `stq` is `neg / neg / sta`, and
  its prefix sets N and Z from A (as xemu runs it: after `ldz #$80` / `stq`, `bmi` is not taken). ca45 took it as
  leaving the flags alone, and its `quad` pass merged `sta / stx / sty / stz` into `stq` before a `bmi` that read the
  flags of the load before them (a `long`'s sign test, once its `tza` reload went). It merges stores only when the
  flags before them are not read after, and its flag tracking and `nzLiveAfter` count `stq` as setting them
  (`test_stq_flags.s45`).
- Tests: `test_flag_reload.s45` in `test_assembler.sh` (removed, and kept: the register read after, a path with
  another value's flags, `inw`, an I/O address), `test_flag_reload_xemu.c` (both conventions).

### cc45: signed char comparisons on the bytes (#826); bit 7 / bit 6 and sign tests branch on N / V (#820)

- **#826**: a relational comparison of two `signed char`s (or one and a constant in -128..127) sign-extended both
  sides to 16 bits and compared as words: 73 bytes for the function `if (a <= b) n = 1;`, 56 per iteration for the loop test of
  `for (c = 'A'; c <= b; ++c)`. The IR now compares the bytes (type narrowing, as it already did for zero-extended
  ones), and the code is `sec / sbc / bvs / eor #$80 / asl` (C = not less from N xor V; `<=` / `>` with the operands
  swapped): 29 bytes for the example's whole function, 11 for the loop test. A sign extension of a byte no longer loads X twice
  (`ldx #0` before `sxt.8`), and a byte loaded from a global and used only as a byte gets no `ldx #0`.
- **#820**: `x & 0x80` as a condition (`if`, `!= 0`, `== 0`) is `lda x / bmi` (or `bpl`), not `and #$80 / beq`: A
  keeps the byte, so ca45 can drop its reloads; `x & 0x40` is `bit x / bvs` when the byte is in memory. A `signed
  char` against 0 is the load and `bmi` / `bpl` (`lda c / bpl`, 5 bytes: 11 for the whole function `if ((signed char)c < 0) m = 1;`, 25 before), and a
  signed `int` / `long` against 0 branches on its top byte's N (no `eor #$80 / asl`). A branch on a byte compared
  with 0 branches on the byte, and a compare or bit test followed by a branch through NOPs is fused with it.
  c-bench-64's `crc8` inner loop is `txa / bpl / asl / eor #$1d / tax`.
- **ca45**: a `bra` to an `rts` that a conditional branch skips (`bmi @t / bra @e / @t: …`) is left to branch
  inversion (`bpl @e`, 2 bytes saved) instead of becoming an `rts` (`jump-rts`, 1 byte): `if ((signed char)c < 0)
  m = 1;` is `lda c / bpl + / lda #1 / sta m / + rts`, 11 bytes.
  ca45's redundant-load pass also removes a load just before a label (it kept them: a label is reached by other
  paths, which the load is not on); together the library's code is 0.8 % smaller.
- **Loop rotation miscompile (existing, found by these changes)**: with a loop's test at the bottom, a value the
  test loads and the body reuses (`m_n[k]` in `while (i + 1 < m_n[k]) { … m_n[k]--; }`) reaches the body round the
  back-edge; its base-page bytes were live only from the body's read on, so a value loaded at the top of the body
  took them, and `m_n[k]--` wrote that back. A value read in a loop before it is first written there is now live over
  the whole loop (`VRegAllocator::extendLiveRangesAcrossLoops`). It showed with `-frotate-loops`, or wherever the size
  trial kept the rotation: `test_far_malloc_xemu.c`'s random test once ca45's code was smaller rotated;
  `test_rotate_backedge_xemu.c`.
- Tests: `test_schar_cmp_xemu.c` and `test_bit7_branch_xemu.c` (both conventions), sizes in `test_optimizations.sh`. The ca45 rule: `test_assembler.sh`.

### cc45 / cp45: C23 literals and keywords: `0b` constants (#801), digit separators (#802), `static_assert` (#800), `bool` / `true` / `false` / `nullptr` (#799)

- **`0b` / `0B` binary constants** (#801), with the integer suffixes, typed as hexadecimal ones are; a digit other
  than 0 or 1 is an error (`invalid digit '2' in binary constant`).
- **Digit separators** (#802): a `'` between two digits of an integer or floating constant is skipped (`1'000`,
  `0xFF'FF`, `0b1010'0101`); one at the start or end, doubled, or next to the prefix, the radix point, the exponent
  or a suffix is an error (`include/DigitSeparator.hpp`, shared by cc45 and cp45).
- **cp45**: the same constants in `#if` (with the same errors); the `'` of `1'000` no longer starts a character
  constant (pp-numbers, comment stripping, scans of macro arguments); `true` is 1 in `#if`.
- **`static_assert`** (#800) is `_Static_assert`; the message is optional for both (the error then names the
  condition); also among a struct's members.
- **`bool`, `true`, `false`, `nullptr`** (#799) are keywords: `bool` is `_Bool`, `true` / `false` are `(_Bool)1` /
  `(_Bool)0`, `nullptr` is `(void *)0`, converted to any pointer or `_Bool`, to an integer only with a cast (an error
  otherwise: initializer, assignment, argument, return). `<stdbool.h>`'s macros name the keywords, each under
  `#ifndef`.
- Tests: `test_c23_syntax_xemu.c` (both conventions), `test_c23_syntax.sh` (the errors) in `make test`. Docs:
  `cc45.md` (constants, grammar), `cp45.md`, `stdlib.md`.

### cc45: a function defined with `extern` is a definition (#832)

- `extern int f(int a){…}` lost its body: the parser made every `extern` function a prototype, so no code was
  emitted, the object had no `_f` and a program calling it failed to link (`undefined symbol '_f'`; with `-c`, no
  diagnostic at all). `extern` on a definition is redundant in C (C11 6.2.2p5, 6.9.1): it is now an ordinary
  definition, on every declarator form (a pointer or function-pointer return, K&R). gnu89's `extern inline` body is
  still only for inlining, the plain definition that follows being the function; that now holds on the declarator
  forms that emitted both bodies before.

### cc45: conflicting function declarations and redefinitions are errors (#806)

- Two definitions of one function (`int f(int a){…}` then `int f(char *s){…}`) were not caught: cc45 warned about
  an unused parameter and ca45 then failed on duplicate labels (`_f__ar`, `_f:_f__sac`). Now cc45 reports an error at
  the later one, naming the earlier one's line, as #287 does for objects:
  - `conflicting types for 'f': '…', was '…'`: a file-scope declaration or definition whose return type, number of
    parameters, `...`, or a parameter's type (base type, signedness, pointer level, the pointee's `const`, a function
    pointer) differs from an earlier one;
  - `redefinition of 'f'`: a second body of the same type.
- Still accepted: a declaration without a parameter list (`int f();`, a K&R definition) beside a prototype, `int a[]`
  for `int *a`, and gnu89's `extern inline` body followed by the definition. Struct methods (overloaded operators)
  and nested functions are not checked. An earlier declaration in another file (a header) is named by file and line.
- The library's headers now give the standard functions C's types, which programs declaring them themselves (the GCC
  torture tests) conflicted with under `-fsigned-default`, where a plain `int` is signed: `size_t` for the lengths
  and counts of `strlen`, `strnlen`, `strspn`, `strcspn`, `strncpy`, `strncmp`, `strncat`, `memcpy`, `memmove`,
  `memset`, `memcmp`, `memchr` (`<string.h>`, which now includes `<stddef.h>`), `qsort`, `bsearch` (`<stdlib.h>`),
  `snprintf`, `vsnprintf` (`<stdio.h>`), and the library's definitions to match. In cc45's default mode nothing
  changes (a plain `int` is unsigned); the library is built signed, so `memchr`, `strnlen` and `vsnprintf` now take
  a count or size of 32768 or more as one (they returned at once, as for a negative one).
- **`<cbm.h>`'s `static` `cbm_open(void)` and `cbm_close(char)` are removed**: their types conflict with `<stdio.h>`'s
  `cbm_open(device, filename, type)` / `cbm_close(fd)`, so a file including both headers (documented as "the
  `cbm.h` versions win") is now an error. The KERNAL's OPEN and CLOSE are `cbm_k_open()` (0, or the KERNAL's status)
  and `cbm_k_close(lfn)`; the two headers can be included together. Code calling `cbm_open()` / `cbm_close(lfn)`
  from `<cbm.h>` changes to those.

### ca45: transfers and loads the loop registers left; TailDedup and local labels (#827)

- Pass 2b drops an `ldax #v` whose A, X and flags are all dead (`dead-ldax`: what is left once its stores are
  dropped), a dead `txa` / `tya` / `tza`, a transfer undoing the one before it (`tza; taz`), and a `txa` whose A
  nothing reads after an `inx` / `dex` / `ldx` set its N / Z (`dex; txa; bne` → `dex; bne`; `redundant-transfer`).
  The library 98 bytes smaller (`c45.lib`; `c45_stack.lib` 84).
- TailDedup compared operands as written: two procs ending `bne @l` / `rts`, each `@l` its own proc's, were one tail,
  so the second's loop ran the first's body. An operand naming a local label now matches only the same label.
- Tests: `test_assembler.sh` (loop-register procs 8, 10 and 11; tails naming local labels).

### A loop's byte values kept in X, Y or Z (#827)

- cc45 finds each innermost natural loop with no call or inline asm (`ir::naturalLoops`, dominator-based: a rotated
  loop's header is its test) and names its byte values in the register pool, counters first (`.loop_vars N, $30, …`),
  tagging each block with its loop (`.loop N`). ca45's new `LoopRegs` pass (after Pass 2b), once the loop's code
  exists, keeps each in the register the loop leaves alone and nothing reads after it: `lda b` → `txa`, `sta b` →
  `tax`, `inc b` → `inx`, an index `ldy b` dropped when every `,y` read finds Y holding b. Loaded at the loop's entries
  where the loop reads it (`ld<R> #v` when just set from a constant; Z by `taz`, `lda b` / `taz`, or with `pha` / `pla`
  only when A is live), stored at the exits (once at an exit target only the loop reaches); a `tya` where A holds Y
  already is dropped, so a rotated loop stays rotated in cc45's size trial.
- c-bench-64: `crc8` 2.30 s → 1.84 s (−20%, 8 bytes smaller), `aes256` 43.4 s → 42.9 s (57 bytes smaller); the other
  nine unchanged. The library 215 bytes smaller (39 objects smaller, one 8 bytes larger); on at `-Os` too.
- `-fno-loop-registers` (ca45 `-PNoLoopRegs`), `CC45_NO_LOOP_REGS=1`, `CA45_NO_LOOP_REGS=1`.
- ca45's dead base-page stores (Pass 1h): a table of the object's own segment indexed (`sta _buf,y`: its value an offset
  in DATA until linked) and a load into the registers (`ldax #_tab`) no longer count as reads of the pool, so stores
  before them are dropped too.
- `src/bench/run_bench.py --work DIR`: a relative directory works (xemu runs in the output directory; every run timed
  out).
- Tests: `test_loop_regs_xemu.c` (both conventions), `test_assembler.sh` (ten procs; dead stores in an object).

### A static-allocation parameter has one slot, not two (#791)

- Every parameter of a static-allocation function whose vreg was in memory got, beside its `_f__param_<name>`
  slot, a `_f__local_<n>` slot for its vreg that nothing named (every access to a parameter goes to
  `_f__param_<name>`). No longer emitted, in either convention. The library's SAC storage (`cc45.sacsize`, summed):
  stack convention 7,789 → 6,422 bytes (−18%; 9,426 before #790), ZP convention 6,827 → 6,476 (−5%); the examples'
  3,952 → 3,372 and 3,424 → 3,374.
  Test: `src/test/test_alloc_report.sh`.

### Where each variable is placed, and why: `cc45 -Ralloc`, ln45 `-M` (#248); SAC slot sharing works again (#790)

- `cc45 -Ralloc`: for each function, static allocation or a stack frame (and why), its convention, the frame, static
  and base-page bytes; each parameter, local and temporary with where it is (A/X, X/Y/Z, the ZP parameter block, the
  register pool with the IR instructions it is live over, the base-page block, a static slot and the variables
  sharing its bytes, a frame offset) and why (address taken, volatile, an array, a loop counter, used where the
  caller put it, kept across calls…). On stderr; with `-S` also as `; alloc:` comments. The object is the same.
- ln45 `-M`: a **Static Allocation** section, each static-allocation function's block with the functions sharing
  its bytes in the SAC overlay or why it has its own (`active at the same time as …`, `--no-sac-overlay`, an object
  whose static storage stays in place); under each base-page block's line, the functions sharing its bytes. The
  existing **Base Page** lines are unchanged.
- **Fixed (#790)**: SAC slot sharing (#324) had shared nothing since 2026-10-21: every slot was named outside its
  function by its base-page plan record (`cc45.zc.<slot>`, #304) and its debug record (`.dbg_var`, #202), which kept
  it; and in the stack convention the entry thunk's argument list after `jsr __sac_args` counted as data in the
  code, making every slot live. Programs' static blocks are smaller again (the test's `chain` 23 → 9 bytes).
- Found: #791 (a stack-convention parameter also gets an unused `_f__local_<n>` slot).
- Tests: `bin/test_validation alloc` (SacSlotShare and VRegAllocator on their own), `src/test/test_alloc_report.sh`
  (the report, the same object with and without it, the map's sections, sharing happening at all).

### Fixes to v1.5.0 (wrong code; the internal 1.5.1, never released)

From `release/1.5.1`.

### Block-scope statics of the same name in one function are separate variables (#828)

- Two `static` locals of the same name in different blocks of one function (a table per `case`) were one symbol,
  `__f__local_g`, the last initializer winning: every letter of a font drawn as the last. The second is now
  `__f__local_g__2`, then `__3`, … (a name already taken, as by a static named `g__2`, skipped).
- Tests: `test_block_statics_xemu.c` (both conventions).

### ca45: TailDedup and local labels

- TailDedup compared operands as written: two procs ending `bne @l` / `rts`, each `@l` its own proc's, were one tail,
  so the second's loop ran the first's body. An operand naming a local label now matches only the same label, in
  the exact and the suffix match; a tail branching to a global label is still shared (found with #827).
- Test: `test_assembler.sh` (tails naming local labels).

### Division fixes: signed 16-bit `%` (#794), 32-bit division by 1 (#795); ca45 TailDedup and data (#796)

- **#794**: signed 16-bit `%` (ca45 `mod.s16`, the library's `__mods16`) subtracted the high bytes before the low
  ones, losing the borrow: the high byte of the remainder was one too high whenever the low byte borrowed
  (`256 % 255` gave `$0101`, `-32768 % 32767` gave `$FEFF`). Now the low byte first (+4 bytes).
- **#795**: the MEGA65's hardware divider (Goldschmidt iterations, `fast_divide.vhdl`; xemu models it bit for bit)
  returns one less than the quotient for a divisor of 1 and a dividend over `$88000000` (every dividend checked
  against xemu's model); other divisors give the truncated quotient. `0xFFFFFFFFUL / 1` was `0xFFFFFFFE` and `% 1` was 1; `div.32`, `mod.32`, `div.s32` and
  `mod.s32` now take the dividend as the quotient when the divisor is 1 (a constant divisor of 1 reads the
  dividend directly). `__divu32` +25 bytes, `__divs32` +18, `__mods32` +11, `__modu32` +6.
- **#796**: ca45's tail deduplication compared only the instructions of two procs' tails, skipping the directives
  among them, so tails differing only in data (`jsr enter` / `.word code_f` vs `.word code_g`: an argument list the
  routine reads from its return address) were merged and one proc ran with the other's data. A directive that
  places bytes (`.byte`, `.word`, `.res`, `.align`…) now ends a tail.
- Tests: `test_divmod_sweep_xemu.c` (`/` and `%` at 16 and 32 bits, signed and unsigned, over tables of values,
  against a shift-and-subtract division in C), `test_taildedup_data.s45` (`test_assembler.sh`).

## [v1.5.0] - 2026-11-24

### `__builtin_trap()` ends the program (#761); `fopen` of names starting with `_`, `$` or `#` (#785)

- `__builtin_trap()` compiled to nothing: the program went on past it (and `<stdlib.h>` declares it `_Noreturn`, so
  what followed could be dropped). It is now a call of the library's `___builtin_trap`, which ends the program as
  `abort()` does (exit status `$FFFE`) without a user's `abort()` or the `atexit` handlers; no header needed. Test
  `test_builtin_trap_xemu.c` (both conventions).
- `fopen(name, "r")` of a missing file whose name starts with `_` (PETSCII ←) succeeded and read the directory of
  scratched files: the DOS takes a first `_` as that, `$` as the directory and `#` as a buffer (`dos.src`'s `open`).
  `fopen` now gives every name without a `:` the drive number (`0:NAME,S,R`, `0:NAME,S,A`, as `@0:NAME,S,W`
  already had), so such a name is a file's. `test_dosfile_xemu.c` [6].

### Disk files: DOS commands, `remove()` / `rename()`, REL files that work (#762, #763, #764, #783)

- `cbm_delete`, `cbm_rename` and `cbm_format` send their DOS commands (`S0:`, `R0:new=0:old`, `N0:name,id`) on the
  command channel instead of returning -1 (#762). `cbm_delete` succeeds only when a file was scratched; `cbm_rename`
  refuses a name that exists (the MEGA65's DOS would make a second file of the name).
- `<stdio.h>`'s `remove()` and `rename()` (#763), on unit 8, with `errno` `ENOENT`, `EEXIST`, `EACCES`, `EIO` (new;
  `strerror` knows them).
- REL files (#783): `cbm_rel_*` never created, positioned or read a REL file — the open lacked `,L,<size>` and records
  were "positioned" by writing into the file. Rewritten as CBM DOS has it: `name,L,<size>`, `P` on the command channel
  before each record, the record count found at open (less the empty records the DOS adds a block at a time).
  `cbm_rel_delete` empties a record (the DOS's `$FF`).
- `cbm_rel_truncate` changes the file on the disk (#764): the records kept are copied into a new REL file, which
  replaces the old one.
- Tests: `test_dosfile_xemu.c`, `test_relfile_xemu.c` (both conventions, scratch D81s). Found on the way: #785
  (`fopen` of a missing file whose name starts with `_` succeeds; fixed, above).

### al45: user-written rules (#765)

- An `asm_rules` entry of `.cc45-lint.yml` with a `pattern:` is a rule of the project's own: an id (not
  `mega65-`: a project prefix), a message, a severity and the instructions to look for, one after another in a
  straight line, a list of steps (`- "lda #0"`, `- "sta {dst}"`) or one string, `pattern: "inc {x}; inc {x}"`.
- Mnemonics with globs (`ld*`, `*`) and alternatives (`asl|lsr`); operands by their text as written, without
  spaces or case: `*` any text, `{name}` a capture, the same text where it comes again, and in the message.
- Reported as the built-in rules are: text / JSON / SARIF, `NOLINT(id)`, `overrides:`, `--severity=`,
  `--checks=` / `--disable=`, `--list-rules`, `--explain`.
- A malformed rule (a `mega65-` id, no message, a bad step or capture, an unknown key) is an error naming the
  file and line. cl45 has none: it leaves `asm_rules`' to al45; `c_checks.pattern` is an error.
- Test: `src/test-resources/al45/patterns/` in `test_al45.sh`; docs `doc/bin/al45.md`, `doc/architecture/lint.md`.

### objdump45: binary diff mode -D (#766)

- `objdump45 -D A B` compares two objects, two PRGs or two binaries (two of a kind; a `.prg` and a `.o45` are an
  error). Objects and PRGs with symbols (an object's exports; a PRG's `-m` maps, `<prog>.map`, `<prog>.dbg`) are
  compared symbol by symbol, each from its own start: the symbols whose bytes or relocations differ, with the
  instructions that differ of both side by side (data as hex); without symbols, by address.
- An object's relocations are part of the diff: another type or target at the same offset (an import resolved to
  another symbol) is a difference even with equal bytes. The symbols that moved, those only in one file and an
  object's imports only in one are listed; a summary line ends it.
- Exit status as `cmp`'s: 0 identical, 1 different, 2 an error (was 0 for any comparison). `--json` writes the
  comparison as one object (`doc/bin/objdump45.md#binary-diff--d`). The TODO in `objdump45_main.cpp` is gone.

### Housekeeping: the TODO scan; ROADMAP.md deprecated

- `cbm_rel_insert` is removed: it wrote the record without shifting the others, which is `cbm_rel_write` (any record
  number; past the end it extends the file). `cbm_rel_truncate` changes only the handle's record count — the
  truncation still needs to be flushed to the disk (#764); documented so.
- `cbm_delete` / `cbm_rename` / `cbm_format` are documented as not implemented yet (#762).
- basic45: `DMODE`'s thickness is documented (kept, not used, as in BASIC 65's ROM).
- ROADMAP.md is deprecated in favour of the GitHub milestones; its open items are issues (#767-#782, milestone
  `Future`). New for v1.5: #761-#766.
- Removed: `src/main/IRCodeGen.cpp.backup`, two `.c.bak` files in `lib/stdlib`, `doc/ref/run_mmemu_test.sh`; dead
  stubs in live code (ca45's `__striped` field passes, which never found an array; `CompressionHelper::compress` /
  `decompress`, never called; O45Writer's content-flag record, which no tool wrote and no reader read).

### Fixes: functions returning function pointers, asm tail calls into C, `cc45 -S -o -` (#752, #753, #754)

- cc45: a function returning a function pointer written without a typedef, `void (*f(int))(void);`, was compiled
  as a variable `f` (a prototype), or rejected (a definition), and its parameters were dropped. Both are functions
  now; the result can be called at once, `f(3)()` (#752). Test: `test_fnret_fnptr_xemu.c`.
- ln45: a hand-written ZP-convention routine calling a stack-convention C function with arguments got no bridge
  when the call was its last instruction: ca45's tail-call pass made `jsr` + `rts` a `jmp`, and ln45 took a
  hand-written `JMP` for a continuation. A `JMP` into a function cc45 compiled is bridged now (#753). Test:
  `test_asm_calls_c_xemu.c` (a tail call, a call with work after it, long arguments).
- cc45: `-S -o -` writes the assembly to standard output, as `-E -o -` does, instead of a file named `-`. An
  object or a program to `-o -` is an error (#754).

### TGI: bitmap and text-screen drivers, `tgi_copyrect`, `tgi_toggle_case`; `<rrb.h>`; the graphics framework removed (#645)

- TGI's generic drivers (mode `$40`): a driver gives its own install, init, done, clear and set / get pixel. Lines,
  glyphs, bars, ellipses, pattern fills and `tgi_copyrect` are drawn through them (`stdlib_asm/tgi_gen.s45`,
  `stdlib/tgi_gendraw.c`). The existing drivers keep their own fast paths and link none of it.
- `mega65-hires.tgi` (320x200, two colours an 8x8 cell) and `mega65-mcm.tgi` (160x200, four a 4x8 cell): the VIC-II
  bitmap modes on the VIC-IV, in a 16 KB block of bank 4 or 5. Bitmap text uses the font saved before the bitmap
  took the character pointer.
- `mega65-text-40x25.tgi` (80x50 pixels) and `mega65-text-80x50.tgi` (160x100): the KERNAL's text screen, set by
  the screen editor (ESC 4 / ESC 5).
  - A pixel is a quarter of a cell, drawn with the 16 PETSCII block characters.
  - `tgi_outtext` writes characters into the cells, so text and block graphics mix.
  - `tgi_done` puts the screen's size and character set back.
  - `tgi_toggle_case()` switches the character set (CHR$(14) / CHR$(142)); the block characters are in both.
- `tgi_copyrect(x1, y1, x2, y2, dx, dy)`: copies a rectangle on any driver, overlap-safe.
- `<rrb.h>`: 16-bit character rows, GOTOX tokens (with transparency and the row mask), DBLRR, cell addresses.
- The seven `graphics*.h` future headers, their 18 `lib/src` sources and 18 tests no driver ran are removed (29
  future headers are left). The software-sprite manager and the particle emitters are #756 and #757.
- Tests: `test_tgi_modes_xemu.c`, `test_rrb_xemu.c` (both conventions).

### Three more future headers: the audio mixer, I/O, peripherals; joystick-port detection in `<input.h>` (#645)

- `<hw_audio_mixer.h>` (`stdlib/hw_audio_mixer.c`): the SIDs' volumes, pan, mute, fades and crossfades on the
  MEGA65's audio mixer (`$D6F4`/`$D6F5`). The mixer has the SIDs as two inputs, so SIDs 1-2 and 3-4 share volumes.
- `<hw_io.h>` (`stdlib/hw_io.c`, `stdlib_asm/hw_hyper.s45`):
  - SD card sectors, read and written (`unsigned long` sector numbers; sector 0 refused). The sector buffer is
    selected in `$D689` around each copy.
  - The F011 floppy, by CBM track and sector.
  - Ethernet frames.
  - The RTC.
  - The hypervisor's DOS calls (`setname`, `loadfile`, any trap).
- `<hw_peripherals.h>` (`stdlib/hw_peripherals.c`): CPU speed get/set (1, 2, 3.5, 40 MHz), the model, debug output
  through the hypervisor's serial trap, the cycle counter, `hw_sleep`, system information (chip and attic RAM).
  Breakpoints (the serial monitor's only) and the battery level (no battery) report "not available".
- `<input.h>`: `input_joyport_detect` (empty / joystick / 1351 / Amiga mouse / paddles, from the port's lines),
  `input_set_mouse_mode` (`$D61B`) and `input_joyport_name`, moved here from `hw_peripherals.h`.
- 36 future headers are left. Tests: `test_hw_audio_mixer_xemu.c`, `test_hw_peripherals_xemu.c` and
  `test_hw_io_xemu.c` (a scratch SD card image), in both conventions.

### Five of the future headers implemented: raster interrupts, scrolling, version, events, pools (#645)

- `<hw_raster.h>` (assembly, `stdlib_asm/hw_raster.s45`): the library's raster interrupt handler in the KERNAL's
  vector (put back at exit), a sorted table of lines: the KERNAL's own (255, `hw_raster_set_line` moves it; its
  handler still runs once a frame, so the keyboard and `clock()` go on) and up to 8 of the program's, each an
  `__interrupt` function (`hw_raster_set_isr`, entered as the CPU would) or a plain `void f(int line, void *user)`
  (`hw_raster_set_callback`, called from the library's own `__interrupt` handler: ln45 then wants the callbacks to
  have stack frames). Also the line, waits, `in_vblank`, the frame count, disable / enable. The handler is in the
  `init` segment, below the `$4000`-`$7FFF` the float routines map the ROM over. The future header's
  `hw_raster_in_hblank` and `hw_raster_get_cycle` (no hardware behind them) are not there.
- `<hw_scroll.h>` (assembly, `stdlib_asm/hw_scroll.s45`): the text screen scrolled by the VIC-IV from the screen as
  `hw_scroll_init` finds it: coarse by the screen and colour pointers (row × LINESTEP + column, the hardware
  multiplier), fine by the text position (2 a pixel, 1 at H640 / V400); smooth moves (`hw_scroll_to`,
  `hw_scroll_update`: the hardware divider), the state, reset. Parallax (nothing to drive in text mode) is not there.
- `<mega65_version.h>` (`stdlib/mega65_version.c`): the model ID (`$D629`: MEGA65 R1-R6, MEGAphone, Nexys,
  QMtech, Wukong, simulation, emulator), the FPGA design's date (`$D630`/`$D631`) and firmware ID (`$D632`-`$D635`),
  names, a printed line. The future header read `$D07C` (a VIC-IV register) and had feature flags every core has.
- `<event_system.h>` (`stdlib/event_system.c`): publish / subscribe with a deferred queue, allocated per system (the
  old source's static tables needed about 150 KB); callbacks may subscribe, unsubscribe and publish.
- `<mem_pool.h>` (`stdlib/mem_pool.c`): fixed-size object pools (O(1), checked frees), linear arenas (aligned,
  save / restore) and a pool per type id.
- Their headers are no longer inside `#ifdef CC45_FUTURE` (39 such headers are left); the old `lib/src` sources are
  gone. Tests: `test_hw_raster_xemu.c`, `test_hw_scroll_xemu.c`, `test_mega65_version_xemu.c`,
  `test_event_system_xemu.c`, `test_mem_pool_xemu.c` (both conventions).

### `sizeof` of a string literal in constant expressions; `putc` and `getc` (#749, #750)

- cc45: `sizeof "lit"` inside a larger integer constant expression is one: `static char a[10 - sizeof "abc"];`,
  `sizeof("abc") + 1`, an enum value, `_Static_assert`, a case label (Rogue's `NUMCOLS - sizeof "--More--"`). Only
  a bare `sizeof "abc"`, an initializer and a block-scope array took it; the rest were "not a constant expression"
  (the parser's evaluator had no size for a string literal). Its size is its bytes and the terminator, 16-bit each
  for `L"..."` (#749). Test: `test_sizeof_string_xemu.c`.
- `<stdio.h>`: `getc` and `putc` (C11 7.21.7.5, 7.21.7.7), macros for `fgetc` / `fputc` and functions too
  (`stdlib/putc_getc.c`, linked only for their address or after `#undef`); they were not declared (#750). Test:
  `test_stdin_scanf_xemu.c`.

### Tests: a program that never ran or never returned no longer passes; the library's untested functions

- The runtime tests that pass on an exit status of 0 (`test_xemu.sh`'s return-from-main tests and
  `src/test-resources/stdlib/`, 170 runs; every GCC torture test, `run_gte_all.sh`) also check that the program ran:
  0 is what xemu's memory holds at boot, so a program that never started (crt0 skipped, as with #741's init
  segment) passed. crt0's `jsr main` leaves its return address at the top of the 16-bit stack, `$BFF0`-`$BFFF`;
  a status of 0 with that area clear is a failure ("never ran").
- `test_xemu.sh`: a run that times out (never back at `READY.`) fails, also when its results were written; it was
  accepted. Two tests ended that way: `test_basic_compile13_xemu.bas` left its graphics screen open (`SCREEN
  CLOSE` now), and `test_basic_compile4_xemu.bas` interpreted kept a channel after a trapped `INPUT#` error
  (`DCLOSE` now). A test that stays in its own loop by design is named in `XEMU_TIMEOUT_OK`.
- `<cbm.h>`: the `cbm_k_*` functions are the MEGA65 KERNAL's routines under cc65's names, each a call with its
  arguments in the registers the routine takes, doing what the MEGA65's KERNAL does (as the header now says); their
  tests check them against the KERNAL. `cbm_k_settim()` passes its value in Q (A the low byte, X, Y, Z the high byte):
  it left Z as it was, which the MEGA65's SETTIM reads as the tenths (its time of day is packed BCD, A seconds, X
  minutes, Y hours, Z tenths: `0xTTHHMMSS`, what its RDTIM returns in Q, not the C64's jiffies).
- New tests for library functions no test called: `test_cbmk_xemu.c` (`cbm_k_settim` read back by RDTIM, the channel and serial bus
  wrappers `cbm_k_ckout` / `bsout` / `basin` / `clrch` / `listen` / `second` / `ciout` / `unlsn` / `talk` / `tksa` /
  `acptr` / `untlk`, `cbm_k_save`, `cbm_k_clall`, `cbm_k_udtim`: the STOP key into `$91`, `cbm_k_scnkey`: the STOP column and
  Shift+C=; the MEGA65's UDTIM has no jiffy clock and its SCNKEY fills no buffer), `test_stdin_scanf_xemu.c`
  (`scanf` / `vscanf` from the keyboard, `vsscanf`, `fflush`), `test_far_attic_hook_xemu.c` (`far_attic_hook` after
  `far_attic_init`); and checks added for `vcscanf`, `tgi_outtext`, `tgi_settextdir`, `tgi_setaspectratio`,
  `tune_return`, `tune_digi_volume`, `tune_queue_far`, `sid_set_note`, `sid_write_chip`,
  `midi_synth_set_instrument`, `joy_unload` and `sprite_bg_collisions`.

### crt0_mega65: the 40 MHz init works when linked by name (#741)

- `crt0_mega65.o45` / `crt0_mega65_zp.o45` (a strong `_init_features`) are used by naming the object with the
  program, before or after the library (`ln45 -basic -o prog.prg crt0_mega65_zp.o45 main.o45 c45.lib`,
  `cc45 ... -Wl,<lib dir>/crt0_mega65_zp.o45`). Their copies in the archives are never pulled in (crt0's weak
  `_init_features` is already there), which stays so: ln45's library rules are unchanged.
- Linked that way the program did not run: the routine was in the `init` sub-segment, which ln45 places first, where
  the BASIC stub's `SYS` jumps, so it ran in crt0's place and returned to BASIC. It is in the code now.
- It sets 40 MHz as BASIC 65's `SPEED` does: FAST (`$D031` bit 6) and VFAST (`$D054` bit 6), the other bits kept,
  the VIC-IV hot registers off around it (it wrote `$40` to `$D054`: VFAST only, the register's other bits cleared).
- ln45 no longer warns "overrides the library's" for a name a linked object defines weakly (crt0's
  `_init_features`), so linking the object (or a program's own `init_features()`) is quiet.
- Test: `test_mega65_init_xemu.c` (both conventions).

### Messages, help text and comments from the November documentation check (#730, #731, #732, #737, #738, #742, #743)

- ca45: a message already naming its file and line is no longer wrapped or prefixed again (`Error parsing
  instruction 'nop': n.s45:1:1: error: ...`, `t.s45: t.s45:2:1: error: ...`); a directive outside a proc
  (`.zp_uses`, `.reg_clobbers`, ...) is one error, its arguments no longer `Unknown instruction` too (#730).
- ca45 `--help=opt`: `-O1`, `-O2` and `-O3` run the same passes, as the help now says (#731).
- ln45 `-v`: each `unused global symbol` warning once; they were printed again when the link resolves symbols a
  second time (base-page blocks, SAC overlay) (#732).
- disk45: `convert` to a read-only format is refused before any file is copied (it warned for each file, "disk full?",
  then failed); `add` shows the name it stored, noting one cut to 16 characters (#737).
- deploy45 `u64 --dry-run` prints the host as the request uses it: no doubled `http://`, no `//` (#738).
- `<cbm.h>`: `cbm_rdtim()` returns the MEGA65's time of day as `unsigned long` `0xHHMMSSTT`, packed BCD (RDTIM: Y
  hours, X minutes, A seconds, Z tenths); it returned an `int` of hours and minutes, described as the C64's jiffy
  clock (#742).
- examples: `unit_convert`'s header no longer claims `sscanf`; `sprite_demo`'s comment gives sprite 6 as the bird and
  7 as the sun, as the code has them (#743).

### Output defaults, options and messages from the November documentation check (#723, #726, #729, #736, #739, #740)

- cc45 / cp45 without `-o` (#726): cp45 prints the preprocessed text to standard output (also with `-o -`), as
  `cpp`; `cc45 -E` writes it to `a.out` (`-o -`: standard output); both went to `<input>.prg`. A program built without `-o` is `a.prg` (was
  `<input>.prg`); `-c` and `-S` keep `<input>.o45` / `<input>.s45`.
- cc45 / cp45: `-D NAME[=V]` with a space is `-DNAME[=V]`; it defined an empty name and took `NAME` as the input file;
  a `-D` without a name is an error (#723).
- ca45: an unknown option is an error (`ca45: error: unknown option '-bogus' (ca45 --help)`), and so is a second
  input file; both were taken as the input file's name, the last one winning, silently (#729). al45 still warns.
- disk45 `dump` with no track shows the format's header sector: 1/1 on a CMD native partition, 76/20 on D90 / D60
  (was sector 0 of the header track, the boot block there) (#736).
- basic45 `--format`: `for` / `next` and `do` / `loop` count anywhere in a line, as `:`-separated statements
  (`print i : next` closes the `for` above; `next j, i` two) (#739).
- asmCvt45: `-o -` is standard output (one input); a `;` / `#` comment after a `.asmCvt45rc` value is no longer part
  of it (#740).

### Bugs from the November documentation check (#721, #722, #724, #727, #728, #733, #734, #735, #740)

- cc45: a call's argument count is checked against a prototype (`too many arguments to 'f': 3 given, 2 expected`,
  `too few ...`; `f(void)` takes none); `()` declarations, K&R definitions and a variadic function's extra arguments
  are not checked (#721). Two test programs that declared `printf(char *s)` and passed it more now say `...`.
- cp45: a `#pragma` (or `_Pragma`) in a skipped `#if` group is ignored (#724).
- cc45: no more unused 4-byte `<fn>__struct_buf` before every `long`-returning function (#727): 4 bytes less code
  per such function (`src/test-resources/overlay/`'s overlay `a` is 438 bytes, was 442).
- disk45: `add`'s `-s` / `-b` / `--track` and `dump` / `edit`'s track and sector take `$` / `0x` hex like the other
  numbers, and a bad one is an error; they were read with `atoi`, hex silently 0 (#735).
- objdump45 `-D`: files of different lengths are no longer reported identical; the bytes past the shorter file's end
  count as differences (#733).
- Bad option values are errors, not aborts (uncaught `std::stoul` / `std::stoi`): cc45 `--prg-base` (now also takes
  `$3000`, #722), ca45 `-D<name>=<value>` (#728), objdump45 `-b` (#734), asmCvt45's `.asmCvt45rc` `default_threads`
  (a warning, #740). objdump45's help and the `.o45` reader's errors no longer offer `.o65` input (#734).

### Documentation: every page checked against the tools again (November)

- `doc/bin/`, `doc/architecture/`, `doc/guide/`, `doc/examples/` and `doc/README.md` checked against the source and the
  tools' behaviour (option lists, messages, sample output re-run, xemu where it runs): about 280 lines changed in 37
  pages. Among them:
  - cc45 / cp45: the `-D` spelling, exit codes, crt0's `__zp_init` / `__ovl_init`, `--ram-top` / `--stack-page`, the
    predefined type macros' values;
  - ca45: flat-binary segment placement as it is now; ln45: the linker-defined overlay symbols, a real overlay map;
  - optimizations.md: `-O3` differs from `-O2`, `QuadMove`; ir.md: recent IR fields; lib45.md: `OPT_SECTREF`,
    `OPT_IPO_HINTS`, `cc45.unpackfmt.*`;
  - basic45: BASIC 65's error names, the number reader (`basic_fin.s45`), the heap / stack layout, size figures;
  - disk45: help and version flags, which numbers are decimal, the default disk names, `copy -r`;
  - stdlib.md: basic45's run-time members; stdcbm.md: `cbm_rdtim` returns the time of day in BCD;
  - the guides, the examples' descriptions and evolve.md's current-state statements (and a part for 2026-08 to 2026-11).
- The bugs found are issues #721-#743.

### ca45 / ln45: a .zar block without its import or its size (#716)

- `.zar start, len` relocated the procedure's base-page operands only when the file also declared
  `.extern <proc>__zar`; without it they stayed as written, with no relocation and no message. The `.zar` now
  declares the import itself.
- Without the `cc45.zarsize.<proc>` export ln45 defined `<proc>__zar` but reserved no bytes for it, so other blocks
  could take them, silently. ca45 `-c` now warns ("the .zar block of '_fill' has no size: export it …"), and ln45 too
  ("'_fill__zar' (in zar.o45): no cc45.zarsize._fill gives the size of its base-page block …"). cc45's output has
  both and is unchanged.

### ca45: a flat binary's segments at their addresses (#715)

- In a flat binary each segment, in segment order, went at its address only when that was past what had been
  written so far, else straight after it, where its labels did not point, with no error (`.segmentOrder data, code`
  with code at `$1000` and data at `$1100`: the code at `$1102`, `start` still `$1000`); a `.segment` statement could
  add stray zero bytes. Each segment's bytes now go at their own addresses (the file starts at the lowest address
  written, gaps are zeros); segments over the same addresses are an error ("flat binary: segment 'data' at
  $1002-$1002 overlaps segment 'code' at $1000-$1002"); a segment with no `.org` of its own is written after the
  others, as before. Objects (`-c`) are unchanged.

### ca45: the base-page warning for jmp / jsr through a page-0 pointer (#714)

- `jmp ($xx)`, `jmp ($xx,x)`, `jsr ($xx)` and `jsr ($xx,x)` read their pointer at absolute `$00xx`, ignoring the base
  page register, without a warning. ca45 now warns as for `ldz $xx` ("'jmp ($40)' has no base-page mode: its pointer
  is read at absolute $0040, which ignores the base page register"), and al45's `mega65-no-bp-mode` reports it. An
  address written with its leading zeros (`jmp ($0040)`, `phw $0040`) stays absolute on purpose, without a warning;
  the docs that listed `phw $00xx` as warned about now say `phw $xx`. troubleshooting.md shows the new warning.

### asmCvt45 --validate: labels found wherever they are; --stats with --validate (#713)

- `--validate` counted a label only when it was alone on its line (`name:`), so a correct ca65 → acme conversion of
  `native_ca65.s65` reported Labels `1/12` and `✗ LOSSY`. It now compares the labels of the parsed source with those
  of the round-tripped text parsed again (a label before an instruction counts; a name defined in two scopes counts
  twice): `12/12`, `✓ LOSSLESS`. A label the target renames (KickAssembler's `main__loop` for `@loop`) is still
  reported as not preserved.
- `--stats --validate` printed only the statistics; it now prints both, the `--stats` blocks first.

### cc45: typeof keeps a global's signedness, and is taken wherever a type is (#707)

- `typeof(g)` of a file-scope `signed char g` was unsigned: the `signed` taken before the declaration was parsed was
  not in the type `typeof` reads (a local, or a `signed int` global by chance, kept it). Every file-scope variable's
  type is now recorded with its signedness.
- `typeof` is taken at file scope, in a cast, in a `for` statement's declaration and as a function's result, as well
  as in a declaration inside a function; `typeof(T *)` keeps the pointer; `typeof(&x)`, `typeof(*p)`, `typeof(p[i])`
  and `typeof((T)e)` give their types (other expressions are still `int`). Runtime test `test_typeof_xemu.c`.

### al45, cl45, af45: what is ignored is said (#708)

- al45 warns about an option it does not know, as cl45 does, and goes on: *"al45: warning: unknown option '--foo'
  ignored"* (it took the argument as the input file's name, so `--foo` or `--option=...` went unnoticed).
- `.cc45-lint.yml` (the shared core, `Config::apply`): an option name no tool reads, a `mega65-stack-frame-limit`
  that is not a whole number, a rule id neither linter has (`overrides`, `asm_rules`) and a glob matching no rule
  (`c_checks.enabled`) are warnings naming the file, the line and the key, the rest of the file applied:
  *"cl45: warning: ./.cc45-lint.yml:3: options: mega65-stack-frame-limit: '1k' is not a number; 256 is used"* (the
  default is then used, where `1k` was read as 1 and `big` as 256 without a word). So are `--severity=` /
  `--disable=` / `--checks=` naming no rule, and af45's `--option=` with an unknown option (a configuration's
  warnings once, however many files af45 formats). The exit status does not change.
- One file serves both linters, so the rule ids and options checked against are al45's and cl45's together: the
  rules' registration (from `AsmLint.cpp`, `AsmLintFlow.cpp`, `AsmStyle.cpp`, `CLint.cpp`) is in
  `src/main/LintRules.cpp`, in `lib45-common` with the core (`lint::knownRules()`, `lint::knownOptions()`).
- Tests in `test_al45.sh`, `test_cl45.sh`, `test_af45.sh` and the `lint` validation category; al45.md, cl45.md,
  af45.md and lint.md describe the warnings.

### ln45: overlay messages and map lines no longer cut off (#709)

- "code overlays: the program ends at $X, above the overlay region ..." came out cut at 159 characters ("... or
  shrink the sta"); it is whole now, and names the region's range and what its size is: `above the overlay region
  $AE00-$AFB9 (the largest overlay's 442 bytes, placed below the stack's share): move more code into overlays or
  shrink the stack's share (--stack-size)` (mapped: `in the window MAP points at $6000-$7FFF`, without the stack
  advice, which does not move the window).
- The other messages and `-M` map lines built in fixed-size buffers are built as strings (`strprintf`): a symbol
  line with a long object path, a section, overlay or file name were cut too.

### Far memory: signed comparison results (#710)

- `far_cmp`, `far_diff`, `far_strcmp` and the far `strcmp__*` / `memcmp__*` forms of `<far_string.h>` are declared
  `signed int` (headers and library): in cc45's default mode a plain `int` is unsigned, so `far_cmp(a, b) < 0`
  never held. `test_far_ops_xemu.c` and `test_far_string_xemu.c` (now compiled in the default mode) check the signs.
- `far_ops.h`'s comments: `far_add` / `far_sub` work on the linear address and carry into the next bank, and
  `far_diff` works across banks (they said "stays in same bank" / "must be same bank"); `far_memcpy_smart` /
  `far_memcpy_stream` are `far_memcpy`. The behaviour is unchanged.

### basic45 --convert=tsbneo: the header names TSBneo (#711)

- The comment a `--convert=tsbneo` conversion starts with said "converted from Simons' BASIC (C64) by basic45
  --convert=simons"; it is now "converted from TSBneo (C64) by basic45 --convert=tsbneo". `test_basic45.sh` checks
  each dialect's header (basic7, basic35, simons, tsbneo, basic8); basic45.md's TSBneo listing shows the new one.

### dbg45: `list` stops at the file's last line (#712)

- **Fixed: `list` near the end of a file printed lines past its last one** (lines 18 and 19 of a 17-line `sum.c`,
  blank): the listing ends at the file's last line; a source file dbg45 cannot read is now `error: cannot read the
  source file` instead of empty lines. Test: `test_dbg45.sh` lists near the end of `t.c`.

### Documentation: what the audit found missing (#644)

- New pages for a new user (#701): [troubleshooting](doc/guide/troubleshooting.md) (each symptom reproduced, its
  messages checked by `test_guides.py`), a [glossary](doc/guide/glossary.md), [editors and IDEs](doc/guide/ide.md)
  (the language server, the VS Code extension, the `cc45` debug type) and [CONTRIBUTING.md](CONTRIBUTING.md);
  README: libca45, the install table as `make install` writes it, a shorter "Design" section.
- cc45 (#702): every optimization-catalog switch; `-O3` also turns off `-ffloat-copy-call`; `-floop-idioms`; the
  environment variables (options underneath, debugging ones of every tool); examples of `__regparm`, `__fastcall__`,
  `__dma_copy`/`__dma_fill`, inheritance, GCC vectors, the two-pass `-fzp-plan` build, a `__bank` program,
  `-Roptir`/`-Rcodegen`; the BNF's declarations and the extension expressions.
- ca45 / al45 / cl45 (#703): worked examples of `.segmentOrder`, `.zpsym`/`.zar`, `.bptop`, `.split`/`.keep`/`.ref`;
  a finding per lint rule and `--suggest-clobbers`; all seven `options:` keys. calling-conventions.md: the base-page
  wrappers, `__rom_call`, `__jsr`, the indirect-call markers (§10), `__far`/`__bank` call paths (§11). ir.md:
  `far_load`, `near_load`, `vec_bin`, `trampoline`.
- ln45 / objdump45 / ar45 (#704): maps of `__far`, `__bank`, two-bank and attic overlays; `--section`,
  `--gc-inputs`/`--print-gc`, `ln45 -g` with dbg45; objdump45 `-g`, "Link sections", `--tree`; the remaining
  ln45 and ar45 messages, ln45's exit status and summary lines.
- stdlib.md (#705): `far_ops.h`, `far_string.h`, `tgi.h` and `bitset.h` function by function; usage examples
  (containers, far / attic memory, tgi, conio full colour, sprites, seam, fonts, tunes, serial, file I/O), all
  run in xemu.
- basic45, dbg45, deploy45, disk45, pack45, font45, tune45, asmCvt45, CONFIGURATION, DOCKER (#706): output from
  real runs (dbg45 session and DAP exchange, `deploy45 --dry-run`, `disk45 diff`/`edit`/mounts, tune45 loops and
  samples, font45 colour fonts and `font_load`, asmCvt45 `--stats`/`--validate`), explicit `-O2` in the Docker
  examples.
- Problems found on the way, documented as they behave: #707-#716.
### Getting-started tutorials (#694, #695, #696)

- `doc/guide/`: [C with cc45](doc/guide/getting-started-c.md) (a first program; xemu, a D81, a MEGA65; several
  files and a Makefile; what differs from other C compilers; `<mega65.h>` / `<conio.h>`; a dbg45 session; cl45),
  [BASIC with basic45](doc/guide/getting-started-basic45.md) (labels, long names, block `IF`, procedures, the
  preprocessor; `--list`, `--decompile`, `--disk`, `--convert`; `--compile` and its speed; `--link`) and
  [the other tools](doc/guide/getting-started-tools.md) (ca45, ln45, ar45, nm45, objdump45, al45, af45, disk45,
  pack45, font45, tune45, asmCvt45, deploy45, and a program using several of them together); linked from
  README.md and doc/README.md.
- `src/test/test_guides.py` (a step of `make test`) runs the pages as written: HTML comments mark the files to
  write, the commands to run (each must succeed and print the output shown) and the programs to run in xemu
  (their screens checked); `doc/guide/README.md` describes them. `check_docs.py` allows `doc/guide/`.

### basic45 --compile: LOG10, LOG2, HASBIT, RDISK and RSPRSYS (#693)

- The five functions BASIC 65 has that `--compile` still rejected are compiled, as b65.src computes them:
  `LOG10` / `LOG2` are `LOG` times the ROM's own constants (the same five bytes); `HASBIT(address, bit)` reads the
  byte as `PEEK` does (-1 or 0; a bit over 7 is ?ILLEGAL QUANTITY); `RSPRSYS(0)` the sprites' hires mode
  (`$D054` bit 4).
- `RDISK(0)` is the KERNAL's end minus start address of the last load, read as the ROM reads it: a signed 16-bit
  number (32768 bytes and more are negative) and only the argument's low byte checked (`RDISK(256)` is
  `RDISK(0)`); a compiled `BSAVE` leaves them as the KERNAL's SAVE does (`RDISK(0)` 0). `RDISK(1)` / `RDISK(2)`
  are the KERNAL's device and secondary address.
- Test `test_basic_compile_fns_xemu.bas` (compiled only: xemu's ROM, V920413, lacks all but `LOG10`; the expected
  logarithms are the interpreter's).

### Examples: no linker warning, every example documented (#643)

- The starter examples (`hello_world`, `hello_linked`, `multi_module`), `unit_convert` and the four `stdlib/`
  checks passed the stack convention's `crt0.o45` to ln45 with the ZP library, so each build warned that it
  overrides the library's `__bp_rom` / `__bp_prog`: they link the library's own startup code now, as the other
  examples do (no warnings).
- `examples/README.md` lists keyboard_viewer, sample_player, fonts, overlays, mapped_overlays and far_functions.
- `drums`, `overlays`, `mapped_overlays` and `far_functions` have screenshots (`capture_screens.py`, which now
  also takes the two examples disks' menus); `drums` is on the demos disk.
- `stdlib/math_h` is built by `make -C examples` (with `-O2`); its checks are in doc/examples' table.
- Each example's folder has a short README (what it shows, its `make` targets, a link to doc/examples).
- far_functions' title no longer prints `__far` (PETSCII has no underscore: it showed as two arrows).

### al45 style rules and the af45 formatter (#611)

- **al45** `mega65-style-*` (off by default; `--checks='mega65-style-*'` or by id in `.cc45-lint.yml`), from the
  source text: `-whitespace` (tabs, trailing spaces, a final newline), `-label` (labels and constants at column 1),
  `-indent` (instructions after `mega65-style-instruction-column` spaces, 4; directives there or at column 1, or
  lined up in a table), `-operand` (one space, or `mega65-style-operand-column`), `-comment` (`;` comments; trailing
  ones at `mega65-style-comment-column`, 28, or two spaces after longer code), `-label-name`, `-local-name`,
  `-constant-name` (regular expressions; exported names are not constants). An option that is not a column or a
  regular expression is an error.
- **af45**, a link to ca45: lays a file out as the rules describe, whitespace only (the bytes assembled do not
  change), idempotent; to standard output, `-w` in place, `--check` (exit status 1), `-o`, `--config`, `--option`.
- The defaults are the library's layout. Its trailing comments were at column 25 or 29: 29 has room for the code
  of 99% of its commented lines (25: 94%). af45 changed 1577 lines of 89 library files (trailing comments moved from column 25, and
  the 29 with one space before them, whitespace only); all 159 objects are byte-identical. `make lint-lib` runs the
  style rules.
- Tests: `test_af45.sh` (`src/test-resources/af45/messy.s45`: its findings, its formatted text, the same bytes
  assembled, idempotence, the options, naming, NOLINT, errors; the library formatted).

### Code overlays: a smaller resident runtime (#689)

- The runtime is split: `ovl.s45` (calls, copying, state) and, only when needed, `ovl_load.s45` (the files'
  loader and `__rom_call`), `ovl_map.s45` (mapped overlays), `ovl_jmp.s45` (`setjmp`). The return stack is
  written by ln45 after the stubs. A return-stack overflow or a missing file ends the program through crt0's
  `__abort` (exit status `$FFFE`), not `abort()` (no `raise`).
- **ln45 `--overlay-no-load`**: the program loads the overlay files itself (no loader, no `__ovl_file`); not with
  `--pack-overlays` or an attic RAM store. **`--overlay-depth=N`**: the return stack's depth (1-255, default 32,
  4 bytes each). basic45 passes both through.
- A `basic45 --link` program with one copied overlay: 2708 bytes of bank 0 before, 2286 now, 2165 with
  `--overlay-depth=2`, 1564 with `--overlay-no-load` too.
- Tests: `test_basic45_ovlnl_xemu.bas` (its own `BLOAD`; as is and `--compile`), the overlay test overflowing
  `--overlay-depth=8` (exit status `$FFFE`), and the options' errors (`test_xemu.sh`).

### Code overlays for basic45 --link programs; ln45 --overlay-region (#685)

- **basic45** passes ln45's overlay options to the `--link` (and `--compile`) build: `--overlay-store`,
  `--overlay-staging`, `--overlay-name`, `--overlay-region`, `--pack-overlays`, `--overlay-fast-stubs`. The overlay
  files go next to the output (`.ov1`, …, `.ovd`), and with `--disk` onto the disk under the name the program loads
  them by. Without `--link` or `--compile` the options are an error.
- **ln45 `--overlay-region=ADDR-END` / `ADDR+SIZE`**: copied overlays run at `ADDR`, an address or a symbol the
  program defines (`_mod_area+6280`: found by a first link), instead of below the stack. The heap and stack stay as
  they are; a region smaller than the largest overlay, outside bank 0, or with mapped overlays (`--overlay-map`,
  `__far`) is an error.
- Tests: `test_basic45_ovl_xemu.bas` (an overlay kept in bank 4, run in the program's own array, loaded again
  after the program reuses it; as is and `--compile`), and a region too small (`test_xemu.sh`).

### basic45: compiled procs: array parameters, read and written in place (#683)

- `proc f(a(), n) compiled` / `proc g(b%()) compiled` take the interpreted program's array: `call f(x(), 21)`
  passes `POINTER(x(0))`, and the compiled proc reads and writes the elements where BASIC keeps them (bank 1,
  through 28-bit addresses; integers high byte first there), no copy. One dimension, floats and `%` integers. The
  array's header is checked at the proc's entry (`?TYPE MISMATCH`, `?BAD SUBSCRIPT` for more than one dimension),
  and with `--checks` each index. An argument of another type, a string array, an array parameter of an ordinary
  proc, from one compiled proc to another, or with `--compile` are errors.
- Library: `basic_mixed.s45`'s `__bas_xbase`, `__bas_xgetf` / `__bas_xgeti`, `__bas_xputf` / `__bas_xputi`.
- Tests: `test_basic45_mixarr_xemu.bas` (as is, `--minify`), `test_basic45.sh` (the errors).

### basic45: compiled procs: strings, calls between them, jumps reported (#680, #681, #682)

- **Strings** (#680): `proc f(s$) compiled` takes a string (its characters copied from BASIC's string space by
  its descriptor's `POINTER`), and `call f(x) to v$` takes a string result: written into the characters of a
  255-character `ZBUF$` the call keeps (BASIC's string space untouched), then `v$ = LEFT$(ZBUF$, n)`. A string
  for a number's caller, or the other way, is `?TYPE MISMATCH`. `return "text"` in any proc goes through `ZRET$`.
- **Calls between compiled procs** (#681): `call g(x) to v` in a compiled proc is a `GOSUB` inside their program;
  `return <expr>` there is that `GOSUB`'s return (the compiler counts the `GOSUB`s open, `__bas_pdep`), at the
  top it goes back to BASIC. Recursion as BASIC's (global variables). Calling an interpreted proc is an error.
- **Jumps** (#682): a `GOTO`, `GOSUB`, `ON`, `THEN` / `ELSE`, `TRAP`, `RESTORE` or `RESUME` from a compiled proc
  to a label outside it is an error at its line, naming the label (another compiled proc's: "call it").
- Library: `basic_mixed.s45`'s `__bas_vgets` / `__bas_vputs` (strings by `POINTER`; the length back in X).
- Tests: `test_basic45_mixed_xemu.bas` (14 checks, as is, `--minify`, `--compile`), `test_basic45.sh`.

### pack45 --best: never longer than the greedy stream

- `--best`'s parse counted a literal block's header byte once a run of literals, but a block holds at most 64
  bytes: on literal-heavy data (random bytes) it chose for the wrong costs and could come out a byte or so longer
  than the greedy stream, failing `make test`'s "pack45 round trips" now and then (its input is random). The parse
  now weighs a block of 1 to 64 literals at each position, the format's costs exactly, so it is never longer than
  the greedy one (cc45's 3 MB binary: 997 bytes shorter than before; the same time).
- Test: `src/test-resources/pack45/best_literals.bin`, an input the old parse lost on, in the round trips.
### basic45: compiled procs in an interpreted program (#577)

- **`proc name(a, b%) compiled`** … `endproc`: the proc is machine code (`--compile`'s code generator), the rest of
  the program stays BASIC 65 for the interpreter. `call name(x, y) to v` calls it: the arguments assigned to the
  parameters, then one `WPOKE` of the result's and the parameters' `POINTER`s and the proc's number, and a `SYS`;
  the compiled proc reads its parameters through those addresses (floats, `%` integers; copies) and writes its
  result (`return <expr>`; `endproc`: 0) into `v` (a float, `%` or array element). The compiled procs are one
  program, linked after the BASIC program as `--link` links C (`-O`, `--speed`, `--checks`, `--asm` apply).
- A run-time error in a compiled proc prints BASIC's message and ends the program (`TRAP` does not catch it:
  BASIC 65 cannot raise an error by number). Not yet: strings, calls from a compiled proc, jumps out of it.
- **`return <expr>` and `call ... to v` in any proc**: an interpreted proc's result through `ZRET` (0 when it
  ends without one). With `--compile`, a compiled proc is an ordinary one.
- Library: `stdlib_asm/basic_mixed.s45` (`__bas_vget`, `__bas_vputf`, `__bas_vputi`: a variable by its
  `POINTER`); `__bas_error` leaves out ` IN line` in a compiled proc (`__bas_mixon`, weak, 1 in its thunk file).
- The validator counts `IMPORT`'s names and `POINTER(v)` as assigning (no "read but never assigned" for them);
  `IMPORT` without a file name takes no disk parameters.
- Tests: `test_basic45_mixed_xemu.bas` (as is, `--minify`, `--compile`), `test_basic45.sh` (the errors).

### basic45: --link-align=N, where the linked C code starts

- `--link-align=N` (a power of 2 from 1 to 32768): the `--link` code is linked at the first multiple of `N` after the
  BASIC program instead of the first page boundary. The default stays 256; `1` puts it right after the program,
  saving up to 255 bytes of bank 0. Nothing in the code needs a page boundary (ln45 aligns the base page block
  itself). Not used with `--compile`, whose program and code are linked together.
- Test: `test_basic45_link_xemu.bas` also built with `--link-align=1` (`test_xemu.sh`).

### cc45: (unsigned long)x << k lost the high byte (#676)

- The byte-move shift (#550) puts the source's bytes at their byte offset in the destination. When the source was
  staged at the destination's own low byte (an int loaded through a pointer index, `tab[s[3]]`), they were copied
  upward lowest byte first: the high byte was overwritten before it was read (`-O2`:
  `(unsigned long)tab[s[3]] * 64` gave `$0D0D00` for `$1234`). They are now copied highest byte first when the
  source lies below where it goes, lowest first when above, as before.
- Test: `test_shl_widen_xemu.c` (shifts 1-15 of an int and a byte through a pointer index, a parameter index, the
  result added to a base).

### unpack(): UNPACK_ERROR for a stream no decoder takes (#666)

- `unpack()` / `unpack_to()` return **`UNPACK_ERROR`** (`<unpack.h>`, `0xFFFFFFFFUL`, the same as `<limits.h>`'s
  `ULONG_MAX`) instead of 0 for a stream no linked decoder takes: an unknown format byte, a format whose decoder is
  not linked, a format 2 header the decoder cannot take. 0 was not distinctive: a stream of no bytes writes 0.
  Nothing is written, as before.
- `load_unpack()` returns `UNPACK_ERROR` for such a stream (`load_error` `LOAD_NOT_PACKED`, as before), 0 when the
  load fails (`load_error` says why). `font_load` takes `UNPACK_ERROR` (and 0) as a failure; the overlay loader's
  streams are always format 1, whose decoder it links.
- Tests: `test_unpack_xemu.c`, `test_unpack2_xemu.c`, `test_unpack2only_xemu.c` and `test_load_far_xemu.c` expect
  `UNPACK_ERROR` where they expected 0, and check that a real stream's count is not it.

### cl45 / ln45: a pack45 stream unpacked without its format's decoder (#666)

- **cl45 `mega65-unpack-format`** (warning, cc45 profile): in the file with `main()`, a stream whose format byte is
  visible unpacked with no decoder of that format named: format 2 without `UNPACK_FORMAT2;`, format 1 without
  `UNPACK_FORMAT1;` under `UNPACK_EXPLICIT_FORMATS`. Visible: an array initialized in the file (`#embed` too) given
  to `unpack()` / `unpack_to()`, or `load_unpack()` of a literal name whose file is beside the source or in an `-I`
  directory (its format byte after the load address). A stream of no known format is not guessed. Files without
  `main()` are left to ln45, since the decoder may be named in any one file.
- **ln45**: cc45 records those streams in the object (`cc45.unpackfmt.<format>.<line>.<file in hex>`); ln45 warns
  for each whose decoder no linked object defines: `ln45: warning: format 2 stream unpacked at foo.c:12, but the
  program links no format 2 decoder (UNPACK_FORMAT2; ...)`. A decoder linked that no stream needs is not reported
  (`load_unpack`'s names are often known only at run time).
- Tests: three cl45 fixtures (warnings, a NOLINT, `#embed`, a literal file name, a file without `main()`), and two
  two-file links in `test_pack45_image.sh` (a warning without `UNPACK_FORMAT2`, none with it).

### pack45 / unpack(): format 2, images in up to 16 colours (#666)

- **`pack45 --image`** codes an image as format 2: each pixel's rank (its colour's place in an order of the colours,
  dark to light) minus a prediction (the pixel above, or the one to its left; both are tried and the smaller kept,
  `--predict` to choose), in a canonical Huffman code of at most 8 bits. texture_demo's delta coding, with the order
  table in the stream. It reads a PNG (or BMP, GIF, …: font45's stb_image) or raw 4-bit pixels (`--width W`); with
  `--palette FILE` an image's colours are found in the palette and ordered by it, without one they are numbered 0 up
  dark to light (printed, and written by `--palette-out`). It prints the stream's size beside format 1's, and the
  in-place offset as for format 1.
- **The stream** unpacks to `h` rows of `w / 2` bytes (`w` even, at most 256), 4 bits a pixel, the left one the low
  nibble, each the pixel's palette entry. Header: format 2, the destination, `w / 2`, `h`, `N`, the prediction, the
  order, the `N` code lengths (`include/Pack45.hpp`, `doc/bin/pack45.md`). It unpacks in place (a row is written once
  its codes are read).
- **Each format's decoder is chosen**: `lib/stdlib_asm/unpack.s45` (104 bytes) is now the dispatch on the format
  byte, and each decoder a member of its own, linked when the program names it at file scope, once:
  `UNPACK_FORMAT1;` (`unpack1.s45`, 315 bytes and 5 of BSS: the format 1 decoder as it was) and `UNPACK_FORMAT2;`
  (`unpack2.s45`, 581 bytes and 952 of BSS: two 256-entry lookup tables, a row of ranks and one of bytes; a code a
  pixel by one lookup, a row at a time by DMA; `UNPACK_IMAGES;` is the same). Without its decoder `unpack()` /
  `unpack_to()` / `load_unpack()` return `UNPACK_ERROR` for a stream (weak defaults; see above). A program that names none gets format 1 as
  before: `<unpack.h>` names it, and `<load.h>` now includes `<unpack.h>`, unless the program defines
  `UNPACK_EXPLICIT_FORMATS` first (in every file, or `-DUNPACK_EXPLICIT_FORMATS`). A program of format 2 streams
  alone is then 315 bytes smaller than with both decoders; one of format 1 alone carries 419 bytes of unpacking, 20
  more than before. `font_load` and the overlay loader of `ln45 --pack-overlays` (`ovl_unpack.s45`) link format 1
  themselves; `load.c` links none. pack45 `--image` prints the reminder. Assembly that calls `___unpack` names
  the decoders it needs (`.extern ___unpack_format1`).
- **Sizes**: on texture_demo's photographs at 128x128 in 16 colours, a red brick wall 5789 bytes (format 1: 7639),
  cobblestones 6774 (8112), a rocky trail 8093 (8318), from 8192. Flat art with long repeats stays smaller in format 1
  (bands of 16 colours: 132 against 363). A 128x128 image decodes in about 5 frames.
- nm45 / objdump45 read a format 2 stream in a packed overlay file too (ln45 `--pack-overlays` writes format 1).
- Tests: `test_pack45_image.sh` (`make test`: round trips through pack45's model of the decoder and an independent
  decoder, 1, 2, 3, 5 and 16 colours, widths 6 to 256, odd heights, PNG with and without a palette, the errors),
  `test_unpack2_xemu.c` (chip RAM, in place, attic RAM, `unpack_to`, both formats in one program) and
  `test_unpack2only_xemu.c` (format 2 alone: a format 1 stream gives `UNPACK_ERROR`, its map no format 1 decoder); both
  conventions.

### font: FCM / NCM glyphs drawn a span at a time (#670)

- `font_draw_fcm` / `font_draw_ncm` no longer clip, shift, multiply and add a 32-bit address for every pixel. The
  glyph is clipped once (as `font_draw_bitmap`'s), its first character number computed once and stepped in 16 bits
  (the C's arithmetic) a cell across or a row of characters down, the address once a cell, the cell's pixels walked
  with `z`; the pixel values are shifted out of the glyph's bytes, a byte's blank rest skipped at once. A 16-row 2 bpp
  font, 1000 glyphs: FCM 29 frames instead of 93, NCM 31 instead of 99 (`font_draw_bitmap` 27); `font.s45` 2700
  bytes of code instead of 2376, 94 of BSS instead of 81. `test_font_ref_xemu.c` also draws at negative x and y now
  (character numbers below a column's or a row's first).

### tgi: the page layout for direct drawing (#653)

- **`tgi_ioctl(TGI_IOCTL_LAYOUT, &layout)`** fills a `tgi_layout_t`: the draw page (the current one with the two-page
  drivers), the bytes a character column (1600) and a pixel row (8), the pixels a column (8 with the 320x200 drivers,
  16 with the 640x200 ones) and the bits a pixel (8 / 4). A program drawing on a page by DMA or far pointers no longer
  hard-codes the strides or needs to know which driver it installed. `TGI_PIXEL_ADDR(&layout, x, y)` is a pixel's
  byte, `TGI_PIXEL_NIBBLE(&layout, x)` its nibble (the left pixel the low one), and the drivers' column table is
  public as `tgi_col_lo[]` / `tgi_col_hi[]` (column c's offset, c * 1600). Test `test_tgi_layout_xemu.c` (all four
  drivers).
- `<tgi.h>` no longer says every colour of `tgi_static_ncm640` is its palette entry: colour 0 shows `$D021` and 15 the
  colour RAM's `$0F`, entries 0 and 15 only while those keep the values `tgi_init` gives them.

### lib: basic_str, basic_bank, seam, palette and font in assembly

Five C modules of the library are now hand-written assembly (`lib/stdlib_asm/`), one object shared by both
libraries; the public APIs, data layouts and error numbers are unchanged. Code bytes (C in the ZP / stack library →
assembly):

- **`basic_str.s45`** (basic45 `--compile`'s strings, FOR/NEXT, DO, GOSUB stack): 2043 / 2106 → 1063, no base-page
  blocks; a string and loop benchmark 33% faster. `__bas_empty` is in DATA, so it stays empty with `-fbss-fill`. Test
  `test_basic_compile_str_xemu.bas` (four modes).
- **`basic_bank.s45`** (`--bank=N` arrays and strings, the bank's heap): 2578 / 2629 → 1546; a `--bank=4` program about
  9% faster. Test `test_basic_compile29_xemu.bas` (strings of every length, heap reuse and merging, out of memory).
- **`seam.s45`** (`<seam.h>`): 1551 / 1782 → 703; the cell offset from the hardware multiplier, `seam_put` written
  through a 32-bit pointer (about 3× faster). Test `test_seam2_xemu.c` (64 KB boundaries, 200 columns).
- **`palette.s45`** (`<palette.h>`): 874 / 1126 → 412; `palette_rotate` about 6× faster. Test `test_palette_xemu.c`.
- **`font.s45`** (`<font.h>` but `font_load`, which stays C): 4756 / 5090 → 2376; `font_draw_fcm` / `font_draw_ncm`
  about a third faster. Test `test_font_ref_xemu.c` checks every function against the C it replaces.
- Their functions are `__fastcall__` in `<seam.h>`, `<palette.h>` and `<font.h>`.

### cc45: an array reached through a pointer keeps its frame slot (#664)

- **Fixed: an array or address-taken variable declared again under the same name** (in an inner scope, or by an
  inlined copy of a recursive function's own body) could have its storage reused while a pointer to it was still in use.
  The allocator keeps the variables in its name map (`localNames`) for the whole function. The outer one of two
  same-named variables is not in that map, and its slot was freed after its last mention by name. The next array of the
  same size took it, and the pointer then read the other variable's bytes (three nested `char b[4]` gave 180 instead of
  81, with static allocation or a stack frame, at `-O0` too). Such a slot is now kept to the end of the function, like
  the named ones'. Test `test_shadow_slot_xemu.c` (four modes).

### crt0: the I/O knock with interrupts masked (#667)

- **Fixed: a program entered from BASIC could hang at its next PRINT**, the KERNAL waiting in its Ctrl-S pause
  (`$1119` = `$13`). crt0 enables the MEGA65's I/O with two writes to `$D02F` (`$47`, `$53`), which ran with
  interrupts on. An IRQ between the two found `$D611` (the key modifiers) reading `$FF`, and the KERNAL's keyboard
  scan took that as No Scroll held and turned the pause on. The writes are now between `php` / `sei` and `plp`.
  Every start and every `__basic_call` (basic45 `--link` SYS) goes through this code. MEGA65 Writer, which SYSes
  into C all the time, hung in 7 of 20 test sessions with `--stack-page=basic` (that mode's timing put the IRQ in
  the window far more often) and in none of 20 after the fix. `make test` checks the built crt0 objects
  (`src/test/test_crt0.sh`); al45's and cl45's `mega65-io-personality` explanation says to mask interrupts too.

### ln45 / basic45: `--stack-page`, the CPU stack in a page of its own or BASIC's

- **`--stack-page=P`** puts the CPU stack in page `P` (`$02`-`$FF`; `$17` is `$1700`-`$17FF`, from `$17FF` down),
  **below the program** as well as above it, or **`--stack-page=basic`** on BASIC's own page-1 stack (`__stack_top`
  0). It overrides `__stack_top` (cc45 `-fstack-top`, the library's `$BFFF`); a page makes `__stack_size` 256 and,
  below the program, ends `malloc`'s automatic heap at `--ram-top` instead of below the stack. ln45 refused any
  stack top below the program's end (`program ends at $BC39, above the CPU stack top $17FF`): with the option only
  an overlap with the program or its base page, or a page above `--ram-top`, is an error, and the "only N bytes
  left for the CPU stack" warning is the default stack's alone. Without the option nothing changes. basic45 passes
  it to the link of a `--link` / `--compile` build. For a program with a small stack and a full bank 0 (MEGA65
  Writer: 512 bytes, with its base page moved below the program by defining `__zp_page`).

### ca45: operators it lacks, relocations it lost, move.fp, options and messages (#635)

- **`%`, `**` and `?:` are errors** (`ca45 has no '%' operator (modulo)`, `… '**' …`, `… '?:' …`): `5 % 3` and
  `5 ? 1 : 2` assembled as 5 and `2 ** 3` as 0. `%0101` is still a binary literal (`#%0101`, `5 + %0101`). **`lda $`**
  says `hex digits expected after '$'` instead of `stoul`.
- **Fixed (`-c`): a relocatable label in an operand that does not start with it** was assembled at its offset in its
  segment with no relocation and no message: `2*lbl`, `#2*lbl`, `-lbl`, `<(2*lbl)`, `lbl & $FF00` are now the
  `can't be relocated` error that `lbl*2` and `lbl >> 1` already were, `#lbl` the `no relocation could be made`
  one, and `3+lbl` is relocated against `lbl` (assembled absolute).
- **Fixed (`-c`): a relocation at a segment's first byte was dropped** (`.byte <d1` or `.word d1` before anything else
  in its segment, `.code` or not): the table's delta from offset 0 is 0, which ends it. It is written `$FF $00` (an
  escape adding nothing, lib45.md 3.1); other objects are unchanged.
- **Fixed: `move.fp` emitted zeros** (it had no emitter: its size was reserved and left zero, the `-L` listing showed
  no bytes, a file of it alone wrote nothing). It is now one `lda.fp`/`sta.fp` pair per byte (A and Y changed; at
  most 256 bytes).
- **`push`/`pop` with a list** (`push .a, .x`, which pushed A only) is an error. **`call f, $20`** reads the word at
  base-page `$20`, as `lda $20` does (`$0020`, a label or a value not known yet stay absolute).
- **`-PNoOpBra`** enables the pass `NoOpBra` (the whole name is looked up first; `-PNoNoOpBra` disables it). **`-l`**
  takes 1 or 2 (3 was accepted and behaved as 1). The two **`.const` redefinition messages** say which case they are
  (`.const` twice: `Redefinition of constant symbol`; `.const` of a label or equate: `Redefinition of symbol`;
  `K = …` after `.const K`: `Cannot redefine constant 'K' with '='`).
- **`.init`, `.zp`, `.var_field_array`, `.array_dims`, `.fixed_prefix_size`, `.field_count`, `.field_class`** warn
  `accepted and ignored`: `.init`/`.zp` do not switch segment (`.segment "zp"` does), and nothing emits or uses the
  others (metadata of an unfinished optimiser pass).

### basic45 and deploy45: --validate with --link, keyword labels, DT$; u64 timeouts, options anywhere (#636, #637)

- **basic45 `--validate` with `--link` or `asm` / `incbin` blocks checks the program** (undefined labels, blocks,
  statements), its `{name}` symbols standing in as `$FFFF` as in the build's first pass; it checked only the block
  structure and exited 0 on an undefined label. Only what needs the link is left out.
- **basic45: an option that takes a value, given last with none** (`-o`, `--increment`, `--link`, …), is an error;
  it was ignored. `--increment` takes 1 to 63999 (`0`, a negative or a non-number: an error).
- **basic45: a label named like a keyword that cannot be a statement alone** (`go: sys 8192`: `GO`, a function, an
  operator, `TO`, a statement that always takes an operand) is an error naming the label and the keyword; it became
  the statement. `end: print` is still `END` and `PRINT`.
- **basic45 `--compile`: `DT$` is BASIC 65's date** (`"dd-MMM-20yy "`, the ROM's `Get_DT_RTC` from the RTC;
  `lib/stdlib_asm/basic_ti.s45` `__bas_dts`), not an ordinary variable; a value given to it is refused as for `TI$`.
- **basic45 `--compile --link`: `{name+1}`** and the other symbol operations (`+ - * / %` on a symbol and a number)
  are substituted, as without `--compile` (the symbol's address in a BASIC expression); only plain names were.
- basic45 `--help`: `--preserve-spaces`; the note on the ROM's rounding under `--speed` (it was under `--checks`);
  the `--compile` and `--convert` forms in the usage lines.
- **deploy45 `u64 --timeout 0` never times out**, as the help says (it failed at once: `poll` got 0 ms); a `u64`
  timeout exits 124, as the mega65-tools commands do (it was 1). `--timeout` takes a whole number of seconds.
- **deploy45: the options go anywhere**, before the command too (`deploy45 --dry-run m65ether -i 1.2.3.4 a.prg`
  failed with "one file at a time"); `-V` / `--version` anywhere.
- **deploy45 `--dry-run` checks the file can be read** for every command (a missing file: `cannot read`, exit 1);
  the MEGA65 commands printed the command for a file that was not there, where `u64` failed.
- Tests: checks for each in `test_basic45.sh` and `test_deploy45.sh` (a stand-in U64 that never answers, and one
  that answers late).

### ln45, nm45, objdump45, ar45: attic RAM overlays described, help texts complete, ar45 warns about non-objects (#638)

- **Overlays kept in attic RAM show their address.** The overlay description (`<prog>.ovd`) is version 3: each
  overlay's far address in 4 bytes (28 bits), where version 2 had 3, so an overlay kept at `$8000000`
  (`--overlay-store=0x8000000-0x803FFFF`) showed as kept at `$00000` in `nm45 -h` and as LMA `00000000` in
  `objdump45 -h`. nm45 and objdump45 read both versions (`include/O45OverlayFile.hpp`).
- **Help texts as the parsers are:** ln45's `--stack-size` default under `--stack-size` (it printed after
  `--zp-plan-out`), `-Woverride`, `--section=NAME=ADDR`, `-V`; nm45 `-o` (as `-A`) and `-V`; ar45 `-V`;
  objdump45 `--entry`, `--data`, `--html=FILE`.
- **ar45 `c` / `a` warn about a file that is not an `.o45` object** (`ar45: warning: notes.txt: not an .o45
  object: stored, not indexed (…)`): it is stored, as before, with no symbols in the index; before, only `-vv` said so.
- `ln45 --no-thunks` with a calling-convention mismatch exits with status 1 (confirmed; now checked by
  `test_ln45_tailcalls.sh`). Comments giving the base-page blocks' area as `$80`-`$E9` corrected to `$80`-`$F1`.
- Tests: `src/test/test_ar45.sh` (new), `test_objdump45.sh` (an attic RAM overlay program's `.ovd`, and a version
  2 one), `test_std_flags.sh` (the help texts), `test_ln45_tailcalls.sh`.

### cc45 and cl45: offsetof in constant expressions, __builtin_abs with <stdlib.h>, the help, the linter's findings (#639, #640)

- **`offsetof` / `__builtin_offsetof` is a constant everywhere C takes one**: `_Static_assert`, array sizes, enum
  values, bit-field widths and case labels, where it was an error (only static initializers and `_Alignas` took
  it). `ConstEval` evaluates `&((T *)N)->m[i].n` through the new `ConstEvalContext::numericAddress`: the parser
  from the struct declarations so far (`Parser::numericAddress`, the layout of `typeByteSize`, now
  `structLayoutOf`), IRBuilder from its member offsets (`constLvalue`).
- **`__builtin_abs` / `__builtin_labs` compile with `<stdlib.h>` included** (where `abs` / `labs` are macros, and the
  parser's rename to them made the call an undeclared function): |x| of a signed `int` / `long`, computed inline,
  no call and no header needed.
- **`sizeof(typeof(x))`** parses (`sizeof x`; `sizeof(typeof(T))`, `sizeof(typeof(x) *)` too).
- **`__CC45_VERSION__` follows the suite's version**: major × 10000 + minor × 100 + patch (`10100` for 1.1.0.dev),
  where it was the fixed `10005`.
- `--future -floop-idioms` no longer says the switch is not implemented (`LoopIdioms` in the catalog's table).
- `--help`: the base-page blocks are `$80`-`$F1` (not `$E9`); run as cp45 the log prefix is `[cp45:INFO]`; the
  options it left out are listed (`-fstack-size`, `-foverlay`, `-ffunction-sections`, `-floop-idioms`,
  `-Rcodegen`, `-fimplicit-function-declaration`, `-fsigned-char`, `-fstack16`, `-V`, `-fno-staticalloc`);
  `--pragma` says it has no effect.
- **Fixed: a frame held an unused copy of a local array when the function was inlined into itself.** A local the
  inlined copy declares again was listed twice and given two frame slots (`VRegAllocator::assignLocations`): a
  recursive function with `char b[600]` had a frame of 1802 bytes, 1208 now (its own array and the inlined
  copy's), which is what cl45's `mega65-stack-frame-limit` reports.
- cl45: **`mega65-signedness` reports a negative constant stored in a plain parameter** (`x = -1`), as for a
  variable; **`mega65-narrow-param` names a static function by its C name** (`nar`, not `nar__c`); it is given
  only for a function that is not inlined (documented). The configuration's `options:` maps (top level,
  `c_checks`, an `asm_rules` entry) and the error on an unknown key are documented in cl45.md, al45.md and
  lint.md.
- Tests: `test_offsetof_abs_xemu.c` (both conventions), a check in `test_compiler.sh`, three in `test_cl45.sh`
  (options and unknown keys, the narrow-param name and the frame size; the signedness fixture's parameter).

### cc45: &g.member as a value is a constant; ca45: an extern's offset kept beside a __zp variable (#660)

- **The address of a member of a global as a value** (`&g.member`, an array member passed to a function or
  assigned to a pointer: `memset(area.r.rows, 0, 50)`) is the constant `ldax #_area+100`, where the global's
  address was loaded and the offset added at run time (the issue's call 33 → 27 bytes, `__dma_fill` 92 → 81; the
  library 192 bytes smaller).
- **Fixed (ca45): an operand naming an extern or a label of a relocatable segment, whose value before linking fell
  in a `__zp` variable's range, was assembled as that variable's offset.** A file with a `__zp` global (`.zpsym
  _zs, $90, 7`) reading `area.m[149]` of an extern `area` (`lda _area+149`, `$95` before linking) got `_area+5`:
  another byte. A label of the file's own BSS at such an offset the same. Found by this issue's test. Such
  operands are now the symbol's address plus their offset; a plain number in the range is still the variable's.
- **Fixed: a nested function reading its parent's variables could read the wrong memory.** `addr_uplevel` named
  the parent's variable as a vreg, and passes walking the nested function's operands took it for its own vreg of
  that number: a nested function's static link (a pointer) got the type of a parent's `char` of the same number,
  was kept in one byte, and the parent's variable was read through a pointer with a zero high byte; or a pointer
  the nested function computed lost its high byte (`calc_graph`'s check, 25 of 32, with the change above). The
  target is now an operand of its own kind (`Operand::parentVar`). `test_nested_uplevel_xemu.c`: with the tools
  before, a parent's variables read wrong at every `-O` level.
- Tests: `test_member_addr_xemu.c` (both conventions, `-O0`, `-fno-staticalloc`), `test_nested_uplevel_xemu.c`
  (both conventions, `-O0`), a check each in `test_compiler.sh` and `test_assembler.sh`.

### cc45: struct members at their addresses, read once (#657, #658, #659)

- **A member of a local struct whose address was taken is read and written at its fixed address** (#657): in a
  function with static allocation `L.y` after `get_line(l, &L)` is `lda _f__local_6+2`, where the address `&L` was
  built into a register pair and read through for each member (about 10 bytes more each). Also an element of a
  local array at a constant index, a scalar local whose address was passed on. The issue's loop: 169 → 148 bytes.
- **An element of an array that is a member of a global struct or union** (#658): `area.r.rows[r] = 0` in a loop is
  `sta _area+100,y`, where `_area + 100` was computed on every pass (the issue's loop 35 → 22 bytes). The fill
  loop is not turned into a `memset` (`-floop-idioms` does not see this shape).
- **A member read again with nothing between that can change it is the value read before** (#659), now for a
  local struct as for a global one: until a store into it, a store through a pointer, or a call once its address is
  known elsewhere; never for a `volatile` one.
- **After an `if`**, what was computed before it stays valid when no path through the `if` changes it. The block
  after the `if` counted its own later stores and calls as if it were in a loop, so a call further down undid it.
- The issue's own repro of #659 (`G.h` read in one branch and again after the `if`) is unchanged: that is a read on
  one path only, and reading an absolute address again (3 bytes) costs no more than keeping the value.
- The standard library: 2,293 bytes less code (ZP; 2,265 stack). `CC45_NO_LOCAL_DIRECT`, `CC45_NO_ELEM_BASE`,
  `CC45_NO_LOCAL_LOADS`, `CC45_OLD_JOIN_CARRY` switch each part off, to compare.
- **Fixed: a bit-field incremented or decremented, then read, gave the value before** (a global struct's since
  #320; with this change a local's too). `g.mode++` writes the field's byte in memory without a store after it
  (BFINS), which CSE took for an instruction that writes nothing, so the read after it reused the load before.
  Compound assignment (`g.mode += 2`) was right: a store follows it. Test `test_bitfield_update_xemu.c`.
- **dbg45: `break function` stops where its first statement begins**, after the entry's own code, as gdb does. A
  leaf function's copy of a pointer parameter into a base-page register now has the function's line, not the first
  statement's: a breakpoint there stopped before the copy and showed the register as the caller had left it.
- Tests: `test_local_direct_xemu.c`, `test_elem_base_xemu.c`, `test_local_loads_xemu.c` (both conventions, `-O0`,
  `-fno-staticalloc`), three checks in `test_compiler.sh`.

### The Docker images on a registry (#625)

- **The release workflow builds and pushes the Alpine images** to the GitHub Container Registry for a tag `v*`:
  `ghcr.io/<owner>/m65compiler:<version>` and `:latest` (the toolchain, `src/Docker/Dockerfile`),
  `:<version>-runtime` and `:runtime` (with xemu, `src/Docker/Dockerfile.runtime`), each for `linux/amd64` and
  `linux/arm64`, built on a runner of its architecture and joined under one name. Each is tried first (its cc45
  builds a program and puts it on a disk image). Run by hand the workflow builds and tries them, and pushes nothing.
- **The tools in the images report their commit** (`cc45 --version`): `.git` is not in the build context, so the
  Dockerfiles take it as `--build-arg GIT_HASH=...` (`make docker` and `make docker-runtime` pass it). It was
  `(unknown)`.
- `src/Docker/docker-aliases.sh`: an alias for each of the 17 tools; `M65_IMAGE` names another image (the published
  one); the hint for building the image and the examples it prints corrected.
- `doc/architecture/DOCKER.md`: the published images, `disk45 mount` in a container (`--device /dev/fuse
  --cap-add SYS_ADMIN`), three Dockerfiles (not two), the root image's entrypoint and tools as they are. README:
  the image in the Download section.
- To do once by hand after the first push: make the package public.

### Every tool answers -?, --help, -V and --version the same way (#641)

- **`include/Version.hpp`** now holds, beside the version, the flags every tool answers: `standardFlag(arg)` and
  `answerStandardFlags(argc, argv, tool, usage)`. `-?` and `--help` print the usage, `-V` and `--version` print
  `<tool> v<version> (<commit>)`, exit status 0, wherever the flag is among the arguments (before a `--`). `-h` is
  help too, but in nm45 and objdump45, whose `-h` shows headers.
- What changes: `dbg45 -?`, `font45 -?`, `tune45 -?`, `asmCvt45 -?` / `-h` / `-V`, `basic45 -V`, `cc45 -h`,
  `ca45 -h`, `ln45 -h`, `ar45 -h`, `disk45 -?` / `-h` / `--help` / `-V` work; `ar45`, `deploy45`, `font45` and
  `tune45` answer the flags after a command too (`deploy45 m65ether --help`).
- `tune45 --version` prints the suite's line (`tune45 v1.1.0.dev (commit)`, not `tune45 1.1.0.dev`); `al45
  --version` says al45 and `cp45 --version` cp45 (both said the tool they are a link to).
- **al45 has a help of its own**, with the lint options; it printed ca45's.
- asmCvt45's help named `.asm` for ACME's output; it is `.a65`.
- Test: `src/test/test_std_flags.sh` (in `make test`).

### Documentation: basic45, dbg45 and deploy45 examples (#647)

- **basic45.md**: a compile step by step (`--checks`, `--line-numbers`, a `TRAP` handler and what the program
  prints with and without them; `--bank=N`, `--map` and an excerpt of the map), a listing before and after for each
  `--convert` dialect, the warning for a `.prg` at another load address, the format of `REM PRAGMA EXPORT`'s map.
- **dbg45.md**: a session with its output (breakpoint, `run`, `bt`, `info args`, `print`, `next`, `info locals`,
  `finish`, `list`, `continue`), where the `.dbg` file is looked for, the capabilities the DAP server announces.
- **deploy45.md**: what `--dry-run` prints for each command.
- Everything shown is the tools' output, the programs' from xemu.

### disk45: subdirectories in extract-all and copy -r; the rest of #633

- **`extract-all` goes into subdirectories**: one becomes a directory of its name with its files, and so on down
  (it came out as a 254-byte `NAME.del`); the pattern applies in every directory.
- **`copy -r`** (`--recursive`) makes a matching subdirectory in the destination and copies everything in it.
  Without it a subdirectory is passed over with a note (it was copied as an entry without contents).
- **`list` in a subdirectory** shows the GEOS note of its files, as in the root.
- **`info` of a D1M / D2M / D4M** begins with the whole image (bytes, sectors, the number of partitions) and names
  the partition the other lines are of.
- **`add`** prints the name as the directory has it (`Added "MAIN"`, not as typed).
- **`-v` with a command** is the log level (`disk45 -v list x.d81` printed the version); alone it stays the version.
- **`catalog build`** prints its `Scanning ...` line for a zip or an SD card image given as an argument.
- Tests: `test_disk45.sh` (142).

### dbg45, disk45, asmCvt45: three ways to end badly (#632, #633, #634)

- **dbg45: `break *$2124` ended dbg45** with an uncaught `stoul` exception. Every number a command takes
  (`break *ADDR`, `break file:line`, `x $ADDR`, a `$` in an expression) is now read by one function,
  `Dbg45::parseNumber`: `$hex`, `0x` or decimal; anything else is an error message.
- **disk45: a number that is none** (`bpoke x.d81 1 0 0 '$43'`, `bread x.d81 a b`) ended it the same way.
  Numbers are decimal, `0x` or `$` hex, and a bad one is `Error: 'zz' is not a number` with exit status 1, in a
  shell or batch line too.
- **disk45: an option a command does not have is an error** that names those it has; so is an option without its
  value. Every command but `sd` passed over what it did not know (`create x.d81 --name TEST` made a disk with the
  default name; `list img --bogus` took it for a pattern). `--` before a name that starts with `-`.
- **disk45: `create f.tap` and `create f.cvt` are refused** (read-only formats; they wrote a 20-byte and a
  508-byte file).
- **disk45: `create` and `info` name the format**: `D80 (8050)`, `ARK (archive)`, `T64 (tape archive)`… where
  everything that is not a D64, D71, D81 or D65 said `D64 (1541)` or `D81 (1581)`.
- **disk45's usage text**: D90 / D60 / D1M / D2M / D4M / DNP are read/write, the CMD images' sizes, `remove`
  takes no wildcard, `catalog update` / `prune`, `--partitions`, `.nbz`, `.gz` / `.zip`.
- **asmCvt45 `--parallel` wrote its files and never ended**: nothing woke the thread pool's `waitAll()` when a
  task finished (`include/ThreadPool.hpp`), and a task was counted as running only after the queue was unlocked.
- Tests: `test_dbg45.sh` (13), `test_disk45.sh` (132), `test_asmCvt45.sh` (31).
- Left of #633 (it stays open): `extract-all` and `copy` do not go into subdirectories, `list` in a subdirectory lacks the GEOS
  note, `info` of a partitioned image shows the default partition, `add` prints the name as typed, a leading `-v`
  is always the version, `catalog build` names no SD card image it scans.
- `test_xemu.sh`'s SD card test passed `add ... -t seq`, an option `add` never had: removed.

### The Ubuntu Docker image runs the tests again; cl45's system headers (#630)

- **`make test` and `make test-xemu` in the image of the root `Dockerfile`** stopped at once with "No C++17
  compiler": the image had `make` but no compiler, and the dependency check of #619 runs before any target. The
  image's final stage now installs `g++` and what the test scripts use (`git`, `hexdump`, `zip`, `unzip`:
  `src/deps/deps_table.sh`'s list).
- **cl45 took the last include directory for the system headers**, which is the last `-I` directory when there
  is one: findings in a project header there were dropped, and the library's own headers were reported. It now
  keeps the library's header directory itself.
- **A `CC45_INCLUDE` directory that holds a copy of the library's headers** (it has `stdio.h` and `mega65.h`; the
  image's `/usr/local/include/cc45`) counts as system headers too. The linter tests failed in the image without it.
- Tests: two checks in `src/test/test_cl45.sh` (20).
- With the xemu the images build (CTalkobt/xemu at the pinned commit, with the hardware divider's corrections),
  `test_basic_compile12` and `test_basic_compile14` do not match their recorded values (CIRCLE / ELLIPSE): expected
  for now, their values are to be recorded again.

### Library: the headers nothing implements are marked and switched off (#642)

- **44 headers of `lib/include`** (the graphics framework, the 16 `sprite_*.h`, `hw_*.h`, `uart.h`, `lightpen.h`,
  `paddle_mouse.h`, `audio.h`, `simd.h`, the application framework ones) declare functions, about 950, that no
  library defines: a program calling one compiled and then failed to link. Each now begins with a comment
  ("FOR THE FUTURE: NOT IMPLEMENTED") and has its whole contents inside `#ifdef CC45_FUTURE`. Included by
  accident it declares nothing, and a call of one of its functions is a compile error at the call.
  `-DCC45_FUTURE` brings the declarations back, for work on an implementation.
- `graphics.h` is among them: its `sprite_init`, `sprite_done`, `sprite_show` and `sprite_hide` linked to
  `sprites.h`'s hardware-sprite functions of other parameters, so a program built and misbehaved.
- The libraries are unchanged (`c45_stack.lib` the same bytes, `c45.lib` the same 260 members).
- `doc/architecture/stdlib.md` section 14: the headers by family, and what to use instead.

### Documentation checked against the tools; the roadmap up to date (#622)

- **README.md and every page of `doc/bin` and `doc/architecture`** checked against the source and the built tools:
  options against each tool's parser and help, the examples run (compiled, assembled, linked; not in xemu), what
  was wrong or stale corrected. Among them: the base-page block area is `$80`-`$F1` (not `$E9`), a `char` parameter
  takes a 2-byte slot, `-O3` is `-O2` with `-fno-zp-args`, the start-up steps as crt0 has them, the IR passes in
  their order, the quad instructions ca45 takes, what `basic45 --compile` does and does not compile, `<palette.h>`
  as the library has it, the release steps (`doc/ref/RELEASE-STEPS.md`).
- **README.md**: al45 and cl45 in the tool list, `.ov1` / `.ovd` for the overlay files, the ZP convention as the
  default, `make test-xemu` and the test counts.
- **ROADMAP.md**: the status, a section for v1.5.0 from this file, the open issues as the queue, and the language
  extension candidates (`__striped`, `__assume`, generated tables, results in flags, a BCD type; coroutines on
  static frames, cycle budgets and cycle-exact blocks, compile-time functions, variables in instruction operands,
  atomic blocks, encoding-typed characters).

### disk45 mount: files created with no type suffix (#626)

- A file created through a mount under a name without a CBM type suffix
  (`echo text > m/new.txt`) got an empty entry and no data: the entry is
  listed as `NEW.TXT.prg`, so the path that created it no longer named it.
  The name without its suffix goes on naming the file (the write, a read,
  an append, `rm`); the listing still shows `NEW.TXT.prg`.

### Bundled zlib: the build needs only a compiler and make (#620)

- zlib (disk45's `.gz` and `.zip` images) is in the tree as a git submodule,
  `third_party/zlib` (https://github.com/madler/zlib at the release tag
  `v1.4`; `third_party/zlib.PROVENANCE.md`). What disk45 uses of it (inflate,
  deflate, crc32) is compiled with the C compiler (`CC`, by default the one
  that goes with `CXX`) into `lib45/lib45-zlib.a`; disk45 is no longer linked
  with `-lz`. No distribution's "to build" packages have zlib any more.
- Get it with `git clone --recurse-submodules`, or `git submodule update
  --init` in an existing clone (also after a pull that moves it).
- When `third_party/zlib` is empty (a plain clone, a GitHub source archive)
  the build uses the system's zlib; with none, `make` in a git checkout
  fetches the submodule itself, saying so (not under `-n`), and elsewhere
  stops with both remedies: the git command and the distribution's package.
- `make SYSTEM_ZLIB=1` links the system's zlib even when the bundled one is
  there (for distributions' packages).
- The build's configuration summary and `make check-deps` say which zlib is
  used; `src/deps/deps_table.sh`'s zlib packages are for `SYSTEM_ZLIB=1` only.
- `src/test/test_distro_builds.sh` and `src/release/package.sh` take the
  submodule's files too (`git ls-files --recurse-submodules`) and stop when
  it is not checked out; the distribution builds install no zlib, check that
  disk45 is not linked with a libz and that it writes and reads a `.gz` and a
  `.zip` image; `debian13-syszlib` builds with `SYSTEM_ZLIB=1`. The CI's
  checkouts take submodules; `alpine-min` is now a compiler and make alone.
- The release archives have zlib's licence
  (`share/doc/m65compiler/zlib-LICENSE`); the static Linux build no longer
  installs Alpine's zlib. The Docker images are built without a zlib package.

### ln45: the call graph counts tail calls (#615)

- ln45's call graph was made of `JSR`s only, so a call cc45 compiled as a
  tail `JMP` was missing from the static-allocation recursion check, the
  interrupt-handler checks, the calling-convention bridges, the transitive
  clobber sets and the map's "Call Graph" (the graph of the storage overlays
  had them). `f` calling `g` with `g` ending in `f(x)` linked, and `f`'s
  static frame was overwritten; it is the link error it should be now.
- A tail call between conventions is reported and gets its bridge thunk, in
  objects cc45 made: a `JMP` from one routine of a hand-written object to
  another is a continuation (the library's `__dma_mem` ends in
  `jmp __dma_start`) and is never bridged.
- A function is recursive when something it calls by `JSR` reaches it again;
  a cycle of tail calls alone is a loop, and links as before.
- Test `src/test/test_ln45_tailcalls.sh`.

### Prebuilt release archives (#621)

- `src/release/package.sh` builds the suite and packs the installed tree as
  `m65compiler-<version>-<os>-<arch>.tar.gz`: `linux-static` in an Alpine
  container (statically linked with musl: any Linux of the architecture;
  disk45 with the catalog and `mount`, SQLite and libfuse 3 linked in), `native` with the machine's own
  compiler (macOS). Each archive is checked: unpacked elsewhere, its cc45
  builds a program and its disk45 a disk image.
- `.github/workflows/release.yml`: for a tag `v*`, the Linux x86_64 and
  arm64 and the macOS arm64 archives with `SHA256SUMS` are attached to the
  tag's release (created as a draft when there is none); run by hand it only
  builds them.
- `disk45 mount` asks for what mounting needs before anything else (Linux:
  `/dev/fuse`, and for anyone but root the `fusermount3` helper) and names
  what is missing; a disk45 built without FUSE 3 says so for `mount` (as for
  `catalog` without SQLite) instead of "unknown command".
- README: a Download section.

### Float ROM calls by the library's own map switch (#614)

- The float runtime calls the BASIC 65 ROM through `__float_romcall`
  (`stdlib_asm/float_map.s45`): it maps the ROM at `$4000`-`$7FFF` itself and
  puts the map found back, instead of the KERNAL's `JSRFAR`. About 110 cycles
  a call against 260: ROM `+ - * /` about 15% faster, `sinf`, `sqrtf`, `expf`
  and the others about 5%; 50 bytes. Always on; a mapped overlay's or `__far`
  function's window is restored. Compiled BASIC's floats use it too.
- `-ffast-float=N`: 1 the RAM routines for `+ - * /` and comparisons (as
  `-ffast-float` did), 0 off. `-ffast-float` alone is `=1`, deprecated.
- Test `test_float_map_xemu.c` (float calls inside `__far` functions).

### Build: make works, or says what to install, on a fresh machine (#619)

- SQLite is optional and detected, as FUSE 3 is: without its headers every
  tool is still built, disk45 without `catalog` (it says "this disk45 was
  built without SQLite" and returns 1; the usage text says so too). Before, a
  missing `sqlite3.h` stopped `make` with no tool built, and took asmCvt45
  and basic45 with it: `disk45_catalog.o` was in `lib45-tools.a`, which they
  link. It is linked into disk45 alone now. `make HAVE_SQLITE=` /
  `make HAVE_FUSE3=` build without a library that is there; disk45 is rebuilt
  when either changes.
- A build starts with what is in and what is left out, and the package that
  adds it (not under `make -s`, not for `clean`, the tests…); without the
  C++17 compiler or zlib's headers `make` stops at once with the command that
  installs them, instead of a compile error far down the output.
- `make check-deps`: what the build and the tests need, what the machine has,
  and the install command for what is missing on this distribution (Debian /
  Ubuntu, Fedora, RHEL / Rocky, Arch, openSUSE, Alpine, macOS); fails only
  when a required one is missing. `src/deps/check_deps.sh`, POSIX sh.
- One package table, `src/deps/deps_table.sh`, split into the build's and the
  tests' packages: `make check-deps` prints it, `test_distro_builds.sh`
  installs the build's alone (the tests' with `DISTRO_TEST=1` /
  `DISTRO_EXAMPLES=1`), README.md lists "to build" and "to run the tests" per
  distribution. The CI also builds `alpine-min`: compiler, make and zlib only.
- README: a macOS section; GNU make 3.81 is enough (a full build, `make lib`
  and `make install` were run with a 3.81).
- `test_disk45.sh` skips its catalog checks with a disk45 built without SQLite.

### cc45: literals are signed ints with -fsigned-default (#612)

- With `-fsigned-default` / `#pragma cc45 signed_default` an unsuffixed
  integer literal as an operand of `?:` is a signed `int` when it fits one (a signed `long` past 16
  bits; 32768 to 65535 stay an unsigned `int`). `long r = c ? 0 : -1;` and
  `c ? 0 : s` gave 65535 for -1 there (the literal made the result unsigned,
  with the plain-operand warning); they are signed and sign-extended now, and
  the warning is not given. The default (unsigned) mode is unchanged.
- In both modes `c ? s : u` with a signed and an unsigned operand of one size
  is unsigned, as `c ? u : s` already was.
- The library's four `NOLINT(mega65-signedness)` comments are gone.
- Test `test_signed_default_literal_xemu.c`.

### The language server runs the linters (#199)

- `tools/ide/lsp-server` runs cl45 on C and al45 on assembly beside the
  compiler, on the text being edited: findings are diagnostics with the rule
  as the code and the source `cl45` / `al45`, under the project's
  `.cc45-lint.yml`. Settings `m65.lint.enabled` (default on), `m65.cl45Path`,
  `m65.al45Path` (default: beside cc45 / ca45).

### cl45: the C linter (#199)

- `cl45` (a link to cc45, chosen by program name) lints a C file as cc45
  compiles it (the same `-I`, `-D`, `-f...`, `-O<n>`) and writes no file.
  Findings by rule on stdout as text, JSON or SARIF; `.cc45-lint.yml`
  (`c_checks.enabled`, `options`, `overrides`), `--checks`, `--disable`,
  `--severity`, `--list-rules`, `--explain`; `// NOLINT(id)`,
  `// NOLINTNEXTLINE(id)` and `#pragma cc45 lint(ignore | restore, id)`.
  Findings in the system headers are not reported. `doc/bin/cl45.md`.
- Eleven rules:
  - `mega65-dma-trigger-order` (warning): a DMA list address byte written
    after the trigger, in the same block.
  - `mega65-io-not-volatile` (warning): I/O (`$D000`-`$DFFF`) through a
    pointer that is not to a volatile type; a variable placed in I/O with
    `__section` that is not volatile.
  - `mega65-io-personality` (info, profile standalone): VIC-III/IV
    registers written and no knock in the file.
  - `mega65-isr-rom-call`, `mega65-sac-interrupt` (warning): what an
    `__interrupt` handler reaches in the file: a ROM call; a
    static-allocation function (ln45 refuses it at link time).
  - `mega65-recursion-frame` (info), `mega65-stack-frame-limit` (warning,
    option `mega65-stack-frame-limit`, 256): a function on a call cycle; a
    stack frame over the limit.
  - `mega65-narrow-param`, `mega65-wide-arith`, `mega65-implicit-narrowing`
    (info): an `int` parameter always given a small constant; `long`
    arithmetic that fits an `int`; a wider integer stored in a narrower one
    without a cast.
  - `mega65-signedness` (warning): a plain (unsigned in cc45) integer with a
    negative constant, `x < 0`, and `/ % >>` of a difference or negation
    (`(a - b) / 2`), for variables and parameters.
- The warnings cc45 gives that a rule covers (plain integers, the parameter
  notes, recursion) are that rule's findings under cl45; cc45 prints them as
  before.
- `make lint-lib`: the library's C through cl45 (both calling conventions)
  and its assembly through al45. It lints clean; getting there: four static
  functions' `int` parameters are `unsigned char` (`strftime`, `rtc`,
  `stdio_directory`; their objects are smaller), `stdio_rel`'s "no record
  cached" constant fits its field, casts where digits are stored in a
  `char`, `#pragma cc45 recurse` on `fflush` and `strftime`'s two mutually
  recursive functions.
- Tests: `src/test/test_cl45.sh` (18 checks; a fixture per rule in
  `src/test-resources/cl45/`, each line a finding is expected on marked).

### al45: the rules on data flow (#64 phase 3)

- al45 follows what each instruction reads and writes (A, X, Y, Z, the
  flags, the stack, base-page bytes) through the file's branches
  (`src/main/AsmLintFlow.cpp`). Eight rules:
  - `mega65-flag-stale` (warning): a comparison whose flags are set again
    before a branch reads them (`cmp #5 / ldx #0 / beq`).
  - `mega65-stack-balance` (warning): `rts` / `rti` with bytes still pushed.
  - `mega65-clobber-mismatch` (warning): a proc that changes a register or
    flag its `.reg_clobbers` / `.flag_clobbers` does not list, or is
    declared `leaf` and calls. `al45 --suggest-clobbers` prints the lists
    for every proc.
  - `mega65-zp-param-block`, `mega65-lib-temps` (warning, profile cc45): a
    byte of `$10`-`$2F` / `$F6`-`$FC` read after a call of a C function.
  - `mega65-dead-reg-write`, `mega65-redundant-load`, `mega65-dead-store`
    (info): a register loaded and overwritten unread, loaded with what it
    holds, a base-page byte stored twice.
- They err towards silence: calls, returns, jumps out of the file,
  simulated operations and patched operands read everything; macros'
  expansions and cc45's own procs are not judged for wasted work.
- The library, linted with them: 45 `.flag_clobbers` / `.reg_clobbers` lists
  left out a flag or register the proc changes (mostly V after `adc` /
  `sbc`; `_dl_push_back` changes X, `___tgi_n_glyph` Y) and are corrected;
  14 wasted loads are removed (`itoa`, `ltoa`, `utoa`, the TGI line
  routines, `mainargs`, `rom_call`, BASIC's run time).
- Tests: a fixture per rule and one of hand-written idioms nothing is
  reported in (`src/test-resources/al45/`), `src/test/test_al45.sh`.

### cc45: attributes that said less than the code does; `__flags` (#607, #608, #609)

All found by al45's new rules run over cc45's own output.

- `.reg_clobbers` / `.flag_clobbers` came from an estimate per IR operation
  that left things out: Y and Z for a 32-bit shift, comparison or
  truncation (`font_select`: `ldq` ... `ldz #0`, declared A, X, Y), Y for a
  nested function's `tsy`, Z for a variadic call's `plz`, C and V for a
  `clc` or `asl`. ca45's optimizer, ln45 and cc45 itself (what it keeps in
  registers across a call) believe the lists. cc45 now measures what the
  instructions it writes for a function change, and where that is more
  than the estimate the module is generated again with it (1 of the
  library's 115 C files). Operations wider than 16 bits are estimated as
  changing everything (#607).
- A function was a `leaf` by the calls of its source only: one whose call
  is in inline assembly (`asm("jsr x")`, `__jsr`, `__jsr_raw`, a `jmp` out)
  or is an operator method's (`a += b` of a struct) was declared `leaf`.
  Assembly text with `jsr`, `bsr`, `lbsr` or `jmp`, and any call in the IR,
  make it a non-leaf; a callee's clobbers reach its caller for those calls
  too (#608).
- `__flags.Zero` read 1 and `__flags.Negative` 0 whatever the flags were
  (the read loaded A first), `__flags.Zero = v` set Z for a value of 0, and
  the read's `bne *+3` landed inside the next instruction. The flag is
  tested before the load, by labels; Zero and Negative are written as
  "the value is not 0" (#609).
- Tests: `src/test/test_func_attrs.sh` (`make test`),
  `test_cpu_intrinsics_xemu.c`.
### cc45: a negative array size is an error (#602)

- `typedef char t[-1];`, `char a[-4];`, `struct s { char m[-2]; };` compiled
  without a message (the array got one element). A size that is a constant
  below 0 is now an error, "the size of an array is negative (-1)", wherever
  a size is written: variables, typedefs, members, parameters, pointers to
  arrays, casts, `sizeof` type names. The compile-time assert `typedef char
  check[(sizeof(big) <= LIMIT) ? 1 : -1];` works, with plain `int` unsigned
  as well as with `-fsigned-default`.
- A size of 0 is a warning, "the size of an array is 0"; not for a struct's
  member (`char tail[0]`, the old flexible array member).
- Test: `src/test/test_array_size.sh` (`make test`).

### basic45: smaller `proc` and `select`; `--minify` and hex constants (#603, #605)

- `--minify` joined a keyword and a `$` hex or `%` binary constant after it:
  `poke $d1, 0` became the string variable `poke$` (then renamed `po$`) and
  a variable `d1`, `sys $ff81` became `sy$ff`. The blank is kept (#603).
- `proc`: no `GOTO` around a proc that nothing can run into — the line
  before ends in `GOTO`, `RETURN`, `END`, `RUN` or `RESUME`, with no `IF` on
  it and no label between — so procs after the program's `END` cost
  nothing. Procs one after the other share one `GOTO`, to the end of the
  last (it was a chain of them, each jumping to the next).
- `select`: a case's statements are on the line of its test, `if zs=133 then
  sys 14164, 7 : goto <end>`, instead of `if((zs=133))=0 then <next>` and a
  second line. For a case of plain statements (no label, `IF`, `REM`,
  `DATA`, `BEGIN`/`BEND` or block in it) whose line stays within 160
  characters; another keeps its lines, its test now `if zs<>133 then
  <next>`. No `GOTO` to the end after a case that leaves (`GOTO`, `RETURN`)
  or the last one.
- A block `if`'s jump to its `else` tests the opposite comparison, `if a>=b
  then <else>` for `if a < b then`, instead of `if(a<b)=0 then`; a
  condition with `AND`, `OR`, `NOT`, `XOR` or several comparisons keeps
  `(...)=0`.
- A program of two `select`s (eight cases) and a proc: 472 → 344 bytes; two
  procs after `END`: 92 → 67 (#605).
- `--compile` reads `%` binary constants (`%1010`), as BASIC 65 does.
- Tests: `test_basic45_struct_xemu.bas` (as is, `--minify`, and now
  `--compile`), `src/test/test_basic45.sh`.

### basic45 `--map`: the link map of a `--link` / `--compile` build; ln45's map says more (#595)

- `basic45 --map out.map` writes ln45's `-M` map of the program's link
  (`--link`: the linked code; `--compile`: the compiled program). A build
  that links a module against the program no longer has to find the `ln45`
  command in basic45's `-v` log and run it again.
- ln45's `-M` map has two more parts, **Calls Through Pointers** and **Base
  Page**: the lines the `-vv` log has (`call graph: F calls through any
  pointer`, `base-page block: F at $XX len N`, `__zp variable: …`), in a
  format kept stable.
- Test: `src/test/test_basic45.sh`.

### basic45 `--minify`: structured programs and `'` comments (#598)

- The blank between two words was dropped when the second began with `_`,
  so the jumps block `if` / `else`, `select` / `case` and `proc` make, and a
  proc's local labels, ran into their keyword: `goto__endif1`,
  `THEN__CASE1_2`, `Undefined label: GOTO__LPASK_DONE`. A blank now stays
  wherever two names, keywords or numbers would run together.
- A `'` comment line was joined into the line before it, its words
  statements and variables. Comment lines are removed, and an apostrophe no
  longer starts a "string" for the whitespace pass.
- Tests: `test_basic45_struct_xemu.bas` (as is and `--minify`, on xemu),
  `src/test/test_basic45.sh`.

### cc45: an array member plus an integer lost the address's high byte (#594)

- An array that is a member of a struct or union had its element's type
  where it decays to a pointer, so `s.a + n` (`u.r.a + 80 + c`, `u.m + c`,
  `p->a + n`) took the address for a `char`: its low byte, the high byte 0,
  a pointer into page 0. `s.w + n` of an `int` array was not scaled either.
  A member array is now its address, a pointer to its element, as an array
  variable is. `&s.a[n]`, `s.a[i]` and the array passed or assigned alone
  were right before.
- A row of a two-dimensional member (`s.g[2] + 3`, `sizeof s.g[2]`) is its
  address and size too.
- At all optimization levels. Test: `test_member_array_decay_xemu.c` (zp,
  stack, `-O0`, `-O1`, `-O3`).

### ca45: a register loaded only to be transferred; the Z register's liveness (#586)

- The `ldx $zp … txa` → `lda $zp` rewrite covers every pair: `ldy … tya`,
  `lda … tax`, `lda … tay` (a base-page byte or a constant), and with a
  constant `ldz # … tza` and `lda # … taz`. `ldz` has no base-page form, so
  it is never made from a base-page load (`lda $19 / taz` stays). The report
  is `load-transfer` (was `ldx-txa`).
- The dead-load pass follows Z as it does X, A and Y (an operand indexed by
  Z reads it; a cc45 function's `rts` only with a `long`'s result,
  `cc45.rety`): a dead `ldz #n` in a cc45 proc goes (`dead-ldz`), and so
  does an `inz; dez` pair whose flags nothing reads.
- The library: 331 bytes smaller (`c45.lib` 1,496,003 → 1,495,672).
- Test: `src/test/test_assembler.sh` (each pair, the cases kept, Z).
### basic45: `#define` inside a longer name, `'` comments after a statement, procs named like keywords (#582, #583, #584)

- A `#define` name was replaced inside a longer identifier that continued
  with `_` (`GET_IMPORT` in `GET_IMPORT_PREP`: `A=7_PREP`). Names are
  replaced as whole identifiers (#582).
- A `'` comment after a statement was tokenised as code (`print a ' a
  comment` printed `A` and `CO`); it is dropped, as a whole-line one is. A
  `'` in a string, after `REM` or in a `DATA` statement is kept (#583).
- `proc directory` / `proc help` (a name that is exactly a BASIC 65 keyword,
  in any case) is an error at the `proc` line: `proc name 'directory' is a
  BASIC keyword`. It gave a `GOSUB` of the keyword's token, or an error only
  at the call. A name that merely starts with one (`directory1`, `header1`,
  `helper`) is a proc as before (#584).
- Tests: `src/test/test_basic45.sh`.

### cc45: a far struct array indexed by a 16-bit index: no 32-bit multiply (#585)

- `LINES[l].y`, `LINES` a far array of 12-byte structs and `l` a `uint16_t`,
  widened `l` to 32 bits and multiplied it by a 32-bit 12 (`__mul32`, both
  factors set up byte by byte). A value that fits 16 bits times a constant
  below 256 is now a call of the library's new `__mul16y32` (A/X times Y, the
  24-bit product in A/X/Y, Z 0), and a value widened only for that multiply
  is read before its widening: `lda $10 / ldx $11 / ldy #12 / jsr
  __mul16y32`. The issue's function: 63 → 41 bytes.
- In loops too (the inline 32-bit multiply is 50 bytes); `-fno-mul-call`
  keeps the inline multiply.
- The array's base is added to the product in Q: `clc / adcq <constant>` (the
  constant four bytes in the data segment, one per file for all the sites
  that add it) and one `stq`, instead of a `stq` and the bytes added one by
  one in memory. Any constant with two or more bytes that are not 0, added
  to a 32-bit product (`__mul16y32`'s or `__mul32`'s) whose one use it is.
  The issue's function: 41 → 36 bytes, and 5 less for each further site.
- Test: `test_far_index_mul_xemu.c` (zp, stack, `-O0`, `-O1`, `-O3`,
  `-fno-mul-call`).

### cc45 / ca45: a repeated `ldy #0`, and A / Y loaded for nothing before a return (#586)

- ca45's redundant-load pass kept every `ldy #0`, also with Y known to be 0.
  It now goes like any other constant load: `*d ^= k` is `ldy #0 / lda ($10),y
  / eor $12 / sta ($10),y` (9 bytes, 11 before; the issue's listing with its
  `sta $32 / lda $32` was cc45's `-S` text, before ca45: those were already
  gone in the object code).
- cc45 marks a function whose result has Y and Z (`.var cc45.rety = 1`: a
  `long`'s, or inline asm, `__cpu` / `__flags` writes, an interrupt); ca45
  takes the `rts` of any other cc45 proc as not reading Y, and that of a
  `void` one as not reading A: a load only the return follows goes.
- The library: 2.1 KB smaller (`c45.lib` 1,498,235 → 1,496,067 bytes,
  `c45_stack.lib` 1,484,842 → 1,482,795).
- `ldx $zp … txa` with X not read after is `lda $zp` in the `txa`'s place
  (`ldx-txa`: the same base-page byte in the same mode, 1 byte less; between
  them only loads, transfers from A and stores of other base-page bytes). A
  far pointer built from a 16-bit parameter loads its high byte once. The
  library: another 107 bytes (`c45.lib` 1,495,960).
- Test: `test_redundant_ldy_xemu.c` (zp, stack, `-O0`, `-O1`, `-O3`).

### cc45: a store through a pointer went to a constant address the pointer no longer held (#581, #589)

- cc45 writes `*p = v` as a store to the address itself when `p` was given a
  constant (`char *p = (char *)0xD020`). It kept doing so after the pointer
  changed, and took other things for that constant:
  - `*d ^= 0xFF` / `*d |= K` stored `K` (the old value was not read);
  - `d += 80` made `d` "the constant 80", and the name stayed so in the
    functions after it: `void inv(unsigned char *d) { *d ^= 0xFF; }` stored
    255 at `$0050`;
  - a pointer stepped (`p++`, `p += 2`), assigned in a branch or a loop, or
    changed through its address was still written at its first address.
- Now only a pointer that cannot change is taken for its address: one
  declared `T *const p`, or one the function never assigns, steps or takes
  the address of; a compound assignment reads the old value; nothing is kept
  from one function to the next. Test `test_ptr_const_store_xemu.c`.

### basic45 --compile --bank=N: arrays and string variables in bank 1, 4 or 5 (#580)

- A compiled program's arrays and strings share its heap in bank 0: what is
  left of 39 KB after the program. `--bank=1` keeps the arrays and the string
  variables in bank 1 instead (`$2000`-`$F6FF`, the interpreter's variables'
  area: 53 KB), `--bank=4` / `--bank=5` in that bank (`$0100`-`$FFFE`, 65 KB;
  nothing else may use it). Bank 0, as before, without the option.
- A variable holds its array's or string's 16-bit offset in the bank (0: no
  array yet, the empty string). The heap there and the arrays' making are
  `lib/stdlib/basic_bank.c`; an element is found and copied through
  `__bas_ecell` by `stdlib_asm/basic_bankx.s45` (32-bit indirect addressing).
  A string variable's value is copied to a buffer in bank 0 where it is
  used, so the run time's string routines are as they were.
- The cost (`src/bench/basic_compile_bench.bas`, frames): the sieve 64 -> 71,
  the float array 48 -> 54, the strings 14 -> 18; about 1 KB more code.
  `POINTER` of a string or an element is its offset in the bank.
- Test `test_basic_compile28_xemu.bas` (banks 1, 4, 5; 45 KB of floats and
  2001 strings; strings assigned 3000 times).

### basic45 --compile: smaller code, the run time's arguments in registers (#580)

- `GOSUB` and `RETURN` are calls of the run time (`__bas_gosub`, the return
  address in A/X; `__bas_return`, the address back in A/X): about 10 bytes a
  `GOSUB` instead of 28, 10 a `RETURN` instead of 40. Inline as before with
  `--speed`, and a program's only `GOSUB`. With `--checks` the entries that
  raise `?OUT OF MEMORY` and `?RETURN WITHOUT GOSUB` (`__bas_gosubc`,
  `__bas_returnc`).
- The string functions take the result's buffer in A/X and their strings in
  `$12` / `$14` (`__bas_scata`, `__bas_lefta`, `__bas_righta`, `__bas_mida`,
  `__bas_chra`, `__bas_stra`; `basic_ax.s45`) instead of a 6-byte store of each
  to `__bas_sr`, `__bas_sa`, `__bas_sb`: each entry only when its uses save
  more than its code. A string comparison's result comes back in A, a
  far `PEEK`'s value in A/X (`__bas_peeka`).
- `test_basic_compile_xemu.bas`: 15,852 -> 15,009 bytes;
  `src/bench/basic_compile_bench.bas` 10,504 -> 9,793, no slower. Tests
  `test_basic_compile26_xemu.bas`, `test_basic_compile27_xemu.bas`.

### ca45: base-page stores and registers across branches (the leftovers of #567)

- A store to a proc's base-page temporary is dropped when no path from it
  reads the byte: branches inside the proc are followed both ways (it was the
  straight path only, so any branch kept the store).
- The dead-store pass no longer gives up on a proc that takes the address of
  one of the file's own globals (`adc #<_cols`) or multiplies or divides the
  registers (`mul.16 .AX, #35`).
- A local label that two or more forward branches reach (a 16-bit compare's
  `beq @else` / `bcc @else`) starts with what the registers hold at all of
  them, so a reload there goes.
- #567's example: 92 -> 86 bytes. Library: c45.lib 192,404 -> 192,282 bytes of
  code, c45_stack.lib 206,966 -> 206,852. Test `test_branch_liveness_xemu.c`.

### basic45: a disk ID with letters; --compile: the editor's commands will not be compiled (#369)

- `HEADER "N", IAB` (a disk ID with a letter in it): basic45 took `IAB` for a
  long variable name and shortened it to `IA`, in the tokenized program and
  the compiled one (where it was "I takes two characters"). `I` and two
  characters at a disk statement's parameter place are the ID now, as the ROM
  reads them (without quotes; `IST`, `ITI` too). Test `test_header_id_xemu.bas`.
- `--compile`: `LIST`, `NEW`, `CONT`, `AUTO`, `RENUMBER`, `EDIT`, `FIND`,
  `CHANGE`, `HELP`, `INFO` and `MONITOR` are errors that say why (the editor's
  commands: the program's text or direct mode), as `MERGE`'s; they will not be
  compiled.
- `--compile`: the errors that said "not supported by --compile (yet)" for
  what is a `?SYNTAX ERROR` in the interpreter too (a function starting a
  statement, a statement's keyword in an expression, something that is no
  parameter of a disk statement) say that instead.
- Compiling part of a program and interpreting the rest ("mixed programs") is
  no longer part of #369: an issue of its own.

### basic45 --compile: a FOR drops a stack loop of its variable (#369)

BASIC's `FOR` drops a loop of its variable that is still on the stack (one
left by `GOTO`), with the entries above it; a later `NEXT` of one of those is
`?NEXT WITHOUT FOR`. A counted loop (no entry of its own) did not, and the
compiled program carried on. It does now (`__bas_fordrop`, only where the
variable has stack loops elsewhere in the program), and a loop around such a
one is no longer counted. Test `test_basic_compile25_xemu.bas`.

`MERGE` will not be compiled (it adds lines to the program's text, as `SAVE`
and `VERIFY` work on it): its error says so. Docs: the stale "Not compiled
yet: `CHAR DEF`" note and the "a subset so far" wording removed, the xemu
test count in `CLAUDE.md`.

### basic45 --compile: FOR I%, DIM of a scalar, computed TRAP / COLLISION lines (#369)

Forms that were compile errors ("not supported by --compile"), now as the
interpreter runs them:

- `FOR` with an integer variable (`FOR I%=1 TO 9 STEP 2`, `NEXT I%`): start,
  limit and step made integers as an assignment to `I%` is, the step added
  and compared in 16 bits as the ROM's `NEXT` does (wrapping at 32767);
  counted loops too.
- `DEF FN` of a string or integer function, or with a string or integer
  parameter, and `FN A$(…)` / `FN A%(…)`: `?TYPE MISMATCH` when run, nothing
  defined, as the ROM's (they were never valid BASIC 65).
- `DIM A` of a scalar: nothing to do, its value kept.
- `INPUT #1, A` and `LINE INPUT #1, A$` with a space before the `#`: the
  plain `INPUT` and then `?SYNTAX ERROR`, as the interpreter's (an empty
  line: the statement skipped).
- `TRAP expression` and `COLLISION type, expression`: the line looked up
  among the program's lines when the error or the statement comes; no such
  line `?UNDEF'D STATEMENT`.
- Test `test_basic_compile24_xemu.bas` (interpreted, compiled with
  `--checks`, `-O0`, `--speed`).

### The comma operator wherever C takes an expression (#572)

- cc45 (parser): `if`, `while`, `do … while` and `switch` conditions,
  `return`, a subscript, the middle operand of `?:` and `sizeof(…)` take a
  comma expression (`if ((u = v), k == 9)`, `return u = x, x + 1;`,
  `a[i++, j]`, `c ? u = 1, 5 : 6`); each was a syntax error at the comma
  without an extra pair of parentheses.
- Test `test_comma_expr_xemu.c` (ZP, stack, `-O0`).

### The leftovers of #567 and #566

- cc45 (type narrowing): a `?:` used as a byte with a constant in one arm
  (`x > 100 ? 100 : (unsigned char)x` returned as an `unsigned char`) is
  computed in 8 bits: the constant arrives as a copy of a constant
  temporary, which the narrowing of a temporary with several definitions
  did not take. The `ldx #0` / `stx` / `ldx` of the high byte around the
  join goes; #567's function 98 → 92 bytes.
- ca45 (`NoOpBra`): a `BRA` to the next instruction is removed when other
  labels or line info lie between it and its label, and whichever form the
  branch was written in. cc45's `if (k == 27) return;` in a loop left
  `beq …` / `bra` to the next instruction (#566's aside).
- Test `test_clamp_tail_xemu.c` (ZP, stack, `-O0`, `-fno-type-narrowing`).

### An address every arm of a switch computes, computed once (#566)

- cc45 (CSE): an element address of a global array by a variable
  (`&units[u]`) computed in two or more blocks none of which dominates
  another -- the cases of a `switch`, both arms of an `if` -- is computed
  once at the end of the block that dominates them all (before the compare
  its branch tests), and the arms use that. Only when no write of the
  index reaches an arm from there; the index is a variable or parameter
  whose address is not taken. The issue's key dispatch: 184 -> 137 bytes.
  `-Roptir` reports it (`computed once in <block> for N blocks`). Test:
  `test_hoist_addr_xemu.c`.

### An arm of `?:` reuses what its condition computed (#567)

- cc45 (CSE): cheap expressions (adds, extensions, shifts) are carried
  from the block of a `?:`'s condition into an arm entered only from it,
  as they are into the right-hand side of `&&` / `||` (#551), so the chain
  to an address or a load matches again there. A pointer variable assigned
  once, its address not taken, is known to point into what it was given
  (`col = &cols[c]`): a load through it is a load of that global, reused
  until something may write it. `col->goods[g] > 100 ? 100 :
  (unsigned char)col->goods[g]`: 130 -> 98 bytes, the else arm reads
  nothing again. The library is 224 bytes smaller (with #568). Not the
  arms of an `if`: measured, the library is 170 bytes larger with them.
  Test: `test_cond_reuse_xemu.c`.

### `name,y` for 16-bit elements of small static arrays (#568)

- cc45: an element address of a static array (`&pos[i]`, an array of at
  most 256 bytes, or a byte element at a byte index) used by loads and
  stores in several blocks is no longer a pointer in the base page: each
  access is `name+off,y` (it was only so for uses in the address's own
  block). The index must be the same at every use: no write of it reaches
  a use without the address being computed again. 16-bit and pointer
  elements are stored that way too, from a constant or a value in the base
  page (`sta name,y` / `sta name+1,y`; only bytes were). A loop variable
  kept in a register counts as an index when it lives up to the last use.
  A byte index is no longer zero-extended into X for the `asl` / `tay`.
  The issue's function: 111 -> 101 bytes, no pointer; an address kept in a
  variable (`p = &tab[i]`) or of an array over 256 bytes with a wider
  element is a pointer as before. Test: `test_absy_word_xemu.c`.

### Struct member array sizes after the first declarator (#563)

- cc45: in a struct or union member declaration with several declarators,
  the array size of a declarator after the first had to be an integer
  literal (`char p, a[4 + 1];`, `a[N]`, `a[sizeof(int)]` were errors).
  It is a constant expression now, as the first declarator's; a size that
  is not constant there is reported as such. Test:
  `test_struct_dims_xemu.c`.

### A value used after a loop keeps its register over the loop (#561)

- cc45: a value first computed inside a loop and used after it was live,
  for the register allocator, only from that computation on in the layout:
  in a rotated loop (the test at the bottom) a temporary of the body above
  it could take the same base-page register, and a `break` out of the body
  reached the code after the loop with the value overwritten (`for (k = 0;
  k < n; k++) if (...) break; found = k < n;` compared `k` with a
  temporary). Such a value is live over the whole loop now
  (`VRegAllocator::extendLiveRangesAcrossLoops`). Test:
  `test_loop_live_xemu.c`.

### No static storage for temporaries the optimizer removed

- cc45: a static-allocation function reserved 2 bytes of BSS for every
  temporary that was left in no instruction (the allocator's answer for a
  value it never placed was "in the frame"). Only values with a location,
  and variables (their address or their name in inline assembly may be all
  that is left of them), get storage now. The library's BSS: `c45.lib`
  29,042 -> 21,078 bytes, `c45_stack.lib` 34,494 -> 22,974; more functions
  need no storage at all (`zeroalloc`).
- `test_basic_items_xemu.c`: its string record was 90 bytes, and a 93
  character line read whole (mode 4) ran 4 bytes past it, into bytes the
  old layout left unused.

### `__jsr`: the registers loaded from where the values are

- cc45: a `__jsr` / `__jsr_raw` / `__jmp` with several computed values (or a
  16- or 32-bit one) loads each register from where its value is — a
  variable or temporary in the base page or static storage, a constant
  after inlining — instead of storing every value in its library byte
  (`___jsr_a`, …) and loading the registers from the bytes.
  `cbm_setlfs(1, 8, 2)` is `ldy #2` / `ldx #8` / `lda #1` / the call.
  The bytes still carry a value with no address (a
  stack-frame local), one that a later value's evaluation could change, and
  a `.Carry` that is not constant. In the IR: one `cpu_reg_write` of several
  registers (`IRBuilder::forwardJsrRegisters`).
- cc45: an always-inlined function whose body is a statement expression
  keeps a parameter it does not assign as the argument's value (it was
  copied into a variable of the caller: constants did not reach the body).
- Test: `test_jsr_regs_xemu.c`.

### `<cbm.h>`: the wrappers always inlined; a stale register in consecutive stores

- `<cbm.h>`: the `cbm_*` KERNAL wrappers are `static __forceinline` (and
  `__regparm` where they have parameters): a call is the register loads and
  the `JSR` in the caller. Before, only the wrappers without parameters were
  inlined (cc45 does not look into the statement expression `__jsr` is when a
  function has parameters); the others were a call per use and a copy per
  source file.
- cc45: a value computed into A and stored to a local after stores of other
  values took A as still holding it (`store` forwarding was only reset by
  other instructions): three constants passed to an inlined body that keeps
  its parameters as variables gave the third parameter the second's value.
  Test: `test_inline_xemu.c` [6].

### al45: the assembly linter; the linters' shared core (#64, #199, #278)

- `al45` (a link to ca45, chosen by program name) lints ca45 assembly: ca45's
  front end and addressing modes, no optimizer, no output. Rules (by stable
  `mega65-*` id): `unreachable`, `unused-label`, `no-bp-mode`, `page1-stack`,
  `dma-trigger-order`, `io-personality`, `rom-call-bp`,
  `unnamed-proc-attrs`. Profiles `cc45` (`-c`) and `standalone`.
  Hand-written idioms (fall-through, inline data after `jsr`, self-modified
  calls, `tab`) are not reported. `doc/bin/al45.md`.
- The shared core (`include/Lint.hpp`, for al45 and the C linter to come):
  `.cc45-lint.yml` (#278: a YAML subset, searched upward, over
  `~/.config/m65/cc45-lint.yml`, under the command line), `--checks=`,
  `--disable=`, `--severity=`, `NOLINT` / `NOLINTNEXTLINE`, text / JSON /
  SARIF 2.1.0, `--list-rules`, `--explain=`.
- The plan for the rest (al45's flow rules, the C linter `cl45`):
  `doc/architecture/lint.md`. The library's assembly lints clean.
- cc45: an `__interrupt` function no longer ends with an unreachable `rts`
  after its `rti` (one byte each; found by al45 on cc45's own output).
- Tests: `test_validation lint` (the core), `src/test/test_al45.sh` (a
  fixture per rule, the library, configuration, output formats).
### basic45 --compile: TI, TI$ and SLEEP in assembly (#369)

- `stdlib_asm/basic_ti.s45`: `TI` (CIA 2's timers in seconds, as BASIC 65's
  Get_TI_CIA), `CLR TI`, `TI$` (the RTC) and `SLEEP`, in assembly (were
  `basic_in.c`'s `_bas_ti`, `_bas_ticlr`, `_bas_tis` and `basic_fn.c`'s
  `_bas_sleep`). A program that uses them is 565-1192 bytes smaller
  (`test_basic_compile2_xemu.bas` 15149 -> 14397).
- Test: `test_basic_ti_xemu.c` (the assembly against the former C as the
  reference: the count's conversion for PAL and NTSC, TI's readings, CLR TI,
  TI$, SLEEP and its error).

### cc45: struct-array loops step a pointer; shared routines for repeated multiply shapes (#548, #552)

- #548: loop strength reduction takes a byte loop variable that indexes an
  element directly (`units[u].field`, 24-byte structs): a pointer set before
  the loop and stepped by `sizeof` (`adc; sta; bcc; inc`), read itself where
  no step comes between; no multiply per pass. The issue's loop 81 -> 64
  bytes; the library and examples 563 bytes smaller.
- #552: a byte times a byte constant K and `i * K + j` (`buf[y * W + x]`,
  `&structs[i]`) seen often enough in a file share a routine (`__mulc_K`,
  `__rowcol_K`, weak: one per program) called from each site. The issue's
  four functions 206 -> 179 bytes; rogue 238, invaders 200 smaller.
  `CC45_NO_MUL_SHAPES=1` turns it off.
- Tests: `test_lsr_struct_xemu.c`, `test_mul_shapes_xemu.c` (both
  conventions), sizes in `test_compiler.sh`.

### cc45: low-byte narrowing, abs,y in loops, widened shifts, CSE across && / || (#547, #549, #550, #551)

- #547: demanded bits: the bits each temporary's uses need are followed
  backwards (through `& m`, `>> k`, `<< k`, `+ - *`, extensions), so
  `x >> k` needing only x's low byte is a byte shift and what feeds it
  narrows: `(char)(((tick + (x >> 2) * 13 + (y >> 1) * 7) >> 3) & 1)` is all
  8-bit, no multiply calls, 79 -> 44 bytes.
- #549: LICM leaves an element address of a static array by a byte index
  in the loop when `name+off,y` reaches it, and an `extern` array's declared
  size now counts (a small one is read with `lda _a,y` / `ldx _a+1,y`): the
  issue's loop 144 -> 91 bytes.
- #550: `(unsigned long)x << k` of a byte or an `int` is built in the
  result's bytes (no 32-bit shifts, no extension's `stq`/`ldq`): 110 -> 84.
- #551: CSE carries cheap expressions into the right-hand side of `&&` /
  `||` and the block it guards: `px + t >= 0 && px + t < 80` adds once,
  62 -> 46 bytes. (The library and examples: 405 bytes smaller.)
- Tests: `test_narrow_demand_xemu.c` (both conventions; references through
  `volatile` full-width values, cases that must stay 16-bit), sizes in
  `test_compiler.sh`.

### cc45 / ca45: dead loads and stores, cmp #0, array + offset, p[-k] (#542, #543, #544, #545)

- #542: an `int`'s OR whose high byte is the other side's goes straight into
  X (no `sta T; txa; tax; lda T`); ca45's dead-LDX pass also drops a dead
  `lda` / `ldy` (an immediate or a base-page byte) and an `inx; dex` /
  `iny; dey` whose flags nothing reads; its dead-store pass no longer takes
  an imported table indexed (`lda _tbl,y`) as reading the register pool.
  `((unsigned)p[4] << 8) | tbl[i]`: 23 -> 11 bytes.
- #543: `x == 0` / `x != 0` of a byte (an enum's first value too) without
  the `cmp #0` when the load set the flags.
- #544: `array + offset` adds the array's address as immediates to the
  offset in A/X, straight into the pointer it is stored to: 62 -> 43 bytes.
- #545: `p[-k]` (k 1..255) is `(p - 256)[256 - k]`: one `p - 256` (`dec a`
  for its high byte) for the block's accesses, each `ldy #256-k`; the
  folded `(p),y` offsets go up to 255 (were 250). `p[-1] + p[-64]`: 40 -> 23
  bytes.
- The dead loads and `inx; dex` go only in cc45's procs (hand-written
  assembly keeps its loads). With them gone more calls become tail jumps,
  which showed: ca45's two base-page dead-store passes took a jump into a
  tail another proc shares (tail merging's `__tail_opt_dedup_N`) as leaving
  the proc, and dropped a store that tail reads; and a call to a function
  reading `__builtin_return_address(0)` became a tail jump (it read its
  caller's caller): cc45 keeps such calls a `jsr`.
- Tests: `test_codegen_waste_xemu.c` (both conventions), sizes in
  `test_compiler.sh`.
### basic45 --compile: INPUT's and READ's items in assembly (#369)

- `stdlib_asm/basic_items.s45`: INPUT's items (quoted strings, numbers'
  text, LINE INPUT's rest of the line, ?REDO FROM START), READ's DATA items
  and RESTORE, in assembly (were `basic_in.c`'s `_bas_iitem`, `_bas_read`,
  `_bas_restore`). A program that INPUTs or READs is 315-540 bytes smaller
  (`test_basic_compile2_xemu.bas` 15739 -> 15198).
- Test: `test_basic_items_xemu.c` (the assembly against the former C as the
  reference: items, positions, errors, DATA statements and RESTORE).

### basic45 --compile: a function per DOS command (#369)

- `basic_io.c`'s DOS commands 1-19 (DOPEN / APPEND, DCLOSE, HEADER,
  SCRATCH, RENAME, CONCAT, COLLECT, DCLEAR, BACKUP, COPY, BLOAD / BVERIFY,
  BSAVE, DIR / CATALOG, LOADIFF / SAVEIFF) were one function, so a program
  using any of them linked all of them; now a function each (`_bas_dosN`,
  as 20 and up were), which the compiler calls: a program links the
  commands it uses. B8.HC.V2: 18195 -> 14689 bytes; even
  `test_basic_compile7_xemu.bas`, with ten of them: 17494 -> 15658.

### basic45 --compile: HEX$, STRBIN$, DEC, INSTR and AND / OR / NOT / XOR in assembly (#369)

- `stdlib_asm/basic_fns.s45`: HEX$ / STRBIN$, DEC, INSTR (its pound-sign
  patterns too) and the logical operators' integer, in assembly (were
  `basic_fn.c`'s). The rounding to an integer is done on the float's bits,
  as the ROM's `getsad` / `facint`: below -2^31 HEX$ now gives what the
  interpreter gives (`HEX$(-3E9)` is `B2D05E00`; the C's float arithmetic
  gave `4D2FA200`, and `0002` for -4294967295).
- Tests: `test_basic_fns_xemu.c` (the assembly against the former C as the
  reference, with the interpreter's rule below -2^31),
  `test_basic_compile2_xemu.bas` (HEX$ of -3E9 and -2147483649, interpreted
  and compiled).

### basic45 --compile: VAL, INPUT and READ's numbers in assembly (#369)

- `stdlib_asm/basic_fin.s45`: the number reader (strtof's algorithm step
  for step, the same float operations in the same order: the same correctly
  rounded results), `VAL`'s syntax check and INPUT / READ's number items, in
  assembly (were `basic_fn.c`'s `_bas_val` and `basic_innum.c`, through the C
  library's `strtof`). A program reading numbers is about 1.2 KB smaller
  (`test_basic_compile2_xemu.bas`: 18088 -> 16843 bytes).
- Test: `test_basic_fin_xemu.c`, the reader against `strtof` on 50 texts.

### basic45 --compile: DIR of the SD card (U12), in assembly; ca45: abs,Z an error (#369)

- `DIR [pattern,] U12`: the ROM's `dir_sd` ported line by line to
  assembly (`stdlib_asm/basic_dirsd.s45`): the hypervisor's directory calls,
  the sizes and names, the pattern's `* ? # $` as the ROM matches them, the
  page mode's `[MORE]`. Test: the same screen interpreted and compiled, on
  an SD card image disk45 makes.
- ca45: an instruction indexed by Z other than `(zp),z` / `[zp],z`
  (`sbc $1234,z`) was taken for BBR's `zp, target` and assembled into the
  wrong bytes (a BRK); it is an error now.

### examples/c/fonts: an animated, larger title (#466)

- The title is 80 pixels (was 30): a 2 bpp font of its five letters alone
  (`font45 --map`), drawn by `font_draw_bitmap` in layers (a drop shadow, a
  one-pixel outline, the letters) with a ten-band gradient, then copied into
  full-colour characters. The letters fade in one after another and a
  highlight sweeps across them, by the palette alone.
- The paragraph is typed a letter at a time. The program is 33.7 KB (was
  37.8).

### basic45 --compile: --link, FORMAT, TURBO, ST$ / ER$ / EL$ (#369)

- `--compile` with `--link` (C files, assembly, objects) and asm blocks: one
  link with the program. `SYS {name}` calls a C function directly (A, X, Y
  its first three parameters, its result for `RREG`); other `{name}` are the
  symbols' addresses (asm labels, `incbin` data). The interpreter's
  `__basic_call` thunk is not used: it fills BSS on its first call.
- `FORMAT` (`HEADER`'s other name) and `TURBO` (nothing, as the ROM's).
- `DIRECTORY`: basic45 crunches it as BASIC 65 does (`DIR` and `ECTORY`,
  `$FE $29`; it was a variable), decompiles it as `DIRECTORY`; compiled as `DIR`.
- `ST$`, `ER$`, `EL$` and the `%` forms of the reserved names (`TI%` ...)
  are ordinary variables, as in the interpreter (they were refused).
- `--convert=basic8`: `L = @DIR$` (a number: the entry's length) is 0, not "".
- Tests: `test_basic45_link_xemu.bas` compiled (with and without `--checks`),
  `test_basic_compile7_xemu.bas` (FORMAT, TURBO, interpreted and compiled),
  `test_basic_compile_xemu.bas` (the variables).

### <font.h>: glyphs drawn in assembly; examples/c/fonts (#466, phase 4)

- `font_draw_bitmap` draws each glyph's visible rows in assembly
  (`stdlib_asm/font_glyph.s45`, `[ptr],z` far reads and stores; C clips
  once a glyph): about 4 times as fast (an 11-pixel 2 bpp font, 1040
  glyphs: 18 frames against 72). The clipping is computed in longs (the
  default clip's 32767 minus x overflowed an int).
- `font45 --center`: narrow glyphs centred in an 8x8 charset's cells.
- `examples/c/fonts`: a TrueType title (Russo One, OFL) as a full-colour
  glyph set with a gradient and a shadow, a 2 bpp paragraph drawn into
  characters, a 16-segment counter and an 8x8 charset, all made by font45
  in its Makefile; a screenshot in doc/examples, a check in
  test_examples.sh.

### font45 and <font.h>: glyph sets, segment fonts, font_load (#466, phase 3)

- `font45 --fcm` / `--ncm`: each glyph pre-drawn into the VIC-IV's
  full-colour or nibble-colour characters (numbered down each glyph's
  columns, 64-byte aligned), coloured from `--palette B,L`, with
  `--gradient`, `--shadow` and `--edge`.
- `--segments 7|14|16`: a segment display's font (digits, letters, signs),
  unlit segments dim (`--no-ghost`); `--pack ADDR`: a pack45 stream.
- `<font.h>`: `font_put_cells` (a glyph set on a 16-bit character screen),
  `font_draw_fcm` / `font_draw_ncm` (a font drawn into characters laid out
  down columns or along rows), `font_load` (a font file from disk, packed
  or not; its own member, `font_load.c`). `font_from` reads glyph sets.
- Tests: `test_font45.sh` (26 checks), `test_font_cells_xemu.c` (both
  conventions, a disk with a plain and a packed font).

### font45: TrueType, images, ROM images, its own fonts, preview (#466, phase 2)

- TrueType / OpenType fonts at `--size` pixels (stb_truetype, vendored in
  `third_party/stb`), anti-aliased.
- Images (PNG, BMP, GIF, JPEG, TGA: stb_image) as glyph sheets: `--grid WxH`
  with `--first` and `--order`, or `--marker` for proportional sheets;
  `--invert`, `--baseline`.
- A MEGA65 ROM image's character set (`$29800`, or `--upper` `$29000`).
- font45's own fonts read back (binary, C or assembly): converted again,
  listed, previewed.
- `font45 preview`: a PNG of the glyphs and a sample line (stb_image_write).
- Tests: a TrueType font `make_ttf.py` writes, against a golden file;
  BMP sheets; a ROM image; the read-backs; the preview.

### cc45: ?: sign-extends a signed char operand; a warning for a signed and a plain operand

- Each operand of `?:` is widened to the result by its own type's
  signedness. A `signed char` operand read from a global or an array
  element was zero-extended (the signedness of the last load was not set
  for it): `x + (c ? dx[d] : 0)` added 255, not -1. Test: case [5] of
  `test_ternary_widen_xemu.c`.
- A `?:` of a signed operand and one that is unsigned only by cc45's
  default (a literal with no `U` suffix or cast, or a plain-integer
  variable) warns: its result is unsigned, so the signed operand is
  converted (`?: of a signed and a plain (unsigned in cc45) operand is
  unsigned: the third operand makes the signed one unsigned (cast it to
  signed, e.g. (signed)0)`), once a place. Test:
  `src/test/test_ternary_sign_warning.sh`.

### font45 and <font.h> (#466, phase 1)

- `font45`, a new tool: bitmap fonts (BDF, PSF1/PSF2, C64 charsets,
  hand-drawn glyphs as text) to 8x8 text-mode charsets (ASCII, screen-code or
  PETSCII order, 256 or 512 characters) or to `<font.h>` fonts (1, 2 or 4
  bpp, fixed or proportional; PETSCII codes by default, as cc45's literals,
  `--encoding ascii|screencode`), as C, ca45 assembly or binary. `--range`,
  `--map`, `--bold` / `--italic` / `--outline`, `--load-at`; `list`.
- `<font.h>`: `font_from`, `font_glyph_width`, `font_width`, `font_ramp`,
  `font_clip`, `font_draw_bitmap` (a string into an 8-bit-a-pixel bitmap
  anywhere in memory), `font_install`, `font_select`.
- Docs: `doc/bin/font45.md`, stdlib.md's Fonts section. Tests:
  `src/test/test_font45.sh` (make test), `test_font_xemu.c`.

### basic45 --convert=basic8: BASIC 8 programs as BASIC 65 (#449)

- BASIC 8 (Walrusoft / Patech, C128): BASIC 7.0 with `@` graphics commands
  on the VDC's 640 x 200 bit map. Programs are read at `$7001` (`@` followed
  by BASIC 7.0's tokens or `$FE $30`-`$5A`); in listings BASIC 8's names are
  tokenized only after an `@`.
- The commands become BASIC 65 statements on a 640 x 200, 16-colour screen
  whose palette is the VDC's RGBI colours: `@MODE` / `@WALRUS` / `@TEXT`,
  `@COLOR`, `@CLEAR`, `@DOT`, `@LINE`, `@BOX` (with its shear), `@CIRCLE`,
  `@ARC` (`ELLIPSE`, or a subroutine for arcs, polygons and subtends),
  `@PAINT`, `@CHAR`, `@PIXEL`, `@WINDOWOPEN` / `@WINDOWCLOSE` (the window's
  corner as the origin). 3D, brushes, patterns, the VDC's RAM, the mouse and
  printing are kept in a REM with a warning.
- Docs: basic45.md's BASIC 8 section. Tests: `test_basic45.sh`,
  `test_convert8_xemu.txt` (run by BASIC 65 on xemu).

### cc45: a compound assignment evaluates its target once (#526)

- In `E1 op= E2` the target's side effects ran twice: once to load the old
  value and again to store the result, so `a[i++] |= v` stepped `i` twice,
  read `a[i]` and wrote `a[i+1]` (also `*p++ += v`, a call or an assignment
  in the subscript; every level, every compound operator). A target that is a
  subscript or a dereference with a side effect now has its address computed
  once, and the old value is loaded and the result stored through it (C11
  6.5.16.2p3). Other targets are compiled as before.
- Test: `test_compound_once_xemu.c` (ZP, `-fno-zpcall`, `-O0`).
### lib: load.h, a file from disk to any 28-bit address, packed or not (#444)

- `load_far(name, len, device, lin)`: a file to chip RAM by the KERNAL's
  `LOAD`, or to attic RAM through a stage (`load_stage`; bank 4 by default) and
  a DMA copy; it returns the bytes loaded. `load_unpack(...)`: a pack45 stream
  loaded and unpacked to its destination. `load_error`: the KERNAL's error,
  `LOAD_TOO_BIG` or `LOAD_NOT_PACKED`. Device 0: the drive the program came
  from. From the Midwinter demo's `load.c`.
- Test: `test_load_far_xemu.c` (a D81 test_xemu.sh makes: chip RAM, attic
  RAM, a packed file, a missing file, one larger than the stage, one not
  packed; both conventions).
### basic45 --convert: MOVSPR by distance;angle, RWINDOW(0/1), RLUM (#433)

- BASIC 7.0's `MOVSPR n, distance;angle` (angle 0 up, clockwise) becomes
  BASIC 65's relative move, `MOVSPR n, +(INT(d * SIN(a) + .5)),
  +(INT(-d * COS(a) + .5))`, which adds to where the sprite is going.
- `RWINDOW(0)` / `RWINDOW(1)` (BASIC 7.0: the window's lines / columns) are
  swapped to BASIC 65's (0 the width, 1 the height). `WINDOW` is no longer
  warned: its arguments are BASIC 65's.
- BASIC 3.5's `RLUM(n)` is the luminance `COLOR` last gave source n, kept in an
  array (when the program uses `RLUM`).
- Tests: `test_convert7_xemu.txt` (run by BASIC 65), `test_basic45.sh`.

### cc45: a run-time call's second float operand copied straight into __float_b (#485)

- A float result (or an int converted) whose one use is a store to
  `__float_b` after the first operand's store to `__float_a` (basic45's
  arguments of `__bas_fdiv` and the like: `INT((N + PE - 1) / PE)`) is copied
  into `__float_b` at once instead of through a base-page temporary: a 5-byte
  copy loop less each.
- `basic45 --compile`'s tests and `games_menu.bas`: 82 bytes smaller, none
  larger.

### basic45 --compile: FREEZER and IMPORT (#369)

- `FREEZER` enters the hypervisor's Freezer, as the ROM's (its trap at
  `$D67F`; `__bas_freezer` in `basic_rt.s45`).
- `IMPORT` in a program raises `?DIRECT MODE ONLY` (34) when it runs, as
  the interpreter's (`errind`), also without `--checks`.
- Test: `test_basic_compile_import_xemu.bas` (interpreted and compiled; the
  Freezer itself is not run).

### basic45 --compile: TRON, TROFF and MEM (#369)

- `TRON` / `TROFF` turn BASIC's trace on and off: while it is on, `[line]`
  is printed before each statement, also the one after `THEN` / `ELSE`, as
  the interpreter's token_dispatch does. A program with `TRON` starts each
  statement with `jsr __bas_trace` and its line number in a `.word`
  (`basic_rt.s45`); programs without it are unchanged.
- `MEM b4, b5` is accepted: its values are checked as bytes; a compiled
  program allocates nothing in banks 4 and 5.
- Test: `test_basic_compile_tron_xemu.bas` (the screen's bytes, interpreted
  and compiled).

### ca45: no relative branch from one section into another (unused code no longer linked)

- With sections (`-ffunction-sections`, the library), a relative branch
  between two sections ties together every section from the one to the other,
  so code nothing calls was linked. ca45's optimiser made such branches: `JMP`
  to a near label in another section became `BRA`, and jump threading sent a
  branch to a `JMP` on to its target in another section (`conio.s45`'s
  `__conio_newline`, `tune.s45`'s `__tune_legato`). Both now stay within a
  section. `basic_rt.s45`'s PRINT comma / SPC / TAB reach `__bas_rights` by
  `JMP` instead of `BRA` / falling through. No library file has such a branch
  now (`CA45_DEBUG_SECTIONS=1` lists them).
- Test: `test_assembler.sh` (an unused section between two that jump to each
  other is dropped).

### macOS: the tools build again (#503)

- `include/SelfPath.hpp` declared `_NSGetExecutablePath` by including
  `<mach-o/dyld.h>`, whose `<mach-o/loader.h>` #defines `SEG_TEXT` and
  `SEG_DATA`: the names of `O45Segment`'s members (`O45Types.hpp`), included
  after it, became strings and cc45, ln45, objdump45, tune45 and basic45 no
  longer compiled on macOS. The function is declared in the `__APPLE__` branch
  instead; other platforms are unchanged.

### basic45 --compile: constant arguments of the run time's calls after a jsr (#369)

- A store of a constant to `__bas_n` or `__bas_m` (the run time's argument
  words) is `jsr __bas_setn` / `__bas_setm` and the word after it, a store to
  each in a row `jsr __bas_setnm` and both (`lib/stdlib_asm/basic_args.s45`):
  5 / 7 bytes instead of 10 / 20. Done at the end of compiling (`setArgCalls`),
  each helper only when its uses pay for it, and those only when together they
  pay for the code they share.
- `basic45 --compile`'s tests: 1432 bytes smaller in all (up to 381), none
  larger.

### basic45 --compile: coordinates of constants and integers without the float conversion (#369)

- A graphics or sprite coordinate (BASIC's getsad: rounded down, its low 16
  bits; `PIXEL`, `DOT`'s and `MOVSPR`'s coordinates...) that is a constant is
  computed when compiled, and one that is an integer is its low 16 bits as it
  is: no float in `__float_a` and no `__bas_getsad` call (a float variable or
  expression still converts at run time; a constant of 2^32 or more still
  raises ?ILLEGAL QUANTITY then).
- `basic45 --compile`'s tests: 2991 bytes smaller in all (up to 630), none
  larger.
- Test: `test_basic_compile_sad_xemu.bas` (interpreted and compiled).

### cc45: a comparison of two constants folded in the IR (#369)

- Branch folding turns a comparison whose operands are both constants (a
  constant vreg with one definition, or an immediate) into a constant 0 / 1,
  at the first operand's width, signed or unsigned as the comparison; a branch
  on it is then decided. Such comparisons come from inlining (a constant
  argument) and from basic45's statements (`SCREEN 320, 200, 2`: the form
  chosen by the first value, the depth's range).
- `basic45 --compile`'s tests: 1774 bytes smaller in all (up to 409), none
  larger.
- Test: `test_cmp_const_xemu.c` (also `-fno-zpcall`).

### basic45 --compile: a DOS statement's parsed parameters by one call (#369)

- The four bytes basic45 parses for a DOS statement (`DOPEN`, `DLOAD`,
  `HEADER`, `COPY`, `BLOAD`...: `_bas_dpar`, `_bas_dflx`, `_bas_derr`,
  `_bas_daux`) were four stores of 5 bytes; with three or more DOS statements
  in a program they are `jsr __bas_dpars` and the four as `.byte`s (7 bytes;
  `lib/stdlib_asm/basic_dos.s45`, 45 bytes once).
- `basic45 --compile`'s tests: 993 bytes smaller in all (up to 339), none
  larger.

### basic45 --compile: RESUME's statement addresses by one call (#369)

- A program with `RESUME` (without a line) noted each statement's address and
  the next one's with two label loads and stores, about 20 bytes a statement.
  Each statement now starts with `jsr __bas_stmt` and `.word <the next
  statement>` (5 bytes; `basic_rt.s45`): `__bas_spc` is the call's own address,
  so `RESUME` runs the statement again from it, and `__bas_snext` the word.
  No call in a `REM`, `DATA` or empty statement.
- The next statement's label is the call's `src2` (a label operand): the IR's
  dead-block pass and IRCodeGen count it as a reference.
- `basic45 --compile`'s tests: 26946 bytes smaller in all (up to 2454; most of
  them use `TRAP` and `RESUME`), none larger.

### cc45: floats read and written through a pointer by calls (#369)

- A float read through a pointer into `__float_a` is `jsr __f32ldp`, one
  written through a pointer from `__float_a` is `jsr __f32stp`, with the
  pointer in A/X (`lib/stdlib_asm/f32cpy.s45`, 16 bytes each): 3 bytes instead
  of `sta`/`stx` and the 10-byte loop. Each routine is used when two or more of
  its kind in the file have the pointer just computed (an array element at a
  variable index; six stores in all also do), then for every one of that
  kind; with `-ffloat-copy-call` (`-O1`, `-O2`; off from `-O3`),
  `CC45_NO_F32PTR=1` keeps the loops.
- `basic45 --compile`'s tests: 1020 bytes smaller in all (up to 287), none
  larger.
- Test: `test_float_ptr_xemu.c` (also `-fno-zpcall`, `-fno-float-copy-call`).

### cc45: a value live across a rotated loop's calls kept out of the register pool (#464)

- After loop rotation the back edge goes to the old latch, an empty block
  that falls into the test: the register allocator's loop detection
  (`extendLiveRangesAcrossLoops`) looked up the header's first instruction,
  found none and skipped the loop. A value defined before such a loop and
  read in it only before its calls (LICM's hoisted `py[0]` address in
  `basic_gfx.c`'s old `facet`) then ended at that read and went into a pool
  register the calls overwrite. The loop now starts at the first instruction
  at or after its header.
- Test: `test_licm_rotate_xemu.c` (ZP and stack convention, with and without
  `-frotate-loops`).

### ca45: code before any .segment and after .segment "code" is one text sub-segment (#468)

- ca45 `-c` wrote the two as separate text sub-segments (`OPT_SEGATTR`
  "default" and "code"), and ln45 drops unused sections only in an object
  with one: a `.split` file starting in the default segment and switching to
  `"code"` later (after a `.segment "bss"` block) kept every piece. Plain code
  next to each other (`default`, `code`, `text`) is now one sub-segment, and
  no record is written when that is all.
- Test: `test_assembler.sh` (the issue's repro, linked).
### ln45: a program ending inside the stack share is an error (#467)

- With a stack share chosen (`--stack-size=N`, cc45 `-fstack-size` /
  `#pragma cc45 stack_size`; basic45 `--compile` links with 1024), a program
  whose BSS or private base page ends inside it is an error instead of a link
  that fails at run time: "program ends at $BF00, inside the 1024-byte stack
  share ($BC00-$BFFF)". The default share (4096) still only limits the heap.
- Test: `test_xemu.sh`'s stack share check.
### macOS: the tools build, install and find their files (#501, #502, #503)

- cc45 builds on macOS: `<unistd.h>` (`access`, `R_OK`) is included on every
  platform, not only Linux (#501).
- `make install` without GNU `objcopy` (macOS) leaves out `libca45.a` and its
  header instead of failing; `test_validation` then links the assembler's plain
  objects (`HAVE_LIBCA45`, #502).
- cc45, ln45, basic45, objdump45 and tune45 find their own directory (and so
  the headers, libraries, symbol files and each other) on every platform:
  `include/SelfPath.hpp`, `/proc/self/exe` on Linux, `_NSGetExecutablePath`
  on macOS, `sysctl` on FreeBSD, otherwise argv[0] looked up on `PATH`; before,
  a tool started from `PATH` outside Linux looked in `../lib/include` relative
  to the current directory (#503).

### basic45 --compile: the run time's conversions without checks; fewer run-time pieces linked (#489)

- Without `--checks`, a float made an integer, a byte or an address (AYINT,
  `AND` / `OR`, `POKE`'s value, `CHR$`, `PEEK` / `POKE`'s address) calls
  `__bas_ayintu` / `__bas_getadr32u`, the run time's entries without their
  range checks; these link no error code.
- `basic_rt.s45`: `__bas_ayint`, `__bas_getadr`, `__bas_getadr32`,
  `__bas_getbyt`, `__bas_sqr`, `__bas_log`, `__bas_exp` and `__bas_pow` each
  jump to `__bas_illegal` / `__bas_overflow` from a tail of their own. A short
  branch into another section kept every section between the two linked, so
  one of them brought in all the others (about 530 bytes).
- `basic45 --compile`'s tests: 6983 bytes smaller in all without `--checks`
  (up to 996), 3899 with it (up to 517); none larger.
- Test: `test_basic_compile_unchk_xemu.bas` (interpreted and compiled without
  `--checks`).

### cc45: a float comparison's value by one call (#369)

- A float comparison whose result is a value, not a branch (`r = a < b`;
  `basic45 --compile`'s `IF A=B AND C<D`), calls `__float_eq` / `_ne` /
  `_lt` / `_le` / `_gt` / `_ge` (`__ffast_*` with `-ffast-float`): A = 1 if
  it holds, else 0, X = 0; 3 bytes, not `jsr __float_cmp` and 9 more. Only
  when the file has two or more of that kind (each routine 13 bytes).
- `basic45 --compile`'s tests: up to 177 bytes smaller.
- Test: `test_float_cmpbool_xemu.c` (also `-fno-zpcall`, `-ffast-float`).

### cc45: a float result stored through a pointer from __float_a (#485, #369)

- A float result (or an int converted) used once by a store through a
  pointer (an array element: `A(I) = 5` in `basic45 --compile`) is stored
  from `__float_a`, not copied to a base-page temporary first.
- `basic45 --compile`'s tests: up to 530 bytes smaller.
- Test: `test_float_copy_xemu.c` [24].

### cc45: a float result stored and used again read from its variable (#485, #369)

- A float result stored to a variable right after it and used again further
  on in the block (a `FOR` loop's `NEXT`: the variable stepped, then compared
  with the limit) is written there and read from there, not kept in a
  base-page temporary, when no store or call between could change it.
- A float comparison's result used right after is taken from A.
- `basic45 --compile`'s tests: up to 180 bytes smaller.
- Test: `test_float_copy_xemu.c` [21]-[23].

### cc45: shorter float copy calls (#485, #369)

- With `-ffloat-copy-call`, a copy into `__float_a` / `__float_b` or out of
  `__float_a` is `jsr __f32lda` / `__f32ldb` / `__f32sta` with the other
  address (5 bytes, not 7), and the two operands of a float operation loaded
  together are one `jsr __f32ldab` with both (7 bytes, not 14); used when
  they save more than their 90 bytes (`lib/stdlib_asm/f32cpy.s45`;
  `CC45_NO_F32LD=1` keeps `__f32cpy`).
- `basic45 --compile`'s tests: up to 380 bytes smaller.

### cc45: fewer float copies through temporaries (#485, #369)

- A float read through a pointer (an array element in `basic45 --compile`)
  is one loop instead of five unrolled `ldy`/`lda`/`sta` (10 bytes, 25), and
  goes straight into `__float_a` / `__float_b` when the next float operation
  uses it, or into the variable stored next; a float stored through a
  pointer likewise.
- An int converted to a float (`ITOF`) and a runtime routine's result in
  `__float_a` go straight into the variable they are stored to (or stay in
  `__float_a` for the next operation), not through a base-page temporary.
- `basic45 --compile`'s tests: up to 1560 bytes (7%) smaller.
- Test: `test_float_copy_xemu.c` [13]-[20].

### basic45 --compile: PLAY's strings read when it runs (#369)

- `PLAY` takes any string expressions (a string built at run time was a
  compile error): the run time (`basic_snd.c`, its reader in assembly:
  `basic_play.s45`) reads them as BASIC 65 does
  into the tune player's streams (a voice's on the heap), each voice from
  its octave, length and envelope of before as BASIC's (they began at
  octave 4, quarter notes, envelope 0 in each `PLAY`). `BasicPlay.cpp` is
  gone.
- Test: `test_basic_compile17_xemu.bas` [9].

### Tune player: single voices; basic45 --compile's PLAY leaves the others playing (#478, #479, #369)

- `tune_voice_play(voice, offset)`, `tune_voice_stop(voice)`,
  `tune_voice_busy(voice)`: one voice of the tune playing started on a
  stream of its data at the next tick (or the tune going on again when
  nothing plays), ended, asked; the others going on.
- basic45 --compile: a program's PLAY strings are one tune (`__bas_ptune`:
  the ten envelopes as instruments, each string's stream; BasicPlay.cpp
  writes the streams itself); a `PLAY` starts the voices it gives and leaves
  the others playing, as BASIC's (they stopped); `RPLAY(v)` asks the voice.
  `ENVELOPE` while music plays changes the tune's instrument (a voice's next
  `T` takes it, #479); the player reads instruments from the tune's data at
  each `$81`, so a tune in RAM can be changed while it plays.
- Tests: `test_basic_compile17_xemu.bas` [8] (voice 1 on to its end after
  a `PLAY` of voice 2); `api_xemu.c` the three calls and `tune_filter`.

### Tune player: BASIC 65's PLAY U, X, M, P; basic45 --compile plays them (#474-#477, #369)

- Four stream events and tune45 tokens: `vol:n` ($8D: the voice's chip's
  volume, the mode kept), `filt:on` / `filt:off` ($8E: the voice's filter
  routing alone, kept through unfiltered instruments' notes), `mod:n` ($8F:
  BASIC 65's modulation, an offset $20 a frame in a triangle of 4n frames
  from each note and rest), `port:n` ($90: BASIC 65's portamento, each note
  from the last one's frequency, n * $50 a frame towards its own). In the
  player (plain and coded data), its model and the packer. With either of
  the last two the effects run on through the release, as BASIC's.
- `tune_filter(chip, cutoff, resonance, mode)`: a chip's filter at once
  while a tune plays (the routing and volume kept).
- basic45 --compile: `PLAY`'s `U`, `X`, `M`, `P` are played (no longer
  warned); `FILTER` sets the chip's filter at once through `tune_filter`
  (the ROM's at the next `X1`).
- Tests: the model against the player in xemu on a tune of the four (plain
  and coded, both conventions); `test_tune45.sh` the tokens;
  `test_basic_compile17_xemu.bas` [7].

### basic45 --compile: DEF FN defined more than once (#369)

- A function defined by several `DEF FN` statements is compiled: `FN`
  evaluates the expression of the `DEF` run last (its own parameter), as the
  interpreter does. Test `test_basic_compile15_xemu.bas` [7].

### basic45 --compile: BOOT SYS (#369)

- `BOOT SYS` calls the KERNAL's `bootsys` ($FF59) through `_jsr_far`
  (`_bas_bootsys`, `lib/stdlib/basic_sys.c`): the internal drive's home
  sector run, `?BAD DISK` when it fails. A direct call cannot return:
  bootsys maps BASIC's ROM over `$2000`-`$7FFF` before its `rts`. Test
  `test_basic_compile23_xemu.bas` (a D81 with a boot sector, an empty one).

### basic45 --compile: arrays' __bas_aref in assembly (#487)

- `__bas_aref` (making an array, several subscripts, the errors) is
  `lib/stdlib_asm/basic_aref.s45`: 550 bytes, the C version's 1185 (and
  156 of storage); sizes and offsets by the MEGA65's multiplier.
- A sample game: 10561 to 9910 bytes; `examples/disk/games_menu.bas` 12101
  to 11421.
- The error messages in the ROM's packed form (the last character's bit 7
  set, no number or terminator): 630 bytes, not 719.

### basic45 --compile: the program's checks only with --checks (#489)

- Without `--checks` (the default) the compiler emits no check of the
  program's own values and flow (`?ILLEGAL QUANTITY`, a negative subscript,
  `?SYNTAX ERROR` when run, `NEXT` / `RETURN` / `RESUME` without their
  match, the `GOSUB` stack, `DEF FN` not defined): undefined behaviour, the
  program goes on. Errors of files, the disk and memory, and the run time's
  own checks, stay. `TRAP` without `--checks` warns.
- A sample game: 10783 to 10561 bytes. The runtime tests are built with
  `--checks`; `test_basic_compile_nochk` shows the difference.

### basic45 --compile: run-time arguments in registers (#486)

- An element of a one-dimensional array: the subscript in A/X, the array's
  variable in a `.word` after the `jsr` (`__bas_aelf` / `__bas_aeli` /
  `__bas_aels`, `lib/stdlib_asm/basic_ael.s45`; the fast path in assembly,
  `_bas_aref` otherwise); about 12 bytes an access, not 40.
- PRINT of a string, string assignment and comparison take their strings in
  A/X and `$12` (`__bas_prsa`, `__bas_sseta`, `__bas_scmpa`;
  `lib/stdlib_asm/basic_ax.s45`). cc45: a call's `asmText` is data emitted
  after its `jsr`.
- A sample game: 11148 to 10783 bytes; `examples/disk/games_menu.bas` 12312
  to 12101.

### basic45 --compile: number conversion only for numbers read (#484)

- `INPUT` and `READ` of a number call `_bas_iitemn` / `_bas_readn`
  (`lib/stdlib/basic_innum.c`), which convert the item's text with `strtof`;
  a program reading only strings no longer links `strtof` (about 1.9 KB:
  a sample game 13079 to 11148 bytes, `examples/disk/games_menu.bas` 14297 to
  12312).
- A number item's first 80 characters are read (READ's were 39).

### basic45 --compile: line numbers only with --line-numbers (#483)

- The running line is recorded (for errors' ` IN line` and `EL`) only with
  `--line-numbers`; by default an error's message has no line and `EL` is
  65535, saving 8 bytes (and a store) a line that can raise an error.
- Test `test_basic_compile22_xemu.bas`; test 3 (EL) is built with the option.

### basic45 --compile: BOOT alone, MOUNT, SPRITE SAVE / LOAD, POINTER (#369)

- BOOT alone (AUTOBOOT.C65*) and RUN "name" with the ROM's return before
  the program; MOUNT (an SD card image through the hypervisor, or the real
  drive) and CHDIR on the SD card; SPRITE SAVE / LOAD; POINTER (the
  compiled program's own addresses).
- Test `test_basic_compile21_xemu.bas` (four ways, an empty D81).

### cc45: fewer float copies (#485)

- A float result the next float operation uses (once) stays in `__float_a`
  (its first operand) or goes straight into `__float_b` (its second), not
  through a temporary; a 5-byte copy into a place that holds the value
  already (`__float_a` onto itself, a variable just stored read back) is
  left out, also into a block only the one before reaches
  (`CC45_NO_F32EQ=1` keeps them).
- `-ffloat-copy-call` (on at `-O1`, `-O2`, `-Os`; off from `-O3` /
  `-Ospeed`): a file with at least 14 copies between places outside the base
  page calls `__f32cpy` (`lib/stdlib_asm/f32cpy.s45`) with the two addresses
  after the `jsr` (7 bytes a copy, not 11; about 140 cycles more).
- A sample BASIC game compiled by `basic45 --compile`: 13148 to 12840
  bytes. Test `test_float_copy_xemu.c` (both conventions, and without the
  calls).

### basic45 --compile: SOUND (#369)

- SOUND and SOUND CLR as BASIC 65's: the voice set up on SID 2 / 4, the
  sweep and duration run each frame in the interrupt hook (the ROM's
  `sound_irq` in `basic_spr.s45`), on BASIC's own variables.
- Test `test_basic_compile20_xemu.bas` (four ways).

### basic45 --compile: TYPE, DISK, LOCK, UNLOCK, MKDIR, CHDIR, SET, CLR BIT, BOOT (#369)

- TYPE (page mode too), DISK, LOCK / UNLOCK, MKDIR, CHDIR, SET DEF / DISK /
  VERIFY / BIT, CLR BIT and BOOT "name" as BASIC 65's (`basic_io.c`).
- Test `test_basic_compile19_xemu.bas` (four ways, an empty D81).

### basic45 --compile: PRINT USING, FGOTO, FGOSUB, RUN, KEY, FONT, CHAR DEF, DECBIN (#369)

- PRINT USING as BASIC 65's own (`#`, `.`, `>`, `=`, the `%` fields, hex),
  FGOTO / FGOSUB through a dispatch over the lines, RUN (a line, a program),
  KEY (all its forms), FONT, CHAR DEF and DECBIN as the ROM's
  (`lib/stdlib/basic_using.c`, `basic_key.c`).
- basic45's warnings: no "can never run" in a program with FGOTO / FGOSUB,
  FONT's letter is not a variable.
- Test `test_basic_compile18_xemu.bas` (four ways).

### basic45 --compile: PLAY through the tune player, RPLAY, TEMPO, VOL, ENVELOPE, FILTER (#369)

- PLAY's strings converted at compile time (`BasicPlay.cpp`, tune45's
  `TuneCompiler`) into tunes for `<audio_tune.h>`, played by the interrupt
  hook; envelopes and tempo applied at each PLAY; lengths as the
  interpreter's to a frame. RPLAY per voice; TEMPO, VOL, ENVELOPE, FILTER
  and PLAY alone on BASIC 65's own variables (`lib/stdlib/basic_snd.c`).
- Not played yet: U, X, M, P (warned; #474-#477), voices left playing across
  PLAYs (#478), strings built at run time, SOUND.
- `basic45 --compile` prints the compiler's warnings.
- Test `test_basic_compile17_xemu.bas` (four ways).

### basic45 --compile: JOY, POT, LPEN, MOUSE, RMOUSE (#369)

- JOY (both ports too, buttons 2-5), POT and LPEN read the hardware as
  BASIC 65 does; the interrupt hook records the light pen's latch in BASIC's
  bytes. MOUSE ON / OFF through the KERNAL's mouse driver (hotspot,
  position), RMOUSE (`lib/stdlib/basic_dev.c`).
- basic45's warnings know RMOUSE assigns its variables.
- Test `test_basic_compile16_xemu.bas` (four ways).

### basic45 --compile: SYS, RREG, USR, DMA, EDMA, FRE, CLR (#369)

- SYS through the KERNAL's `_jsr_far` (its registers kept by the run time,
  which RREG reads), USR at BASIC's vector with the ROM's FAC, DMA's job
  lists and EDMA's enhanced job, FRE, and CLR (all of it, a variable, ERR$,
  TI, ST, DS) as BASIC 65's (`lib/stdlib/basic_sys.c`, `basic_usr.s45`).
- basic45's warnings no longer take a hex number's letters (`$2F8`) for a
  variable.
- Test `test_basic_compile15_xemu.bas` (four ways).

### cc45: a pointer parameter's fields read after a call (#470)

- In the ZP convention, a parameter used only before a call stays in the
  parameter block. A field address computed from it (`p->x`, fused into
  `lda ($10),y`) used after a call now counts as a use there, so the
  parameter is copied at the entry; before, every access after the first
  call read the call's arguments instead. Test `test_zp_param_derived_xemu.c`.

### basic45 --compile: graphics, part 3: LOADIFF, SAVEIFF (#369)

- SAVEIFF and LOADIFF as BASIC 65's kernel (`kg65.saveiff`, `kg65.loadiff`
  through PASTE's code): IFF ILBM files with BMHD, CMAP and a ByteRun1 BODY,
  opened as DLOAD / DSAVE would. The files and the bitplanes compared with
  the interpreter's on xemu: the same bytes, the same error numbers.
- The draw routines keep the odd-line flag in the kernel's own variable
  (`$1F5D`), as its `calcadr` does.
- Test `test_basic_compile14_xemu.bas` (interpreted, -O2; an empty D81).

### basic45 --compile: graphics, part 2: PAINT, VIEWPORT, GCOPY, CUT, PASTE, CHAR (#369)

- PAINT (modes 0-2; its stack in attic RAM), VIEWPORT and VIEWPORT CLR,
  GCOPY / CUT / PASTE (the kernel's brush), CHAR (control codes, scaling,
  directions, a font address) as BASIC 65's kernel; the bitplanes compared
  with the interpreter's on xemu.
- The line engine, BOX, the triangle fill, the ellipses (table, octants,
  sectors, solid), PAINT and the pixel read are assembly now
  (`basic_gfxa.s45`): about 5 KB smaller and faster. The ellipses' table
  moved to attic RAM (radii no longer limited by the scratch pages).
- Test `test_basic_compile13_xemu.bas` (interpreted, -O2).

### basic45 --compile: graphics, part 1: SCREEN, PEN, DMODE, DPAT, DOT, LINE, BOX, CIRCLE, ELLIPSE, POLYGON (#369)

- BASIC 65's graphics kernel (V920413 `kg65.*`) written again in
  `lib/stdlib/basic_gfx.c` (the dot in `basic_gfxa.s45`), its state in the
  kernel's own variables: SCREEN (DEF, OPEN, SET, CLOSE, CLR, the old form),
  PEN, DMODE, DPAT, DOT, LINE, BOX, CIRCLE, ELLIPSE, POLYGON, PALETTE of a
  screen, SCNCLR colour, GRAPHIC CLR; RGRAPHIC, PIXEL, RPEN, RPALETTE. The
  bitplanes compared with the interpreter's on xemu: the same bytes.
- An error or BREAK views the text screen first, as BASIC's.
- Compiled programs link with a 1 KB CPU stack share (`ln45 --stack-size=1024`):
  3 KB more heap for arrays and strings.
- Tests `test_basic_compile11_xemu.bas` (four ways), `test_basic_compile12_xemu.bas`
  (interpreted, -O2).

### basic45 --compile: COLOR, FOREGROUND, BACKGROUND, BORDER, HIGHLIGHT, CURSOR, WINDOW, SPEED, PALETTE, VSYNC (#369)

- The text screen and colour statements and `RCOLOR`, `RCURSOR`, `RWINDOW`,
  `RSPEED`, as BASIC 65's (`lib/stdlib/basic_scr.c`): the VIC-IV's registers
  and the editor's variables, the KERNAL's `PLOT` and the editor's
  `_set_window`, `_cursor`, `_palette_init`. `PALETTE COLOR` / `RESTORE` (a
  graphics screen's palette waits for BASIC's graphics jump table).
- Error messages and `BREAK` are in the `HIGHLIGHT` colour, as the
  interpreter's (they were in the text colour).
- basic45's variable warnings count `RCURSOR`'s variables as assigned.
- Test `test_basic_compile10_xemu.bas` (interpreted, -O2, -O0, --speed);
  `test_far_cast_store_xemu.c`.

### Fixed: a store through a cast to a far pointer (cc45, #460)

- `*(char __far *)0xF1UL = c` in a file with no far pointer variable was the
  error "an object reached through a far pointer has no near address": the
  far code was turned on only when the cast's type was mapped, after the
  assignment had taken the near path. A pre-pass over the casts turns it on
  first.
- Test `test_far_cast_store_xemu.c` (both conventions).

### basic45: a reserved word is never a label

- A line starting with a BASIC 65 keyword or one of basic45's own words
  (`endif`, `proc`, `call`, `select`, `case`, …) and `:` is the statement:
  `10 end:print` is `END` and `PRINT` (it was the label `end` and `PRINT`,
  the `END` lost, in numbered programs too).
- `GOTO` / `GOSUB` / `GO TO` (and `ON … GOTO`'s items) with a reserved word
  alone is an error: "'END' is a reserved word, not a label".

### basic45 --compile: SPRITE, SPRCOLOR, MOVSPR, SPRSAV, COLLISION, RSPRITE, RSPCOLOR, RSPPOS, BUMP (#369)

- The sprite statements and functions on the VIC-IV's registers directly, with
  BASIC 65's checks and arithmetic (`lib/stdlib/basic_sprite.c`): `MOVSPR`'s
  relative coordinates, `TO` a target (the ROM's `metric`), `angle # speed`.
- Moving sprites and collisions: an interrupt hook (`lib/stdlib_asm/basic_spr.s45`)
  in the KERNAL's IRQ vector, through a stub at `$0500` that counts the frames
  a ROM routine hides the program in; the vector put back at the end (crt0's
  `__exit` calls a weak `__irqhook_exit`) and before a `DLOAD`.
- `COLLISION type, line`: a `GOSUB` to the line at the next statement, as
  BASIC's `ngone`.
- basic45 counts `COLLISION`'s line as a reference (labels, `--decompile`) and
  `SPRSAV`'s string variable as assigned.
- Test `test_basic_compile9_xemu.bas` (interpreted, -O2, -O0, --speed).

### basic45 --compile: BLOAD, BSAVE, BVERIFY, DIR, CATALOG, FREAD#, FWRITE#, LINE INPUT[#] (#369)

- `BSAVE` / `BLOAD` / `BVERIFY` with `P`, `TO P`, `B` / `ON B`, `R`, 28-bit
  addresses; `DIR` / `CATALOG` (name, `D`, `U`, `R`, `W` columns, `P` pages);
  `FREAD#` / `FWRITE#`; `LINE INPUT#` and `LINE INPUT` (`lib/stdlib/basic_io.c`,
  `basic_in.c`).
- basic45 tokenizes `FREAD#` / `FWRITE#` (they were the variables `FR` / `FW`
  and `#`), and its variable warnings count `LINE INPUT[#]` as assigning.
- Test `test_basic_compile8_xemu.bas` on a D81 (interpreted, -O2, -O0, --speed).

### basic45 --compile: HEADER, SCRATCH, RENAME, COPY, CONCAT, COLLECT, DCLEAR, BACKUP, RECORD# (#369)

- The DOS statements share one parser, as the ROM's `dosprs` (`TO` and a
  second file, `I` id, `R`, `ON U`), and the ROM's command strings (`sendp`,
  `trans`) in `lib/stdlib/basic_io.c`: `HEADER`, `SCRATCH` / `ERASE` /
  `DELETE "name"`, `RENAME`, `COPY` (one unit, or the internal drives),
  `CONCAT`, `COLLECT`, `DCLEAR`, `BACKUP`, `RECORD#`.
- `DOPEN`'s `ON U unit` is checked but not used, as the ROM's (it was the
  unit).
- Test `test_basic_compile7_xemu.bas` on a D81 (interpreted, -O2, -O0, --speed).

### basic45 --compile: DLOAD / LOAD chaining, REM PRAGMA EXPORT / IMPORT (#369)

- `DLOAD` / `LOAD` in a compiled program load the next program and run it, as
  the interpreter does: a stub in BASIC's input buffer loads it on BASIC's
  stack and returns through the SYS with BASIC's text pointer at its start;
  a load error is the old program's (`__bas_chain`, `_bas_chainprep`).
- Variables pass between compiled programs with `REM PRAGMA EXPORT [names]`
  (basic45 writes `<output>.map`) and `REM PRAGMA IMPORT ["file.map"]
  [names]` / `--import-map FILE`, through a block in attic RAM; basic45's
  variable warnings leave them out.
- `DSAVE`, `SAVE`, `VERIFY`, `DVERIFY`: an error naming why (no BASIC text).
- Test `test_basic_compile6_xemu.bas` / `6b` (interpreted, -O2, -O0, --speed).

### Fixed: a switch's last case falling out of it inside a loop (cc45)

- The branch from a switch's last case (one without `break`) to the
  switch's end had its label in the wrong operand, so the code generator
  dropped it. While the end's block was there the code fell into it; branch
  folding removes such a block (only a branch to the loop's next iteration),
  and the case then fell into the loop's exit instead (`while (n--) switch
  (c) { case 1: ...; break; default: buf[k++] = c; }` returned after the
  first character copied by the default). -O1 and up.
- Test `test_switch_fallout_xemu.c` (both conventions).

### basic45 --compile: DOPEN, APPEND, DCLOSE, DS, DS$ (#369)

- `DOPEN#`, `APPEND#`, `DCLOSE` with the ROM's parameters (`D`, `U`, `W`,
  `L`, `ON U`, `"@name"`), command strings, free secondary addresses and
  checks; `DS` / `DS$` read from the drive's error channel and kept until a
  `DOPEN` or an `OPEN` of a drive, as BASIC 65's (`lib/stdlib/basic_io.c`).
- Test `test_basic_compile5_xemu.bas` on a D81 (interpreted, -O2, -O0, --speed).

### ca45: regression test for -O2 around INW/DEW (#452)

- `test_assembler.sh` checks that `-O2` keeps the store before `INW`/`DEW`
  and the loads after them. ca45 v1.0.4 and v1.0.5 removed them (the
  store-load pair and redundant-load passes didn't see INW/DEW write
  memory); fixed in v1.0.6 by 0ba52be0 and 75238d48, untested until now.
- `test_assembler.sh` takes the assembler from `$AS` (default `./bin/ca45`),
  to run it against another build.

### basic45 --compile: OPEN, CLOSE, PRINT#, INPUT#, GET#, CMD, ST (#369)

- `OPEN lf [, device [, secondary [, name]]]` with the ROM's defaults,
  `CLOSE`, `PRINT#`, `CMD`, `INPUT#` (no prompts; ?FILE DATA; a bad status
  ends it), `GET#` (never waits, `CHR$(0)` for a 0 byte), `ST` (signed). The
  channels go through the KERNAL on the page-1 stack (`__rom_call`); a
  KERNAL error is BASIC's of that number, and an error releases the channel.
  A program without files links none of it (`lib/stdlib/basic_io.c`,
  `basic_rt.s45`'s `__bas_chkout` / `__bas_chkin` / `__bas_clrch`).
- A numeric `GET` gives a signed byte, as BASIC 65's (a code over 127 was
  128..255).
- Test `test_basic_compile4_xemu.bas` on a D81 (interpreted, -O2, -O0, --speed).

### basic45 --compile: TRAP / RESUME, ER, EL, ERR$ (#369)

- TRAP line / TRAP; RESUME, RESUME NEXT, RESUME line (?CAN'T RESUME without
  an error); ER (-1: none), EL (65535: none), ERR$ (the ROM's 44 messages,
  "OK" for another number). An error with a trap set goes on at its line with
  the CPU stack as at the start (`__bas_error`: `__bas_trapv`), BASIC's stack
  as it was; STOP's BREAK is not trapped, as BASIC 65's.
- The error messages are all of BASIC 65's (`__bas_msgs`).
- Test `test_basic_compile3_xemu.bas` (interpreted, -O2, -O0, --speed).

### basic45 --compile: PEEK / POKE of far memory, BANK (#369)

- PEEK, POKE, WPEEK, WPOKE and WAIT take BASIC 65's addresses: above 65535
  a 28-bit address, below it in the bank BANK chose (128 the CPU's map).
  POKE's value is 0..65535 (its low byte stored; `POKE a, 300` was
  ?ILLEGAL QUANTITY), several values fill the bytes after the address.
  `BANK`. Addresses known to be below 65536 in a program without BANK stay
  direct accesses; others go through `__bas_peek` / `__bas_poke`.

### basic45 --compile: more functions and statements (#369)

- `XOR`, `<<`, `>>`; `MOD`, `POS`, `VAL`, `DEC`, `HEX$`, `STRBIN$`, `INSTR`
  (with its pound-sign patterns), `WPEEK`, `RPT$`; `DEF FN` / `FN` (the
  expression compiled where it is used); `WPOKE`, `WAIT`, `SLEEP`, `SCNCLR`
  (`lib/stdlib/basic_fn.c`), each checked against the interpreter.
- `AND`, `OR`, `NOT` take -32768..65535 as BASIC 65's (`40000 AND 1` was
  ?ILLEGAL QUANTITY), the result 16 bits, signed.

### Fixed: a float function's result as the second operand (basic45 --compile)

- `2 * SQR(Y)`, `3 + INT(X)` and the like computed `2 * 2`, `3 + 3`: the
  in-place float reads (#441) read the function's result from `__float_a`,
  which the operation fills with its first operand first. `__float_a` and
  `__float_b` are not read in place now (C code never reads them).

### basic45 --compile: counted FOR loops (#369)

- A FOR loop nothing can leave or enter (no GOTO, GOSUB, ON, RETURN,
  DO / LOOP, BEGIN / BEND or THEN / ELSE with a line number in its body, no
  line in it a jump goes to, no IF before its NEXT in that line, its NEXT the
  first matching one, only counted loops inside) puts nothing on BASIC's
  stack: its NEXT is an inline step and compare. The test program 19.8 KB →
  18 KB; an integer loop 3 → 2 frames.
- Test: counted loops in `test_basic_compile2_xemu.bas` (an IF skipping the
  NEXT, `NEXT j, i`, float and negative steps).

### basic45 --compile: smaller code (#369)

- `test_basic_compile_xemu.bas` compiles to 20 KB, from 27 KB:
  - integers in 16 bits where their bounds allow (they were all 32), range
    checks only where a bound can pass them;
  - cc45's code generator reads and writes 5-byte floats in place: a float
    constant's only definition becomes 5 bytes of data, a load of a global
    used once by the next float operation is read there, a result stored
    once right after it is written there (C programs too);
  - the vreg pool's dead stores are found through calls and float copy loops;
  - a one-dimensional array element is `__bas_ael1` (inline with --speed);
  - `NEXT` is one call (`__bas_next`): a FOR's stack entry holds its step
    code's address, no longer a compare for every FOR of the variable;
  - `__bas_line` only where a line that can raise an error is entered;
  - IF conditions of comparisons joined by AND / OR, with nothing that has an
    effect, compiled as jumps.
- Fixed: an error after NEXT went back to a FOR's body in another line, after
  RETURN came back into a line, or LOOP back to a DO, named the line the
  jump came from (`?DIVISION BY ZERO ERROR IN 20` for line 10).
- SGN of an integer above 32767 raised ?ILLEGAL QUANTITY.

### basic45 --compile: INPUT, GET, DO / LOOP, TI, RND, READ / DATA (#369)

- `INPUT` (a prompt with `;` or `,`, several variables, elements too) and
  `GET` / `GETKEY`, as BASIC 65's: the KERNAL's line input, `"?? "` for more
  items, `?REDO FROM START`, quoted and unquoted strings, `GET` of a number
  giving the key's code (`lib/stdlib/basic_in.c`).
- `DO` / `LOOP` with `WHILE` / `UNTIL` on either and `EXIT`, on BASIC's
  stack as the interpreter's (`?LOOP WITHOUT DO`, `?LOOP NOT FOUND`); RETURN,
  NEXT and FOR know a DO's entry.
- `RND` by the ROM (the interpreter's sequence: `rnd_arg` called with
  SIGN's A and flags), `TI` (CIA 2's timers), `TI$` (the RTC).
- `READ`, `DATA` (the statements' text kept), `RESTORE` [line]:
  `?OUT OF DATA`, `?TYPE MISMATCH`.
- A `NEXT` without any `FOR` of its variable is `?NEXT WITHOUT FOR` when run
  (it was a compile error).
- Test `test_basic_compile2_xemu.bas` (interpreted, -O2, -O0, --speed): the
  first test program no longer leaves room on the heap for more checks.

### cc45: floating constants without digits before or after the point

- `.5`, `.5e1`, `.125f` (no digits before the point) were a syntax error
  ("Expected expression"), and `1.`, `2.f`, `1.e2` (none after it) one too;
  both are floating constants now (C11 6.4.4.2). `case 4...5` and member
  access are unchanged. Test `test_float_literal_xemu.c`.

### basic45 --compile: arrays (#369)

- `DIM` (sizes at run time, up to 8 subscripts) and elements of float, `%`
  and `$` arrays, read and assigned; arrays on the heap; BASIC 65's rules:
  subscripts 0..65535, `?BAD SUBSCRIPT` (past the DIM, the wrong number of
  subscripts), `?REDIMENSIONED ARRAY`, 11 elements a dimension without a DIM.
  One-dimensional elements reached inline, the rest by `__bas_aref`
  (`basic_str.c`). A sieve to 3000: 75 frames interpreted, 8 compiled.
- `NEXT`: each FOR loop's step (the increment, the limit, the pop) is one
  block its NEXTs share (on after the NEXT through `__bas_nret`), no longer a
  copy in every NEXT for every loop of the variable: the code grew with
  NEXTs × FORs (the test program 30 KB → 19 KB).
- Tests: arrays in `test_basic_compile_xemu.bas` (interpreted, -O2, -O0,
  --speed), `?BAD SUBSCRIPT`'s exit status.

### Faster float arithmetic in RAM: cc45 -ffast-float / -Ospeed, basic45 --speed

- `lib/stdlib_asm/float_fast.s45`: `__ffast_add`, `__ffast_sub`,
  `__ffast_mul`, `__ffast_div`, `__ffast_cmp`, the interface of
  `float_rom.s45`'s routines without the ROM (no JSRFAR, no base-page switch,
  no ROM ROUND): the hardware multiplier and divider, about twice as fast
  (10,000 operations: add 19 → 11 frames, multiply 20 → 10, divide 19 → 12,
  compare 16 → 7).
- The results are bit for bit those of the BASIC 65 ROM with its float
  rounding fixed (mega65-rom's "Option A": correctly rounded products and
  quotients; sums as FADDT, the carry its shift leaves added to the guard
  byte), checked against that ROM in xemu on random operands; the 920413
  ROM rounds some products, quotients and sums differently in the last bit.
- cc45 `-ffast-float` / `-fno-fast-float` (`Module::fastFloat`); `-Ospeed`
  is `-O3 -ffast-float`. basic45 `--compile --speed` (`-Ospeed`): `-O3` and
  the RAM routines; without it the ROM's.
- Tests: `test_float_fast_xemu.c` (bit-exact results, both conventions), the
  float tests (`test_float`, `_range`, `_limits`, `_conv`, `_func`) also with
  `-ffast-float`, `test_basic_compile_xemu.bas` with `--speed`.

### basic45 --compile: integer narrowing (#369)

- A float variable that only ever holds whole numbers below 2^31 is compiled
  as an integer (16 or 32 bits), with its FOR loop's limit and step: every
  value assigned (FOR's start and limit too) must be a whole number within a
  bound, proved by compiling until the bounds hold; one whose bound keeps
  growing (`n = n + 1`) or that gets a fraction stays a float. The results
  are the interpreter's (its floats are exact there). `bench.bas`-style
  loops: integer 41 → 3 frames, `s = s + i * 2` 18 → 10.
- `/` and `^` of two integer operands: the first was overwritten by the
  second's conversion (ITOF works in `__float_a`).

### ca45: an @label after a plain label is a relocated address

- In a relocatable object, an `@label` scoped by a plain label (not a `proc`)
  at an offset below 256 was taken for a base-page operand without a
  relocation (`sta @ld+1` assembled as `sta $0A`); it is absolute and
  relocated now, as it was inside a `proc` (`test_assembler.sh`).

### basic45 --compile: BASIC 65 programs to machine code, a first subset (#369)

- `basic45 --compile` builds the program, compiles its tokenized lines to
  cc45's IR (`src/main/BasicCompiler.cpp`), then cc45's IR passes (`-O<n>`)
  and code generator, ca45 and `ln45 -basic` make a `.prg` started with RUN;
  `--asm` keeps the assembly; a tokenized `.prg` compiles too.
- The subset: assignments, PRINT, IF / THEN / ELSE / BEGIN / BEND, GOTO,
  GOSUB / RETURN, ON, FOR / NEXT (BASIC's run-time stack: GOTO out of a loop,
  RETURN inside one), POKE, END, STOP; floats, `%` integers, strings; the
  arithmetic, comparison, logic and string operators; ABS INT SGN SQR SIN COS
  TAN ATN LOG EXP PEEK LEN ASC CHR$ STR$ LEFT$ RIGHT$ MID$. The rest is an
  error at its line.
- The floats are the ROM's (the library's float runtime), PRINT and STR$
  use FOUT, run-time errors print BASIC's messages: the output is the
  interpreter's. Integer loops run about four times as fast; float
  arithmetic not yet faster (the ROM through JSRFAR).
- Run-time support: `lib/stdlib_asm/basic_rt.s45`, `lib/stdlib/basic_str.c`
  (in `c45.lib`). `CodegenStage::setIRModule` takes a module built elsewhere.
- Tests: `test_basic_compile_xemu.bas` (12 checks) interpreted and compiled
  at `-O2` and `-O0`, a run-time error's exit status; `test_basic45.sh` 4.

### basic45 --convert: ON KEY, INKEY, BFLASH, SSHAPE / GSHAPE (#368)

- Simons' BASIC: `ON KEY` / `DISABLE` / `RESUME` (a check at each line's
  start peeks the key queue, `$D619`: listed keys run the handler, others
  stay for the program's `GET`; TSB's `RESUME NEXT` / `RESUME line` kept),
  `INKEY` (the keyboard matrix and the shift / C= keys: the F-key held),
  `BFLASH` (an 82-byte IRQ routine at `$1600` before the KERNAL's, counting
  raster IRQs; `BFLASH 0` / `OFF` restores the vector; TSB's `ON`).
- BASIC 7.0: `SSHAPE` / `GSHAPE` → `GCOPY` / `PASTE` when the program keeps
  one shape (BASIC 65 has one buffer, under 1024 pixels at 16 colours); a
  paste mode, an area known to be too large and several shapes warned.
- Fixed: in a program using `RCOMP`, each `IF`'s condition was saved as
  text, so BASIC 7.0's rules (`TI` in 1/60 s, …) did not reach it.
- Tests: `test_simons_xemu.txt` 27 checks (keys held through
  `$D615`/`$D616`, the border counted per frame), `test_convert7_xemu.txt`
  15.

### basic45 --convert: fewer warnings, TSB and TSBneo (#368)

- Warnings: a message once, with the lines it applies to.
- BASIC 7.0: `RGR(` (the mode each `GRAPHIC` keeps in a variable) and
  `SCALE` (the drawing statements' coordinates times its factors).
- Simons' BASIC: `MUSIC`/`PLAY` (its notation as BASIC 65 `PLAY` strings,
  one per voice, the tempo as `TEMPO` and a unit), `DUP`, `OUT`,
  `DETECT`/`CHECK` (`BUMP`), `LOCAL`/`GLOBAL`, `FETCH`, `ROT`/`DRAW`,
  `CHAR`, `BCKGNDS`, `SCRSV`/`SCRLD` of the text screen, `COLD`; LIST's
  settings dropped; a statement keyword inside an expression left as
  written.
- TSB's own forms (checked against its sources), and `--convert=tsbneo`
  for TSBneo's `AT(row, column)`: `IF … THEN DO` / `ELSE` / `DONE` →
  `BEGIN` / `BEND`, `D!PEEK`/`D!POKE` → `WPEEK`/`WPOKE`, `CLS`,
  `NRM(`, `$$n`, `MEM CLR`, `SOUND`/`WAVE` statements, `INSERT`'s box,
  `MULTI ON`/`OFF`, `MOB ON`/`OFF`, `COLOUR`'s forms, `AT(` before
  `CENTRE`/`USE`/`FETCH`, `USE` with several fields, `SCRLD DEF`
  (`BLOAD`), `KEY GET`, procedure names holding keywords; TSB's
  `$64 $B1`–`$B3` tokens read. Listings may use `{shift-x}` / `{cbm-x}`.
- `POKE 53265, v` (`$D011`) written with bit 7 0 (`(v) and 127`), and the
  conversion's own `$D011` writes (Simons' `BCKGNDS`, `NRM`): bit 7 is the
  raster compare's bit 8, and a `PEEK(53265)` written back while the raster
  was past line 255 moved the compare to 511, a line that never comes. The
  MEGA65's KERNAL runs on the raster IRQ, so every IRQ stopped: a `PLAY`
  never ended (the hang the Simons' test saw after `BCKGNDS`), `TI`'s clock
  and the keyboard stood still.
- Tests: `test_simons_xemu.txt` grows to 24 checks,
  `test_convert7_xemu.txt` 14 (`$D011` past line 255), a new
  `test_tsbneo_xemu.txt` (15).

### basic45 --convert=basic7: BASIC 7.0 (C128) programs as BASIC 65 (#368)

- A BASIC 7.0 `.prg` (read with BASIC 7.0's token tables) or text listing
  as basic45 source with labels; warnings by line for what needs a hand.
- The differences, checked against BASIC 65's own source and the C128
  System Guide, the rules run on xemu (`doc/bin/basic45.md` has the table):
  - variable names that are one C128 variable (two letters count) merged;
    `DT$` (BASIC 65's date, reserved) renamed; `TI` (1/60 s → seconds) and
    `TI$` (`HHMMSS` → `HH:MM:SS`, not settable) converted;
  - colours 1-16 → 0-15 and sprites 1-8 → 0-7 throughout; `COLOR`'s
    sources, `RCLR`, `PEN(` → `LPEN(`, `SLOW` → `SPEED 1`, `SCNCLR` by
    mode, `FETCH`/`STASH`/`SWAP` → `EDMA` (attic RAM as the REU);
  - the 40-column screen (BASIC 65 starts in 80); the graphics model:
    `GRAPHIC` → `SCREEN`, `DRAW` → `LINE`, `PAINT`, `CHAR`,
    `LOCATE`/`RDOT`, the colour sources and pixel cursor kept as
    variables; `BOX` and `CIRCLE` in full (BASIC 7.0's `box.src` and
    `circle.src`): a turned `BOX` by its rotated corners, `CIRCLE` as
    `ELLIPSE`, as `POLYGON` (steps dividing 360, arcs of whole steps; its
    real argument order, which the MEGA65 Book gets wrong), or else by a
    subroutine running BASIC 7.0's own algorithm (turned ellipses, arcs
    between steps) — within a pixel of the C128;
  - music: `TEMPO` scaled (1152 against 1200/1440 counts: × 1.04 PAL,
    × 1.25 `--ntsc`); a literal `PLAY` string split into one string per
    voice (BASIC 65 has no `V`), with rests where BASIC 7.0 holds a voice
    back, octave and length per voice, `U` 0-15 → BASIC 65's 0-9 table, `M`
    dropped, and a wait before each `PLAY` (BASIC 65's returns at once).

### basic45 --convert=basic35 and --convert=simons: BASIC 3.5 and Simons' BASIC (#368)

- `--convert=basic35`: C16 / Plus/4 programs (`$1001`; `$CE` is `RLUM`),
  by BASIC 7.0's rules plus the TED's: colours with luminances to the
  nearest of the MEGA65's 16 (in `COLOR`, strings' colour codes and
  `CHR$`), flash codes, `SOUND` (TED frequencies as the SID's, by the
  clock BASIC 65's note tables imply; voice 3 noise; a wait for the voice,
  as the Plus/4 does), `VOL` 0-8 → 0-15, `SCNCLR` of a bit map.
- `--convert=simons`: C64 Simons' BASIC (`$64 xx` tokens, from TSB's
  table; a listing tokenized as Simons' does): procedures as labels,
  `REPEAT`/`LOOP`/`EXIT IF` as `DO`/`LOOP`, `ELSE`, `RCOMP`, `CGOTO` (a
  line table), `ON ERROR` → `TRAP`, the functions (`INST` overwrites and
  `PLACE` finds, as the TSB sources show), `PRINT AT`, `CENTRE`, `PAUSE`,
  sprites (`MMOB` waiting for the move); the graphics rewritten as BASIC
  7.0's statements (plot types as colour sources, invert by XOR drawing,
  `MULTI`'s x doubled); what a real program (TSB's REACTOR) needs of the
  rest: `DESIGN` (characters by `CHAR DEF`, sprites copied by `MOB SET`;
  the bytes computed from the `@` rows), the text-screen rectangles and
  scrolls (subroutines), `WAVE` / `ENVELOPE` (the SID's registers),
  `FLASH` / `OFF` (the blink attribute); the rest left as written and
  warned.
- Fixed: BASIC 7.0's `XOR(a, b)` (BASIC 65's `XOR` is an operator, its
  old function LOG10) → `((a) XOR (b))`; `--decompile` wrote a line
  starting with a word and `:` (`print : goto 10`), which basic45 reads as
  a label: it starts with `:` now; a control byte outside a string (an
  unknown token's argument) is `{$xx}`, not a line break in the source.

### deploy45: programs and disk images to a MEGA65 or an Ultimate 64 (#145)

- `deploy45 m65ether <prog>` (Ethernet: etherload), `deploy45 m65serial
  <prog>` (the JTAG adapter's serial port: m65), `deploy45 m65mount
  <image.d81>` (mega65_ftp: put on the SD card and mounted, over serial or
  Ethernet; `--virtual`: m65 -d serves the local image; `--on-card`),
  `deploy45 u64 <file>` (the Ultimate 64's HTTP API, built in: a PRG run or
  loaded, a CRT, a SID, a d64/d71/d81/g64 mounted; `--info`, `--reset`).
- The MEGA65 commands run the mega65-tools programs, as C64IDE does;
  C64 or MEGA65 mode from the PRG's load address; a timeout (etherload
  waits forever for a MEGA65 that is off); `--dry-run` prints the command
  or request. Hosts, the serial port and the tools from the environment
  (`M65_HOST`, `M65_DEVICE`, `U64_HOST`, `U64_PASSWORD`, …).
- `doc/bin/deploy45.md` (and its man page); `src/test/test_deploy45.sh`
  (33 checks: the commands run, against stand-ins, and the requests sent,
  against a local server standing in for the U64).

### Containers: the tree set and the hash table smaller

- `struct tset` / `struct tmap` (`tset.s45`): 1977 bytes (was 3006). The
  working pointers are in the zero page (the parameter block), so a node's
  fields are `(ptr),y` with no helper call; they are kept in BSS around
  the comparator, `malloc` and `free`. The tree's root is `struct
  tset_node *` (an opaque type), now that cc45 takes pointers to structs
  it never sees defined.
- `struct hashmap` / `struct hashset` (`hashmap.s45`): 1593 bytes (was
  1904): the state in the zero page the same way; the built-in hashes no
  longer use `$10`–`$13`; the fields reordered (`slots`, `len`, `used`,
  `ksize`, `vsize`, `cap`, `hash`, `cmp`) so `init` copies its arguments
  in one loop.

### IDE: outline, references, members, C to assembly (#198)

- The language server (`tools/ide/lsp-server`): the file's outline (C
  functions, structs with their members, enums, typedefs, variables,
  `#define`s; assembly procs with their labels, macros, constants), find
  references (by name, outside comments and strings), members after `.` and
  `->` (from the declarations: locals, parameters, typedefs, casts, chains,
  macros such as `<mega65.h>`'s `vic4`) with hover and go to definition on
  them; cc45's headers (`lib/include`) indexed with the workspace, so hover
  shows a register macro and the comment above it. Requests `m65/assembly`
  (the document through `cc45 -S`, at the cursor's line) and `m65/source`
  (back from a `.loc`).
- The VS Code extension: **M65: Show Assembly** / **Show C Source**, and
  problem matchers `$cc45`, `$ca45`, `$ca45-line`, `$m65` for build tasks.
- The C scanner rewritten (braces, comments and declarations, not one regex
  per line); this repository (1,848 files) is indexed in under a second.
- `IDE-SETUP.md` corrected: no `.m65-lsp.json` or `cc45.flags` files, no
  rename; what the server runs.

### cc45: casts to a pointer to a pointer; incomplete structs

- `*(T **)e` loaded `T`'s size instead of a pointer: `*(unsigned char **)(b
  + 2)` read one byte (a linked-list walk lost the next pointer's high
  byte). A cast, or an integer address cast, to `T **` now points to a
  pointer, so `*`, `[i]` and `+ n` on it load and step over 16 bits.
- A pointer to a struct the file never defines (`struct opaque *p`, an
  opaque handle) failed to compile ("Unknown struct/union type") as soon
  as it was used; it can now be declared, assigned, compared, passed and
  cast. Pointer arithmetic on it is an error ("arithmetic on a pointer to
  an incomplete type"), as are `*p`, `p->m` and `sizeof`.

### Build: Alpine (musl)

- objdump45's terminal tree (`objdump45_tree.cpp`) includes `<sys/select.h>`
  and `<sys/time.h>` for `select` / `fd_set` / `timeval`: glibc declares
  them through other headers, musl does not, so the Alpine build (`make
  docker`) failed. Checked with Alpine 3.20 (GCC 13.2) and the latest
  (GCC 15.2): the tools, the libraries and the image build.

### Containers: the old declarations retired (#409)

- `lib/include/data_structures.h` (`sprite_vector_*`, `sprite_queue_*`,
  `sprite_hashmap_*`, never implemented) and its unbuilt
  `lib/src/data_structures.c` are removed: `<vector.h>`, `<ringbuf.h>`,
  `<set.h>`, `<map.h>` and `<hashmap.h>` are the library's containers.

### Containers: maps and hash tables (#407)

- `<map.h>`: `struct map` (on the sorted-array set) and `struct tmap` (on
  the red-black tree): `init(ksize, vsize, cmp)`, `put` (insert or
  replace), `get`, `erase`, `find`, `lower_bound`, `first` / `next`,
  `size`, `clear`, `free`. The sets' code: a set now has a key size.
- `<hashmap.h>`: `struct hashmap` and `struct hashset`, open addressing
  with linear probing, a tag byte per slot, tombstones, growth at 3/4;
  fixed-size or C string keys; `hash_bytes` / `hash_str` built in, or the
  program's hash and comparison (`stdlib/ct_hash.c`). Assembly
  (`stdlib_asm/hashmap.s45`).

### Containers: ordered sets (#403)

- `<set.h>`: `struct set` (a sorted array over `<vector.h>`) and `struct tset`
  (a red-black tree, elements that stay put) with the same struct methods:
  `init`, `insert`, `erase`, `find`, `lower_bound`, `first` / `next`,
  `size`, `clear`, `free`; a comparator or bytewise order. Assembly
  (`stdlib_asm/set.s45`, `tset.s45`).
- cc45: a struct method only declared in the struct (defined in another
  file or in assembly) is an extern of the calling file; the link failed
  with an undefined symbol before.
- `malloc`: taking a free block of exactly the size asked for lost the high
  byte of the next free block's address (the free list then pointed at a
  wrong page, and a later `malloc` / `realloc` failed or corrupted the heap).

### Containers: bit arrays and intrusive lists (#408, #406)

- `<bitset.h>`: `BITSET(name, nbits)`; `bs_set` / `bs_clear` / `bs_toggle` /
  `bs_test` (a constant index an expression on its byte, another a library
  call), `bs_set_all`, `bs_clear_all`, `bs_not`, `bs_set_range`,
  `bs_clear_range`, `bs_count`, `bs_any`, `bs_find_first_set` /
  `_clear`, `bs_and` / `bs_or` / `bs_xor`.
- `<list.h>`: intrusive `dlist` (circular, a sentinel head: push, insert
  after, remove without the list, pop, splice, foreach / foreach_safe) and
  `slist` (push, pop, remove, reverse); `container_of`.
- Assembly (`stdlib_asm/bitset.s45`, `list.s45`), zero page only, a section
  per function.

### Containers: a growable array and views (#404)

- `<vector.h>`: `vec_t` with `vec_push`, `vec_pop`, `vec_at`, `vec_back`,
  `vec_insert`, `vec_erase`, `vec_erase_unordered`, `vec_reserve`,
  `vec_shrink`, `vec_clear`, `vec_free`, `vec_sort` / `vec_bsearch` (qsort,
  bsearch); doubling growth by realloc. Assembly (`stdlib_asm/vector.s45`),
  a section per function.
- Views in the header (`static inline`): `span_t` and `strview_t` (`sv_from`,
  `sv_eq`, `sv_starts_with`, `sv_find`, `sv_sub`).

### cc45: typedef'd function pointers and function types (#402)

- A parameter of a typedef'd function-pointer type may go without a name in
  a prototype (`void g(fp);`, `void g(int, const fp, char);`); it gave
  "Expected parameter name".
- `fp *` (a pointer to a typedef'd function pointer) is a pointer to the
  2-byte function pointer: as a global or local (a parse error before) and as
  a parameter (before, taken for the function pointer itself: `(*pp)(x)`
  called the wrong address, `sizeof(fp *)` was wrong).
- `typedef int fn(int);` (a function type) parses; a parameter of it is its
  pointer, and `fn *p` is a function pointer.

### Containers: ring buffers and a priority queue (#405, #409)

- `<ringbuf.h>`: a deque of fixed capacity in the caller's storage
  (`rb_push_back`/`_front`, `rb_pop_front`/`_back`, `rb_front`, `rb_back`,
  `rb_at`, `rb_count`, `rb_full`, `rb_empty`, `rb_clear`; queue and stack
  macros), all `cap` slots used; and a 256-byte byte queue (`rbb_*`). One
  producer and one consumer need no lock (an `__interrupt` handler filling it
  while the program empties it: tested with a raster interrupt).
- `<pqueue.h>`: a binary heap (`pq_push`, `pq_pop`, `pq_top`, `pq_count`)
  with a comparator (called through a C shim, as `qsort`'s) or by bytes.
- Assembly, a section per function; shared helpers in
  `stdlib_asm/container.s45` (an element's address, copy, swap, compare).

### ca45: the quad instructions as the MEGA65 Book has them; bbr/bbs targets

- `orq`, `bitq` and `asrq` (the book's names; `oraq` stays), the book's
  `($nn)` and `[$nn]` operands (`ldq ($10)`, `stq [$10]`).
- A quad instruction takes only the book's modes: `adcq #5`, `ldq $36,x`,
  `cmpq ($10),y` and the like were assembled as NEG NEG and the 8-bit
  instruction, which the 45GS02 does not run as a 32-bit one; now an error.
- `aslq [$10]` was assembled as `aslq` (the operand dropped), `lda [$10],y`
  as `lda [$10],z`: errors now (`[$nn]` without `,z` only on a quad
  instruction).
- A `bbr`/`bbs` target can be an expression (`loop+3`, `*+5`); before, the
  `+3` was taken for a new line.
- objdump45 names them as the book does (`cmpq`, not `cpq`), joins NEG NEG
  to an instruction only in a quad mode, and `--source` writes `bitq`,
  `asrq`, `inq`, `deq` too.

### Benchmarks against the other 6502 C compilers (#129)

- `make bench` (`src/bench/run_bench.py`): gglabs' bench8 benchmarks, as
  c-bench-64 keeps them (downloaded at a pinned commit into `build/bench/`),
  built with cc45 and run in xemu at 1, 3.5 or 40 MHz; each result checked;
  sizes and times beside cc65's, llvm-mos's, Oscar64's, sdcc's, vbcc's and
  Calypsi's published results. cc45's harness (`main45.c`, `out45.c`) times
  with CIA 2's timers. doc/architecture/benchmarks.md.
- cc45: a `typedef` with several declarators (`typedef struct {...} R, *RP;`,
  `typedef int I, *IP, (*F)(int);`) gave "Expected ';' after typedef".
- cc45: `(*p)[i][j]` through a pointer to a 2-D array (`T (*p)[N][M]`, a
  `state_t *`) stepped the second subscript by 2 bytes, not by the element's
  size.
- cc45: a function whose multiply by a constant became a call of `__mul16y`
  (the factor in Y) did not list Y in `.reg_clobbers`, so ca45 kept a caller's
  index in Y across the call (seen at `-O0`).

### The language server works (#198)

- The server never started: the standalone `lsp-server/dist/server.js`
  imported files Node could not resolve (ES modules without extensions), and
  the VS Code extension started a `dist/server.js` its build never made. Both
  are now one esbuild bundle (CommonJS), the extension's with its data; the
  server speaks stdio when started without a transport (`node server.js`).
- Diagnostics come from the text being edited (cc45 `-c` / ca45 `-c` on a
  copy; asynchronous), not the file last saved; cc45's source excerpts and
  suggestions are no longer reported as errors; errors in an included file
  appear on line 1 with its name.
- The `m65.*` settings reach the server (`${workspaceFolder}` expanded; else
  the workspace's `bin/`, else the `PATH`).
- The workspace is indexed at start (go to definition and workspace symbols
  across files) and again when files change; `m65.indexer.exclude` works
  (`node_modules` was never excluded).
- Hover and completion from tables generated from the sources
  (`scripts/gen-data.mjs`): ca45's instructions with their modes, bytes and
  40 MHz cycles, its simulated instructions and directives, cc45's pragmas,
  the library's 670 functions; C keywords as cc45 has them (plain `int`
  unsigned, 2 bytes) and its extensions.

### objdump45 --html, --tree, --json: an inspector for objects (#201)

- `--html FILE`: one self-contained page showing everything in the files
  (objects, `.lib` members, PRGs, binaries, overlay files): a tree, the
  header, segments to scale, link sections, symbols, the functions' attribute
  records (convention, clobbers, base page), relocations, the disassembly with
  branches, jumps and calls followed by a click and each label's callers, the
  data, the call graph (call cycles marked).
- `--tree`: the same tree in the terminal, moved through with the arrow keys
  (open, close, scroll, Enter to a branch's target, Backspace back, `/` find);
  ANSI sequences, no curses library; not on a terminal, the tree as text.
- `--json`: the model both show.
- Checks per file: stores into the code, branches into an instruction, bytes
  in code that are no instruction, unknown relocation types, an interrupt
  handler calling a function with static allocation (which ln45 rejects),
  calls across conventions, a library's imports no member defines.
- `--compare A B`: sizes, symbols added / removed / changed (attributes
  too), relocations, each function's instructions diffed without addresses.

### objdump45 --cycles and --vice (#144)

- `--cycles[=MHZ]`: each instruction's cycles in the disassembly: the
  45GS02's at 40 MHz (MEGAcyc's measurements on a MEGA65, the prefixed quad
  and `[$nn],z` instructions with their prefixes), 3.5 MHz (the 65CE02's),
  1 / 2 MHz (the 6502's for its instructions), or the 6502's for `--cpu
  6502`/`6510`; `2/3` a branch not taken / taken, `4*` one more on a page
  crossing (at the 6502's speeds).
- `--vice`: the disassembly as VICE's monitor shows it (`.C:0801  A9 00
  LDA #$00`), to compare the two.
- `-d` shows a NOP before a `($nn),z` instruction as the `[$nn],z` it
  makes, one line (`ldq [$nn],z` after NEG NEG too).
- The NMOS cycle table is shared with tune45's 6502 (`src/main/CpuCycles.cpp`).

### objdump45 --source: assemblable ca45 source (#144)

- `objdump45 --source prog.prg` writes a PRG or binary as ca45 source that
  assembles back to its bytes: the code reachable from its BASIC stub's SYS
  target (else its start, and `--entry ADDR`) as instructions, labels
  (`L_xxxx`, or the program's / `-S` names; `L_xxxx+n` into an instruction),
  the names outside it as equates, the rest (and `--data A-B`) as `.byte`.
  `.abs` where ca45 would pick a base-page form, `ldq ...` for NEG NEG, and
  as `.byte` with the instruction in a comment: a 16-bit branch an 8-bit one
  reaches, the 6510's undocumented opcodes, `aug`. Checked on every opcode of
  each CPU and on programs cc45 made.

### objdump45 -S: ROM and I/O symbol files (#144)

- `-S FILE` (again for more): a symbol file's names for the operands and
  labels: `jsr CHROUT ; $ffd2`, `sta VIC4_BORDER ; $d020`. Lines of `$addr
  NAME [comment]`, VICE's `al C:addr .name`, or `NAME = $addr`.
- Shipped sets, the CPU's by default (`-S none`: none): `-S c64` (603: the
  KERNAL jump table, the BASIC V2 and KERNAL routines from Commodore's ROM
  source, assembled with ca45 to the ROMs' bytes, the RAM vectors and the
  I/O registers) and `-S mega65` (469: the jump table and every register of
  `<mega65.h>`), in `lib/symbols` (installed in `lib/cc45/symbols`), made by
  `tools/symbols/gen_symbols.py`.
- `make install` builds `lib45/libca45.a` first (a fresh tree's install
  failed: nothing built it).

### tune45 play of a C64 .sid (#393)

- `tune45 play tune.sid [--song n] [--length s|m:ss] [--wav f]` plays a PSID
  (or a simple RSID) as it is: its player runs as `import` runs it, and each
  SID write goes to reSIDfp at the cycle the tune made it. Raster tunes are
  called every 312 x 63 cycles (50.12 Hz PAL; 59.83 Hz NTSC) as on a C64, CIA
  tunes at their timer's rate. The header's SID model per chip (`--6581`,
  `--8580`) and clock (`--ntsc`); a second and third SID as their own chips
  (the second on the right; `--mono`). Until Ctrl-C without `--length` (a
  WAV is finished then). The four .sid test tunes match `sidplayfp` in
  tempo and pitch. `SidFile`: `PsidRunner` (a call at a time) and each
  write's cycle; `TuneAudio`: `SidChips`.

### ca45: equates follow the labels they name; --cpu 6502 sty zp,x; cbm_acptr

- `NAME = expr` was evaluated once, when first read: a label in it had its
  first-pass address, so after code before it shrank (forward branches sized
  16-bit at first) `lbl - 1` was off by the bytes saved; a redefined name
  took its last value everywhere. Each equate is now evaluated where it
  stands again as the addresses settle (`* - 1` its own address - 1) and
  holds from there on. Found assembling Commodore's C64 ROM source (#144),
  which now assembles to the ROMs' bytes. The library is unchanged.
- QuadMove (`lda`/`ldx`/`ldy`/`ldz` of four bytes → `ldq`) ignored
  `.noopt_start` / `.noopt_end`.
- A forward branch of exactly +127 was kept 16-bit (sized long at first, its
  target measured a byte further while it was); with `--cpu 6502` an error.
- `--cpu 6502` refused `sty zp,x` and `stx zp,y` (it checked their absolute
  forms, which only the 45GS02 has).
- `cbm_acptr()` / `cbm_k_acptr()` (`KERNAL_ACPTR`) called `$FF13`, where the
  MEGA65's ROM has nothing (`$FF $FF $FF`): ACPTR is `$FFA5`.

### ca45 SeqExtract: loops stay inline, .opt NoSeqExtract, self-modifying code (#394)

- Runs inside a loop (a label to a branch or `jmp` back to it in the same
  proc) are no longer moved into `BSR` routines: each time round the loop
  paid a `BSR` and an `RTS` for every run. `-Roptimizer` names each loop left
  inline. The library's code is 238 bytes (ZP) / 349 bytes (stack) larger.
- `.opt NoSeqExtract` … `.opt SeqExtract` keeps a region's runs inline while
  the rest of the file is still made smaller (other names are warned about).
- The listing (`-L`) shows each `bsr __seqx_N` call site and the routine
  under its name, instead of the source lines the runs came from.
- Self-modifying code: an instruction a store (or `inc`, …) writes into as
  `label+n` is left as written by every pass. SeqExtract moved it into a
  routine and put a `BSR` in its place, so `sta smc+1` patched the `BSR`'s
  offset (a call to a wild address), and the redundant-load pass trusted its
  operand (`lda #$00` patched to `lda #5`: a later `lda #$00` was dropped).
- What the registers hold is no longer carried across a `.noopt_start` /
  `.noopt_end` region: an `ldx #0` before it, `ldx #5` inside, and the
  `ldx #0` after it was dropped.
- Tests in `src/test/test_assembler.sh`.

### ca45: loads after instructions written as data are kept

- The optimiser kept what it knew of the registers across a `.byte` or
  `.word` among the code, so an instruction written as bytes went unseen:
  after `.byte $42,$42,$ea,$b2,$20` (`ldq [$20],z`, which loads X and Z) it
  dropped the `ldx #0` / `ldz #0` that followed as redundant (at `-O1` and
  up; mmsim's `tests/45gs02/quad.s` stored X=$BB and its ADCQ test failed).
  A data directive outside the `data`, `bss` and `zp` segments now ends what
  the passes know, as a label does. The standard library assembles to the
  same bytes. Test in `src/test/test_assembler.sh`.
- `make` with no target builds every tool again (`.DEFAULT_GOAL := all`):
  since the library rules came before `all:` (2026-08-23) it built only
  `lib45/lib45-common.a`.

### objdump45 --cpu: 6502, 6510 and 65CE02 code (#144)

- `objdump45 --cpu=6502|6510|65ce02|45gs02` (`--cpu CPU`) chooses the
  instruction set. objdump45 decoded only the 45GS02, which uses the 6510's
  undocumented opcodes for its own instructions: a C64 program's `LAX $10`
  came out as `smb2 $10`.
  - `6502`: the 151 documented opcodes (the ones `ca45 --cpu 6502` accepts);
    any other byte is `.byte`.
  - `6510`: those plus the 105 undocumented opcodes, each marked
    `; undocumented` (`lax`, `sax`, `dcp`, `isc`, `slo`, `rla`, `sre`, `rra`,
    `anc`, `alr`, `arr`, `sbx`, `ane`, `lxa`, `sha`, `shx`, `shy`, `tas`,
    `las`, `jam`, the `nop`s).
  - `65ce02`: no quad prefix; `$5C` is `aug`, `$EA` is `nop`.
  - Without `--cpu`, a `.prg` loading at `$0801` is decoded as 6510 code,
    with a note in the output.
- objdump45: a 16-bit branch's target is named (`bne $00cb ; <far>`).
  The name was looked up one byte past the target: `pc + 3` instead of
  `pc + 2`.
- `doc/bin/objdump45.md`: *CPU modes*. Tests: `test_objdump45.sh`.

### libca45: usable from a shared object and beside classes of the same name

- `lib45/libca45.a` is compiled with `-fPIC`, so a shared object can link it,
  such as mmsim's 45GS02 plugin for its dot-assembly (#117). The link failed
  with "relocation ... can not be used when making a shared object".
- Its only global names are the `ca45::` API. The archive is one object
  (`ld -r`), its other symbols renamed `__ca45_<name>` and its section groups
  removed. All of ca45's internal names were global. A program with a class of
  the same name (mmsim's MCP server has a `MachineState`) had the two merged:
  ca45's optimizer ran the program's `~MachineState` and crashed. ca45 links
  the plain objects (`lib45/libca45-int.a`).
- Tests: `test_install.sh` links the installed archive into a shared object
  and into a program with its own `MachineState` and `Logger`.

### ca45 --cpu 6502: output for the 6502 / 6510 (#384)

- `ca45 --cpu 6502` (or `6510`) and `.cpu 6502` in the source (the `.cpu`
  directive was ignored) make the output 6502 code. The optimizer rewrites
  only to the 6502's instructions: no `JSR` → `BSR`, `JMP` → `BRA`,
  SeqExtract routines, quad moves or `TAZ`/`TZA`. Every instruction must be
  one of the 6502's 151 documented opcodes. The 45GS02's own instructions
  and addressing modes, simulated instructions and a branch out of 8-bit
  range (which became a 16-bit branch) are errors at their line. `nop` is
  allowed (`$EA`; on the 45GS02 it is `eom` and refused).
- libca45: `AssembleOptions::cpu` and an `assembleLine` with a CPU, so a
  6502 machine's monitor can assemble with it.
- `doc/bin/ca45.md`: *Assembling for the 6502*; the JSR → BSR and JMP → BRA
  rewrites are documented there.
- Tests: `test_assembler.sh`; the `ca45lib` category checks the 6502 table
  against the 151 documented opcodes.

### ca45: .include, located include errors, source maps of included files (#381, #382)

- ca45: `.include "file"` inserts the file as `#include "file"` does. It was
  an unknown directive, ignored with a warning, so the file's code was left
  out. Like every directive it is lower case, and it must start its line: an
  upper-case `.INCLUDE` or one after a label is an error, not a dropped file.
- cc45, cp45, ca45: a preprocessor error is at the line it is about. A
  missing `#include` / `.include` / `#embed` file is reported at the line
  that names it, in that file. ca45 reported it at line 1 of the main
  source, cc45 with no location at all. The `#embed` errors now read
  `file:line: error: ...` like the `#if` ones.
- ca45 `--source-map`: each row is `<address>  <file>:<line>  <text>` (was
  `Line <n>`), the file relative to the main source's directory. A line of
  an included file was shown with the main file's text at that number, in
  the map and in the `-L` listing. The listing now puts a `File: <name>`
  heading before an included file's lines. `src/test/opsize.py` reads both
  forms.
- Tests: `test_assembler.sh` (`.include`, nested, missing, misplaced; the map
  and listing of included files).

### libca45: ca45's assembler as a C++ library (#117)

- `lib45/libca45.a` (`make libca45`; `make install` puts it in `$(PREFIX)/lib`,
  with `include/ca45/ca45.hpp` in `$(PREFIX)/include/ca45`) assembles 45GS02
  source held in memory. `ca45::assembleLine(line, buf, bufsz, currentAddr, &err)`
  assembles one line: the interface mmsim's ca45 back end needs for its
  dot-assembly. `ca45::assemble(source, options)` assembles a whole source
  (an origin, symbols, the optimizer's level: 0 by default). It is
  self-contained, prints nothing and reads no files, and ca45 itself is
  linked with it (`doc/bin/ca45.md#using-ca45-as-a-library-libca45`).
- ca45: `rtn #$12` (and `#%...`, `#2*4`) failed with "undefined operand":
  RTN's size check took only a decimal number.
- ca45: `bbr0 $12,$2010` (a bit branch to a number, not a label) branched
  as if to `$0000`.
- Tests: the `ca45lib` category of `bin/test_validation`, which assembles
  every instruction of the opcode table through the library; `test_install.sh`
  links a program against the installed library.
### cc45: a signed operand with a narrower unsigned one stays signed (#377)

- `(signed long)s * uc / 48` divided unsigned (21829 for -16), and
  `((signed long)c * u) >> 3` shifted unsigned: the product itself was
  computed as signed (a wider signed type holds every value of a narrower
  unsigned one), but the type the operation reported to the one around it
  was unsigned. It is signed now, as the code computes it, and a shift has
  its left operand's signedness. Folded constants the same:
  `(signed int)-80 / (unsigned char)20` is -4 (was 3272).
- Test: `test_signed_mixed_xemu.c` (both conventions).

### cc45: a declarator's name in parentheses, void (f)(int) (#376)

- `void (f)(int);` and `int (x);` were errors ("Expected variable name"):
  the parentheses around a declarator's name only group (C17 6.7.6) and
  are dropped, for functions (prototypes and definitions, at file and
  block scope), variables (each declarator of a list) and parameters. They
  keep a function-like macro `f` from expanding: the usual way to declare
  the function a macro of its name wraps.
- `__fastcall__` may follow the return type: `void __fastcall__ f(int)`,
  `void __fastcall__ (f)(int)`.
- `<audio_tune.h>` declares `(tune_play)`, `(tune_play_far)`, `(tune_queue)`
  and `(tune_queue_far)` so: tune45's macros of those names for coded tunes
  (its `music.h`) no longer depend on the order of the includes.
- Test: `test_paren_declarator_xemu.c` (both conventions).

### cp45: #if evaluates C's whole expression grammar (#375)

- `#if` (cc45, cp45, and ca45 through the same preprocessor) parsed only
  `! - + * / + - == != < > <= >= && ||`: at `%`, `&`, `|`, `^` or `~` it
  stopped and took the left operand (`#if 150 & 1` was true), and `<<`/`>>`
  were read as two relational operators. Now C's grammar (C11 6.10.1, 6.6):
  `~ % << >> & ^ | ?:` too, with C's precedence; `intmax_t` values, or
  `uintmax_t` for an unsigned constant (`-1 > 0u`); character constants;
  `0b` constants. `&& || ?:` evaluate only the operand that decides.
- What the grammar doesn't take is an error naming the line (`#if 1 +`, an
  unknown operator, a call of an undefined macro, a string, `1.5`, a zero
  divisor) instead of being ignored. A skipped group's `#if`/`#elif` is not
  evaluated.
- Test: `test_pp_if_ops.c` (`test_compiler.sh`).

### cc45: assignment to a member of a struct at a cast constant address (#378)

- `(*(struct s *)ADDR).m = v` stored through the address of a temporary
  holding the pointer (corrupting another variable) instead of through the
  pointer: `(*p).m` took the by-value path of `f().m` / `(a + b).m`.
  Reading the member was right. Test: `test_struct_at_addr_xemu.c`.

### TGI fill patterns; gets, gets_s, heapfree, ftoa; stdin reads the keyboard

- `<tgi.h>`: `tgi_setpattern` (8x8 colours, a transparent colour or none),
  `tgi_setpattern_mono` (8 bytes of bits, fg and bg or transparent) and
  `tgi_setsolid` choose what `tgi_bar` fills with (a cc45 extension,
  `stdlib_asm/tgi_pattern.s45`, linked only when a pattern is set). The
  pattern, anchored to the screen, is copied by DMA from a strip in the
  screen's layout: a character column a job, single pixels by the DMA's
  step options, a transparent colour by its transparency; both drivers.
- `<stdio.h>`: `gets`, `gets_s` (C11's). stdin could not be read at all
  (`cbm_read` refused handle 0): it now reads a typed line (keys by
  `getchar`, echoed, DEL, RETURN), so `fgets(stdin)`, `fgetc(stdin)` and
  `scanf` work too.
- `<stdlib.h>`: oscar64's `heapfree` (`_heapmemavail`) and `ftoa` (`%g`).
- Examples: `tgi_demo`'s fill pattern page (`make patterns` for it alone;
  screenshots in `doc/examples`); `stdlib_h`'s `test_gets` and `test_ftoa`.
- Test: `test_tgi_pattern_xemu.c`.
### conio's full-colour mode in assembly

- `fcm_enable`, `fcm_disable`, `fcm_putch`, `fcm_cputs`, `fcm_fill_rect`,
  `fcm_set_line_color`, `fcm_putglyph`, `fcm_getattr_xy`,
  `fcm_set_cache_size` and `fcm_is_enabled` are assembly
  (`stdlib_asm/conio_fcm.s45`, `__fastcall__`): 2.7 KB of code and 1 KB of
  BSS instead of 4.7 KB and 1.5 KB. `fcm_cprintf` stays a C wrapper.

### cbm.h's cc65 KERNAL functions, joystick.h, sleep, getopt, adler32

- `<cbm.h>`: cc65's `cbm_k_acptr`, `cbm_k_basin`, `cbm_k_bsout`,
  `cbm_k_ciout`, `cbm_k_ckout`, `cbm_k_clall`, `cbm_k_clrch`, `cbm_k_getin`,
  `cbm_k_iobase`, `cbm_k_listen`, `cbm_k_load`, `cbm_k_save`,
  `cbm_k_scnkey`, `cbm_k_second`, `cbm_k_settim`, `cbm_k_talk`,
  `cbm_k_tksa`, `cbm_k_udtim`, `cbm_k_unlsn`, `cbm_k_untlk`, `cbm_load`,
  `cbm_save`, `get_tv`, `waitvsync` and `_oserror`, in assembly through
  `__rom_call`; the header declares the existing `cbm_k_` functions of
  `stdio.h` too. The header's earlier `cbm_load(addr)` is gone: cc65's
  `cbm_load(name, device, data)` has its name (`cbm_k_load(0, addr)` does
  what it did).
- `<joystick.h>` is cc65's API over `input_joy` (assembly): `joy_install`,
  `joy_read`, `joy_count`..., the `JOY_UP(v)` macros. It replaces the
  unimplemented `sprite_joystick_*` declarations. `input_joy` is
  `__fastcall__`.
- `<unistd.h>`: `sleep` (assembly, frames of `clock()`) and POSIX `getopt`.
- `<zlib.h>`: `adler32` in assembly.
- Test: `test_cc65_more_xemu.c` (`cbm_save`/`cbm_load` on a D81).

### cc65's string, stdlib, ctype and standard-C gaps; crc32; serial.h

- `<string.h>`: `strcasecmp`, `strncasecmp`, `stricmp`, `strnicmp`,
  `strcasestr`, `strlwr`/`strlower`, `strupr`/`strupper`, `stpcpy`,
  `bzero`, `strcoll`, `strxfrm` (assembly), `strndup`, `strqtok` (C).
- `<stdlib.h>`: `ultoa` (an entry of `ltoa`), `posix_memalign`, cc65's
  `_heapmemavail`, `_heapmaxavail`, `_heapblocksize`, `_heapadd`,
  `_randomize`, `_swap`, `getenv`/`putenv`, `system` (none to run),
  `EXIT_SUCCESS`/`EXIT_FAILURE`. `<ctype.h>`: `isascii`, `toascii`.
- New headers: `<inttypes.h>` (the `PRI`/`SCN` macros, `imaxabs`, `imaxdiv`,
  `strtoimax`, `strtoumax`), `<signal.h>` (`signal`, `raise`; `abort` raises
  `SIGABRT` in a program that uses them), `<locale.h>` (the "C" locale).
- `<time.h>`: `strftime` (all of C99's conversions, ISO weeks too),
  `clock_gettime` / `clock_getres` / `clock_settime` (`CLOCK_REALTIME` the
  RTC, `CLOCK_MONOTONIC` the frame counter), `tzset`.
- `<zlib.h>`: `crc32` in assembly (zlib's CRC-32, a 64-byte table).
- `<serial.h>`: cc65's serial API in assembly on the MEGA65's buffered UART
  at `$D0E0` (every `SER_BAUD_` rate, 8N1), which xemu's `-serialtcp`
  connects to a TCP socket.
- Tests: `test_cc65_gaps_xemu.c`, `test_serial_xemu.c` (an echo server,
  `src/test/serial_echo.py`).

### conio: all of cc65's conio, in assembly

- `<conio.h>` has the rest of cc65's conio: `gotox`, `gotoy`, `cputc`,
  `cputcxy`, `vcprintf`, `cgetc`, `cgets`, `cscanf`, `vcscanf`, `cpeekc`,
  `cpeekcolor`, `cpeekrevers`, `cpeeks`, `cursor`, `bgcolor`, `bordercolor`,
  `chline`, `chlinexy`, `cvline`, `cvlinexy`, `cclear`, `cclearxy`,
  `screensize`, `cputhex8`, `cputhex16`, and the `CH_HLINE`... line
  characters; `textcolor` returns the old colour. All in assembly
  (`stdlib_asm/conio.s45`, linked per function) but the variadic `cprintf`,
  `cprintfxy` and `cscanf`; `conio_set_width` moved there from C.
- The earlier names are entries of the cc65 functions: `putch` is `cputc`,
  `getch` `cgetc`, `textbackground` `bgcolor` (it returns the old colour
  now, and keeps all 8 bits), `cursoron`/`cursoroff` `cursor`.
- `cprintf` formats through `vcprintf` at the cursor: no 256-character
  limit, and `%f`/`%e`/`%g` work (before, they printed nothing).
- `'\r'` goes to column 0 instead of starting a new row, so cc65's
  `"\r\n"` is one new row; `'\n'` still starts a new row at column 0.
- `input_wait` and `input_waiting` are `__fastcall__`: stack-mode programs
  using `cgetc`/`kbhit` no longer get two thunks.
- Test: `test_conio_cc65_xemu.c`.

### cc45 reads the library's ZP routines from c45_stack.lib (#374)

- The routines a call without a declaration (an implicit declaration,
  `__builtin_alloca`, `__builtin_setjmp`...) calls the ZP way in a
  `-fno-zpcall` file are no longer a hand-kept list in `IRBuilder.cpp`
  (`isLibraryZpRoutine`), which fell behind when the tune player added
  routines: cc45 reads them from the `c45_stack.lib` it links, the text
  exports whose function attributes say ZP convention (`-vvvv` names them).
  `test_libcall_conv.sh` checks the list has every ZP routine of
  `lib/stdlib_asm`.

### tune45 coded data: the player reads it as it plays

- `tune45 convert --coded` writes each tune's data coded where that is
  smaller (`--coded-all`: every tune's; plain by default, `list` giving
  what coding would make of it): its events' repeats found again as
  patterns across the voices (transposed, nested two deep, called by
  number), each kind of field Huffman-coded in its own code, instruments
  as entries of their groups' dictionaries. The player decodes it bit by
  bit where it lies, nothing unpacked: a voice's place is a byte and a bit
  (its pattern returns and loop point too).
- The four .sid test tunes, each its whole song: Commando 10.3 KB (23.5
  plain), Monty on the Run 9.2 KB (20.0), Cybernoid II 10.0 KB (24.3),
  Wizball 6.3 KB (14.0): about pack45's size of the plain data. A
  generated tune: 424 bytes (2872).
- The reader is a library member of its own (`tune_code.s45`: 1438 bytes,
  306 of RAM), linked by `tune_codec`, which `music.h` has `tune_play` /
  `tune_play_far` / `tune_queue` call when a tune is coded; the player
  reaches it through vectors (a coded tune without it plays nothing). A
  program with plain tunes alone: the player 321 bytes larger (the codes'
  numbers at its reads, loop points, the vectors). An update on coded data
  1.25-2.6 times as long on average, at most 1.4 ms at 40 MHz (plain 0.5).
  The xemu traces run each tune plain and coded; the four .sid imports
  checked in xemu too (from their start and across their loop points).
- The hard restart's look ahead now follows pattern calls and ends exactly
  (a copy of the voice's pattern), in plain data too.

### tune45 loop points; the .sid import finds the tune's loop

- `|:` in a voice: its loop point (`$8C`): a looping tune goes on from
  there at its end, an intro before it; voices may loop from different
  ticks, their loops as long. v1's has the tempo there after it. Player
  and model checked in xemu (the synth and digi test tunes).
- The .sid import runs the player up to `--search` seconds (900) and looks
  for the shortest period that what plays keeps to the end (gates,
  waveforms, envelopes, filter; the pitch within a semitone, free-running
  vibratos, arpeggios and sweeps let pass; the pulse width not compared):
  the tune loops there, each voice from its first note in the period, its
  instrument, arpeggio, pulse width, cutoff and tempo restated. Gone silent,
  it ends. The four test tunes: Commando every 236.2 s, Monty on the Run
  350.7 s, Cybernoid II 345.6 s, Wizball 214.9 s; each now its whole song,
  playing on for ever (14-24 KB of data written out). `--no-loop`: as
  before.

### Pulse-width cycles

- Instruments: `pwlo=` / `pwhi=` a pulse-width cycle's limits (its sweep
  turning at them; 19-byte instruments in a tune using one), `pwsaw` a
  sawtooth (from the top back to the bottom); with `pwrun` running on
  across notes. Player and model checked in xemu.
- The .sid import finds a voice's cycle (a triangle or a sawtooth) and
  simulates its pulse width as the player would run it, running on or
  begun again at each note, a `pw:` where it strays: the way with fewest.
  The pulse width 3-6 times closer to the original's on three of the four
  test tunes (the fourth as close); their data from 19% larger to 23%
  smaller.

### tune45 patterns called transposed

- `*name+5`, `*name-2*4`: a pattern played so many semitones up or down
  (`$8B offset n t`; its notes and legato notes; SID voices). The player
  and its model checked in xemu; `pwrun` and `cutrun` instruments too (a
  note leaves the pulse width or cutoff as it is).
- The .sid import finds repeats by their notes' intervals: a phrase at
  another pitch is called transposed. Its search is by bytes, made with and
  without transposition, the smaller kept: 3 minutes of the four test
  tunes 7-9% smaller again (one alike), their traces unchanged.

### tune45 import of a .sid: its repeats as patterns

- The runs of tokens repeated (a suffix array's maximal repeats, the one
  that saves most first, its non-overlapping copies called; `*p*n` for
  copies running on) become patterns; the text plays as written out
  (register traces alike over 3 minutes of four tunes). Their data: 39-61%
  over 3 minutes (packed, about as before). `--no-patterns` writes it out.

### tune45 import of a .sid: closer to the original

- Measured against the originals' own register writes played through the
  same reSIDfp (four classic tunes, tested locally, not in the repo): notes
  0.90-0.97 alike, loudness 0.94-0.99 (were 0.84-0.90 and 0.53-0.98).
- A note lasts to the next, its release included (what a player does to it
  then is kept; the instrument `tail`); a player's hard restart is `hr=`
  (a one-frame note's attack no longer lost to the SID's envelope);
  two-note arpeggios; legato notes at the pitch's jumps; vibrato with its
  depth and speed; the pulse width and cutoff as straight lines (`pwm`
  `free`, `fsweep`; `pw:` and `cut:` where they turn); sweeps of players
  called several times a frame scaled; their timing kept by `tempo:`.
- The tune player: `tail` (effects through the release), `free` (a pulse
  width sweep without bounces), `vspeed=1-16` (a slower vibrato), `arp2:`,
  `pw:` and `cut:`. Player and model checked in xemu.

### tune45 import of a C64 tune (.sid); legato notes

- `tune45 import tune.sid` (`--song`, `--seconds`): a PSID (or simple
  RSID) run on an emulated C64 (`SidFile.cpp`: an NMOS 6502 with the
  undocumented opcodes and decimal mode, passing Klaus Dormann's functional
  and decimal tests; the I/O players read; KERNAL stubs), init then play
  or the interrupt handler init installed, at 50/60 Hz or the CIA timer's
  rate; the SID writes made text (`TuneSid.cpp`): notes by the gate (hard
  restarts too), instruments by the registers at a note's start (pulse
  sweep, the filter), wave tables of a note's first frames (drums),
  arpeggios, legato notes. Tests: PSIDs made by the test (a frame and CIA
  timed).
- `~note:ticks` in a SID voice: a legato note (`$88 n d`: the pitch
  changes, the note goes on). Player and model checked in xemu.

### tune45 import of XM, S3M and IT

- `tune45 import` reads FastTracker 2 XM, Scream Tracker 3 S3M and Impulse
  Tracker IT (`TuneTracker.cpp`) into the MOD structures: notes as MOD
  periods with each sample's tuning, 16-bit/stereo/delta/IT-compressed
  samples to 8-bit mono, ping-pong loops unrolled, instruments' note maps
  resolved, effects and the volume column as ProTracker's (speed over 31 as
  its own effect), patterns of any length; then `--report`, `--audition`,
  `--extract` and the text as for a MOD. Over 12 channels of SID notes: the
  busiest 12. Checked against libopenmpt on 24 public-domain modules
  (lengths and sample data); tests: an XM, S3M and IT made by the test.

### The tune player: controls for a game

- `tune_volume(0-15)` and `tune_fade(frames, volume)` / `tune_fading`: the
  music's volume (the four SIDs' $D418 volume, the rest kept; the digi
  voices', 17 a step), a fade stepped by `tune_update`.
- `tune_borrow(voice, frames)` / `tune_return`: a voice lent to the
  program's sound effects (no register or filter routing writes from the
  music meanwhile; back, it sounds from its next note).
- `tune_queue(tune, bar)` / `tune_queue_far` / `tune_queued`: the next tune
  started at the playing one's bar line; tune45 writes `TUNE_<NAME>_BAR`.
- Tested in xemu in both conventions (`api_xemu.c`).

### tune45 patterns

- `pattern <name>: <tokens>` and `*name` / `*name*3` in a voice (SID or
  digi): in the data once, called ($86 offset times) and returning ($87);
  the hard restart looks into, round and out of them. The player and its
  model checked against each other in xemu (the synth and digi tunes).
- MOD import: a voice's part of a MOD pattern played more than once is a
  pattern, called where it plays; the four test MODs' data to 27-63%, their
  register traces unchanged.

### The tune player: pitched and looping samples, a voice's volume, a stop

- Digi voices: `name:note:ticks` plays a sample at a note (`sample ...
  note=c4` the note it sounds at its rate): one copy in the bank, a table
  entry a pitch at its rate. `sample ... loop[=s]` loops it (the audio DMA's
  loop: from the loop's start to its end) until `-:ticks` (the channel
  stopped) or the next hit. `vol:0-64` the voice's volume (times
  `tune_digi_volume`'s), at once for the sample sounding. Hits past 127
  (`$84 h d`, up to 256). The data: 9-byte sample entries (flags bit 4; the
  7-byte ones of before still play). The player and its model, checked
  against each other in xemu (`digi.txt`).
- MOD import uses them: a kept sample is one WAV, hit at its notes; its loop
  a loop; a cut or a SID note on its channel a stop; the sample's volume, C
  and the volume slides `vol:` (only volume on SID voices is lost now). The
  64 KB is far further: of the four test MODs, two kept every sample, the
  others one sample less.

### tune45 import of a MOD: the samples weighed for the SID

- `tune45 import song.mod -o song.txt`: the MOD as tune45 text. The rows
  in play order (jumps, breaks, pattern loops and delays) a tick each,
  speed and BPM as the frames a tick and `tempo:`; a channel a `v` voice
  for its SID instruments' notes (at the sample's own pitch, the report's
  instrument with hr=1) and a `d` voice for its kept samples (a WAV a note,
  in `song_samples/`; a silent hit stops one at the channel's SID note);
  arpeggio, tone portamento (a glide), vibrato (an instrument variant),
  note cuts carried over, the rest counted in a comment. The verdicts are
  the best guess, or `--choices`; the best guess makes SID instruments of
  the biggest kept samples while they are over the 64 KB bank.
- `tune45 import song.mod --report`: a MOD (ProTracker and its kin, the
  15-sample Soundtracker files) read, and each sample measured at the
  period the song plays it at most: its pitch and how clear it is, how
  much of it repeats, its harmonics against the SID's waveforms (and
  through the low-pass), its timbre and pitch over time, its envelope as
  AD/SR, and what the song does with it. A score gives the verdict: a SID
  instrument, approximately one, or a sample to keep (drums, voices,
  chords, timbres the SID is far from); the summary counts the digi
  voices the kept samples need. `--extract <dir>` writes the kept samples
  (`--all`: every used one) as WAVs with their loop, for `sample` lines.
- `--audition [n]`: each sample (or sample n) at up to four of its notes:
  the original as the audio DMA plays it, the SID's stand-in (the report's
  instrument through the player's model and reSIDfp), then both, the
  original left and the SID right; each part as loud as the others. At a
  terminal (or `--ask`) it asks after each sample: a SID instrument or
  keep the sample (again, each part alone, back, quit), the answers saved
  as given to `--choices <file>` (default `song.choices`); `--report` and
  `--extract` take the choices as the verdicts.
- Tested on a MOD made by the test (`test_tune45.sh`).

### sprites.h: the hardware sprites

- `<sprites.h>` is now a library for the VIC-IV's 8 hardware sprites
  (`lib/stdlib_asm/sprites.s45`, assembly, linked per function): images
  anywhere in the first 4 MB through 16-bit pointers (`sprite_image`),
  positions with their 9th and 10th bits (`sprite_pos`, `sprite_move`),
  show/hide, colours, hi-res / multicolour / 16-colour, expanded, 64-wide and
  tall sprites, priority, SPR640, V400 rows, tiling, the second colour set,
  alpha blending, the sprites' palette bank, the hardware collisions and a
  box test (`sprite_overlap`); `sprite_init` / `sprite_done` save and restore
  the registers. The earlier header declared an unimplemented software-sprite
  API. `examples/c/invaders` and `text_scroller` use it; the new
  `examples/c/sprite_demo` is a short movie using every feature ("The
  Farmer and the Fish": a lake rippling by palette changes, the sun and its
  glint, a fish caught; `make check`). Test:
  `test_sprites_xemu.c`.

### unpack() in assembly; unpack_to; pack45 documented

- `<unpack.h>`'s decoder is assembly (`lib/stdlib_asm/unpack.s45`, was
  `stdlib/unpack.c`): literals up to 16 bytes copied by the CPU, longer ones,
  fills and repeats one DMA job each; about 30% faster on the test stream and
  214 bytes smaller. New `unpack_to(src, dst)` unpacks to `dst`, the stream's
  own destination ignored. Both are callable from assembly (the addresses in
  `$10`-`$13` / `$14`-`$17`, `jsr ___unpack` / `___unpack_to`, the count in Q).
- `doc/bin/pack45.md`: a file unpacked in place, packed data inside a
  program (`--raw` and ca45 `.incbin`), calling the decoder from assembly;
  pack45 in the README's tool list.

### asmCvt45: BSA, the Bit Shift Assembler (#371)

- `asmCvt45 -f bsa` / `-t bsa` (`.bsa`, `.src`): BSA's syntax read by its own
  rules (bsa.c 03-Mar-2025): its expression priorities and tight `<` / `>`,
  MODULE locals, BSO `nn$` labels, MACRO / ENDMAC, `#if` / `#ifdef`, the BSS
  pointer, every data form as the bytes BSA makes (`.PET`, `.DISP`, `.QUAD`,
  `.REAL`, `.BITS`, packed words, ...), `^` forced 16-bit operands, `LBNE`.
  Written with `.CPU`, a `.STORE` of the program, `.FILL n (v)`, and ca45's
  `<` / `>` made BSA's. Checked byte for byte with BSA itself, both ways and
  with ca65, ACME and KickAssembler; a native BSA program and its bytes are a
  `test_asmCvt45.sh` fixture, and every test source round-trips through BSA.
- All writers: a forced 16-bit operand (`lda.abs`) in each target's spelling
  (ACME `lda+2`, ca65 `a:`, BSA `^`; the ca65 and ACME readers take theirs
  back); ca45's `lo()` / `hi()` / `bank()` / `bit()` / `bits()` as operators
  (they reached the other assemblers as unknown functions). KickAssembler:
  a comparison used as a number is warned (it is a boolean there).
- ca45: a bare `rtn` was sized as two bytes and written as one: the code after
  it came a byte late, after a stray `$00`.

### ca45: .extern after a label; .align at link time (#372, #373)

- An `.extern` after the file's own definition of the label replaced the
  label's symbol with an import placeholder: the label moved into the code
  segment and its references were relocated against it (#372). It is the
  definition now, as with the `.extern` first.
- `.align` in an object's text, data or bss aligned only within the object:
  ln45 aligns an object's part of a segment by the weak absolute
  `cc45.align.<segment>`, which cc45 exported for `_Alignas` but ca45 not
  for `.align` (#373). ca45 exports it now (the largest `.align` per segment).

### basic45 --data-loader (#370)

- `basic45 --data-loader game.prg` writes a BASIC program that POKEs the
  machine code from `DATA` lines and SYSes it (a type-in listing):
  `--hex`, `--checksum` (per line, a mistyped line stops the loader before
  the SYS), `--per-line`, `--start`, `--increment`, `--no-sys`,
  `--load-at` (a raw binary, or the code elsewhere). Built like any program
  or written as source (`-o x.bas`). The loader sets `BANK 0` (BASIC 65's
  POKE and SYS use the bank); code over the loader is refused.
- `--load` takes `$2001` too (a `$` read as 0 before).

### disk45: TAP images decoded as the KERNAL writes them (#142)

- TAP reading did not work: the decoder looked for a pilot tone of long
  pulses (it is short pulses), ignored the byte markers, the countdowns and
  the checksums, and found no files on a tape in the KERNAL's format. It is
  rewritten from the format: byte markers, odd parity per byte, the
  `$89..$81` / `$09..$01` countdowns, the checksum per block, the two copies
  of each block.
- C64, VIC-20 and C16 / Plus 4 tapes (TAP version 2, half-waves): the
  pulse classes are calibrated from each pilot tone, in the platform's
  ratios (1 : 1.4 : 1.8, or 1 : 2 : 4 for the C16), so NTSC machines and
  fast or slow tapes read too; `--tap-timing=c64|vic20|c16` overrides.
- A block bad in its first copy is read from its second; bad in both, the
  file is damaged: `list` shows `*PRG`, `info` says why, `extract` refuses
  it. `info` shows each file's state and the timing used (and the data size,
  which was 0).
- SEQ files on tape (a type-4 header and type-2 blocks) are read.
- `src/test/make_tap.py` writes TAPs in the format (C64, VIC-20, C16, speed,
  jitter, damaged copies) for the new `test_disk45.sh` checks.

### The tune player: tempo changes

- `tempo:f` in a voice (`v1:`...): the tune's frames per tick from that
  tick on (`$85 lo hi` in the stream; the player and its model). A tune
  with changes starts each time round at its own tempo (tune45 puts it at
  `v1`'s start); `list`, `play` and the digi cut-short warning count the
  changes. Tested byte by byte (`test_tune45.sh`) and in the synth tune's
  trace against the player in xemu (`test_xemu.sh`).
- `examples/c/drums`: the groove twice, speeding up a beat at a time under
  a snare roll into a faster part (four on the floor, a pumping bass,
  repeated notes, chords on every beat) twice, slowing back; round.

### The tune player: digi voices (samples on the audio DMA)

- `sample <name> <file> [rate=] [gain=] [from=] [len=]` lines (WAV, AU,
  MP3; more by ffmpeg; made 8-bit at the lowest rate that keeps them, at
  most 12000 Hz, unless `rate=`; from/len in seconds cut one hit out of a
  kit) and `d1:`-`d4:` voices: `kick:2`, `kick+snare:2` (samples
  hit together, mixed by tune45 into one, each combination once), `r:` and
  `~:` letting a sample ring on. A channel plays one sample, so the next
  hit cuts the last short: tune45 warns of each such hit and by how much.
- The player: a digi voice's hit sets its channel (`tune_digi_channels`'
  first + the voice; the rest stay the program's) up as `digi_play` does
  and starts it, from the samples at `tune_samples(addr)` (chip RAM, at
  most 64 KB, not across a bank), at `tune_digi_volume`. tune_stop stops
  the channels. The data: the digi voices' count in the flags' bits 1-3
  (0 in all older data), their streams and a sample table after the SID
  voices'. Code 3236 bytes (583 more), state 622.
- tune45: `convert` writes the samples (`tune_sample_bank` in C and asm,
  `--samples <file>` with `--bin`); `play` mixes them in as the audio DMA
  plays them; `list` shows the hits; `trace` the audio DMA's registers
  (`--samples-at`, `--digi-first`); the `--emulator` player sets them up.
- Tests: the data, `--samples`, the warning, the mix, the errors
  (`test_tune45.sh`); the model's audio DMA registers against the player's
  in xemu (`___digi_regs`, weak, into RAM), from channel 2 with a voice
  left out, in both conventions (`test_xemu.sh`).
- Example `examples/c/drums`: a filtered bass, a wave-table lead, chords and
  two digi voices of a CC0 kit (freesound, `samples/SOURCE.txt`); its check
  reads the drum channels' sample addresses back from the audio DMA in
  xemu (`test_examples.sh`). (xemu leaves a channel's "stopped" bit clear
  when its sample ends, so `digi_playing` stays 1 there.)

### The tune player: filter, wave tables, hard restart

- Instruments take `hr=n` (hard restart: n frames, 1-3, before the voice's
  next note, not a tie or a rest, the gate off and AD/SR 0, so every attack
  starts from rest), `filter=lp|bp|hp|notch` (or joined by `+`) with
  `res=`, `cutoff=` (hex) and `fsweep=` (a frame, stopping at the ends): a
  note sets its chip's filter and routes its voice, the volume in $D418
  kept from the shadow; an unfiltered note takes its voice out), and
  `table=` a wave table: `wavetable <name> <wave[:semitones]> ... [loop n]`,
  a waveform and pitch a frame from the note's start. Waveforms may be
  joined by `+` (`pulse+saw`).
- The data: instruments of 17 bytes, their size in the header's byte 5
  (0, as all data before, is 10 bytes: older tunes and `--bin` blobs still
  play), the wave tables after them. The player's code grows 750 bytes
  (to 2653), its state 159 (to 583).
- tune45's model (play, trace) does the same; `trace` starts from
  sid_init's volume. Tests: the data and the errors (`test_tune45.sh`);
  the model against the player in xemu, SID 1's 25 registers now, with a
  tune of all three, in both conventions; the hand-made tunes of 10-byte
  instruments (`test_xemu.sh`).

### pack45 --best: an optimal parse

- `pack45 --best` packs with an optimal parse (the cheapest way to the
  end from each position: a fill, a repeat of any length up to the longest
  near and far ones, or literals) instead of the greedy one: a few per cent
  smaller (2.7% on The Fading Deep's art), about five times slower. The same
  format 1, unpacked by the same `unpack()`; the in-place offset is worked
  out as before. `pack45::pack(data, dest, best)`.
- Test: the round trips again with `--best`, never longer than greedy
  (`test_compiler.sh`).

### pack45 --suggest-rate: how low a sound's sample rate can go

- Sampled sound does not pack (LZ finds no repeats; a coder spends the same
  bytes on every sample): fewer samples is what makes it smaller.
  `pack45 --suggest-rate <sound.wav> ...` reads each WAV (PCM 8/16/24/32
  bits, 32-bit float, mixed to mono), measures its spectrum and names the
  lowest usual rate (4000 .. 48000 Hz) whose pass band holds 99.9% of its
  energy (`--keep PCT`), with its size at 8 bits and the audio DMA's rate
  value. `--max-rate HZ`: the rate the program plays at, so that a
  recording's hiss above it does not count.
- Test: a tone, noise, the cap and a file that is not a WAV
  (`test_compiler.sh`, `src/test-resources/pack45/`).

### tune45 sample: sampled sound as the audio DMA plays it

- `tune45 sample <file>` plays 8-bit samples at their rate (`--rate`),
  each held to the next as the audio DMA does, through the same players as
  `play` or into a WAV (`--wav`): a pack45 stream unpacked, raw samples, or
  a sound file (WAV, AU, MP3; MP4 and more by ffmpeg) made into samples as
  `pack45 --sound` does, at the suggested rate unless `--rate`.
  `--unsigned`, `--max-rate`.
- Test: a sound and its samples packed by pack45 play the same, a quarter
  of a second at 48 kHz; the error without `--rate` (`test_tune45.sh`).

### pack45 --sound: AU, MP3 and MP4 to samples for the audio DMA

- `pack45 --sound <sound> <output>` converts a sound to 8-bit samples at
  `--rate HZ` or the suggested rate (mixed to mono, low-passed at 0.45 of
  the rate, resampled); `--unsigned`, `--normalise`; with `-d` packed as
  any file. `--suggest-rate` reads the same formats.
- Reads WAV and AU (mu-law, A-law, PCM, float) itself, MP3 by minimp3
  (CC0, `third_party/minimp3`, built in), and MP4/M4A or anything else
  through `ffmpeg` when it is on the PATH.
- Test: AU and MP3 tones, the samples' count, a packed sound's round trip
  (`test_compiler.sh`).

### cvt_asm is now asmCvt45

- The assembler source converter follows the toolchain's `<name>45` naming:
  `bin/asmCvt45` (was `cvt_asm`), `doc/bin/asmCvt45.md`,
  `doc/architecture/asmCvt45-guide.md`, `src/main/asmCvt45_main.cpp`, the
  tests `src/test/test_asmCvt45.sh` and `src/test-resources/asmCvt45*/`, the
  man page `asmCvt45.1`, log lines `[asmCvt45:LEVEL]`.
- Its configuration file is `.asmCvt45rc`; a `.cvtasmrc` is still read when
  there is no `.asmCvt45rc`. `make uninstall` also removes an installed
  `cvt_asm` and its man page. Scripts calling `cvt_asm` need the new name.

### basic45: numbered programs; BASIC 65's $CE functions

- A classic numbered listing (`10 PRINT "HI"`) was stored with its number
  as part of the line's text (line 10 holding `10 PRINT "HI"`, a
  `?SYNTAX ERROR`), without a message. A program whose lines start with
  numbers is now a numbered program: the lines keep their numbers, which
  must ascend; a line without one and a jump to a line that does not exist
  are errors. Labels still work in it.
- BASIC 65's two-byte functions (`$CE xx`) were missing, and were written as
  variable names without a message (`print pot(1)` became the array
  `PO(1)`): `POT`, `BUMP`, `LPEN`, `RSPPOS`, `RSPRITE`, `RSPCOLOR`, `LOG10`,
  `RWINDOW`, `POINTER`, `MOD`, `PIXEL`, `RPALETTE`, `RSPEED`, `RPLAY`,
  `WPEEK`, `DECBIN`, `STRBIN$`, `HASBIT`, `RPT$`, `RDISK`, `LOG2`,
  `RSPRSYS`; and the `$FE` keywords `BIT`, `UNLOCK`, `LOCK`, `MKDIR`,
  `VSYNC` and the shifts `<<` / `>>`. The tables are the ROM's own (BASIC 65
  V920422). `GO64` is `GO 64` as BASIC stores it. The decompiler, `--list`,
  objdump45 `-bas` and the formatter read them.
- A statement that starts with a name but is not an assignment is a warning
  (a typo, or a keyword BASIC 65 does not have: `slow` gets "BASIC 65 has
  SPEED", the MEGA65 Book's `PEEKW`/`POKEW` the ROM's `WPEEK`/`WPOKE`).
- Tests: `test_basic45_numbered_xemu.bas` (run by BASIC 65 on xemu),
  `src/test/test_basic45.sh` (`make test`).

### Builds with GCC 14-16, clang and musl

- The tree did not build with GCC 14 or newer, clang, or on Alpine (musl):
  files used `int64_t`, `uint16_t`, `std::isdigit`, `std::runtime_error`,
  `std::istreambuf_iterator` and others with their headers only included
  through other standard headers, which newer libraries no longer do. 44
  files include `<cstdint>`, `<cctype>`, `<stdexcept>`, `<iterator>`,
  `<cstdlib>`, ... themselves now.
- `src/test/test_distro_builds.sh` (`make test-distros`, needs Docker): a
  clean build (`make all`, `make lib`) in Ubuntu 22.04/24.04, Debian 12/13,
  Fedora (GCC and clang), Arch, Alpine, openSUSE Tumbleweed and Rocky 9
  containers; the compile-check workflow runs it per distribution.
- README: a "Building from Source" section with each distribution's
  packages (including what `make test` uses: `xxd`, `hexdump`, `zip`).
- Makefile: `CXX ?= g++` (was a misspelt `CX`).

### TGI: 640x200 text and circles faster

- The 640x200 drivers' 1x glyph goes a byte column at a time down its rows
  (two pixels a byte, no shifts in memory, stopping when no bits are left):
  text at 1x 20 → 13 frames in `bench_tgi.sh` (the 320x200 driver: 11). A
  whole ellipse's points are plotted without the arc's quarter tests:
  circles 15 → 13 (11). The same pixels (the benchmark's checksums; random
  scenes against the 320x200 driver, odd and even x).

### ca45, ln45 and cc45 fixes (#363-#367)

- ca45: a number followed directly by letters or `_` is an error
  (`lda #$12junk`, `%1010_0101`: `unexpected '_0101' after the number
  '%1010'`), where the rest was ignored (#363); a float's exponent is part of
  its literal (`.float 2.5E-3`).
- ca45: `*` (the PC) before `&`, `|`, `^`, `<<`, `>>`, `*`, `/`, `&&`, `||` is
  the PC (`.fill (4-(*&3))&3` was 4 bytes) (#364).
- ca45: code after `rts`/`rti` without a label is kept at `-O0` and in
  `.noopt` regions; when optimizing it is left out up to the next label or
  data (as the generator always did: an instruction after a table was
  assembled with no room for it), and `-Roptimizer` reports each (#365).
- ln45: `-t`/`-d`/`-b`/`-z` take `$2000` and `0x2000` as well as `2000`;
  another value is an error, where `$2000` aborted (#366).
- cc45: temporary files in a private directory under `$TMPDIR`, removed at
  exit and on SIGINT/SIGTERM/SIGHUP (re-raised); the trial `ca45` runs are
  started without a shell and stopped with cc45 (on Linux also when it is
  killed), so a stopped build leaves no `temp_<pid>_trial*` files (#367).
  Two such files committed in `examples/c/glamlambs/` removed.

### Example: tgi_demo at 640x200

- `examples/c/tgi_demo` runs twice: at 320x200 in 256 colours, then at
  640x200 in 16 (`tgi_static_ncm640`, then `"mega65-ncm2.tgi"` for the
  turning star); the drawing follows the driver's resolution and colours
  (`tgi_getmaxx`, `tgi_getcolorcount`). `make check` runs both modes;
  `tgi_demo640.prg` is the 640x200 part alone (its screenshot in
  `doc/examples`).

### asmCvt45: conversions checked against ca65, ACME and KickAssembler (#223, #224)

- `doc/architecture/asmCvt45-guide.md`: what each format keeps, translates
  and loses, the instruction sets per target, and worked conversions (a
  cc65 module into a MEGA65 program, ACME ↔ KickAssembler, 6502 code ported
  to the 45GS02). Checked byte for byte with ca65 2.18, ACME 0.97 and
  KickAssembler's 65CE02 build.
- Readers: ca65 `.proc`, unnamed labels (`:`, `:-`, `:+`), `.define`,
  `.asciiz`, `.lobytes`/`.hibytes`, `.if` family; ACME zones (`.local` →
  `<zone>__local`), anonymous `+`/`-` labels, `!if`, `!macro` parameters,
  `!align`; KickAssembler multi-labels (`!:`, `!-`), `((zp)),z`, `.if`,
  `.import binary`. Conditionals are resolved from the constants above them.
- Writers: each dialect's CPU first (`.setcpu "4510"`, `!cpu m65`,
  `.cpu _45gs02`); `.dword`, fills, `.align`, `.fillto` and `.incbin` in each
  dialect's spelling (Merlin 64 / Oscar / x65 numeric ones as byte lists);
  `@local` labels made unique where `@` names are global (KickAssembler);
  ca65's `*` in data lists; negative data literals; ca45's default segment
  for ca65; segment switches as comments for ACME / KickAssembler (read back);
  instructions a target lacks are warned; macro definitions no longer written.
- The ca45 reader takes line numbers from the preprocessor's `#line` markers
  (a macro's expansion matched to its call) and warns on each line kept as
  written.
- `test_asmCvt45.sh`: round trips compare unoptimized bytes; programs in
  ca65's, ACME's and KickAssembler's idioms are checked against the bytes
  their own assemblers made (`src/test-resources/asmCvt45/native_*`).

### `<tgi.h>`: clipping and text in assembly

- Clipping in assembly (`tgi_pixel.s45`'s `__tgi_clipline_c`, was C in
  `tgi.c`): the same 32-bit Cohen-Sutherland intersections (the hardware
  multiplier's product, the library's signed division), the same pixels
  (random lines with ends out to +-32767, both drivers and conventions).
  624 bytes less in every program drawing lines.
- Text in assembly (`stdlib_asm/tgi_text.s45`, replacing `stdlib/tgi_text.c`):
  the bitmap and vector fonts, the scales, widths and heights, the same
  pixels and numbers (random strings, scales, directions and vector fonts,
  both drivers and conventions); the text functions and `tgi_bar` are
  `__fastcall__` in `<tgi.h>`. A program with text: 9,725 -> 8,318 bytes
  with the clipping; text at 2x 68 -> 60 frames (640x200: 54 -> 46).

### `<tgi.h>`: a 640x200, 16-colour driver

- `tgi_static_ncm640` (`"mega65-ncm640.tgi"`, `stdlib_asm/tgi_ncm.s45`):
  the VIC-IV's nibble-colour characters at H640, a page of 64000 bytes
  laid out as the 320x200 driver's (16x8-pixel characters of 4 bits a
  pixel); colour c is palette entry c, `tgi_setpalette` reads 16 entries.
  Lines, ellipses, arcs, bars and text are the 320x200 driver's pixels
  (compared on random scenes, both conventions). A 320x200 program links
  none of it (30-60 bytes of tests in the generic routines).
  `tgi_load_driver` knows its name. Test `test_tgi_ncm_xemu.c` (both
  conventions).
- Its lines, ellipses and 1x glyphs step addresses as the 320x200
  driver's, a nibble at a time; a line along x stores a byte's two pixels
  at once (no read) when they are on one row, the glyph a row two pixels
  (a byte) at a time. Frames (`bench_tgi.sh -DTGI_DRIVER=tgi_static_ncm640`):
  long lines 125 → 37, short ones 58 → 33, circles 35 → 15, text 1x 26 →
  21 (the 320x200 driver: 30, 29, 11, 11).
- Each driver's drawing is linked only with it: the 320x200 drivers' line,
  glyph, ellipse steps and `tgi_bar` fill (now assembly) are
  `stdlib_asm/tgi_fcm.s45`, replacing weak defaults as the 640x200 one's
  do; a driver's description refers to its member. A 640x200 program with
  text: 11,604 → 10,176 bytes (lines −491, ellipses −814); a 320x200 one
  3-15 bytes more, 264 less with text; its bars 67 → 57 frames.
- A two-page 640x200 driver, `tgi_static_ncm2` (`"mega65-ncm2.tgi"`,
  `stdlib_asm/tgi_ncm2.s45`): double buffering, its screens from `malloc`
  as the 320x200 two-page driver's. The heap functions are a member of
  their own (`stdlib/tgi_heap.c`), which a two-page driver's description
  refers to (`tgi_driver_t`'s `heap`), so both two-page drivers can be
  linked together and a one-page program still links no `malloc`.

### `<tgi.h>`'s arcs in assembly

- `tgi_arc`, `tgi_pieslice` and `tgi_imulround` are assembly
  (`stdlib_asm/tgi_arc.s45`, replacing `stdlib/tgi_arc.c`): an angle's
  test is four products of the hardware multiplier, and the sines an 8.8
  table. A program drawing a pie slice: 10,735 → 9,427 bytes; one with
  vector-font text 180 bytes smaller (`tgi_imulround`). The same pixels
  (old and new compared on random arcs and pie slices, both conventions).
  They are `__fastcall__` in `<tgi.h>`, as the other assembly routines.
- `tgi_init` sets the text style's defaults itself instead of calling
  `tgi_settextstyle`, so a program without text links none of
  `tgi_text.c`: 163 bytes less in every TGI program (one that only plots:
  4,825 → 4,662).
- The driver's set-up is assembly (`stdlib_asm/tgi_setup.s45`):
  `tgi_install`, `tgi_uninstall`, `tgi_init`, `tgi_done`,
  `tgi_setviewpage`, `tgi_setdrawpage` and the memory they take (now
  `__fastcall__` in `<tgi.h>`). 1,314 bytes less in every TGI program: one
  that only plots is 3,348 bytes (4,825 before these two changes). Their
  results are the same as the C code's (compared: error codes, page
  addresses, VIC registers, colour RAM, screens, the palette saved and put
  back, the two-page driver; both conventions).
- `tgi.c`'s weak heap defaults are C again (#357 fixed).

### Docker images with xemu (#99)

- `src/Docker/Dockerfile.runtime` (`make docker-runtime`, Alpine, 51 MB):
  the toolchain and xemu, with `m65run` (run a program headless; its exit
  status from `$FD/$FE`, memory bytes, a screenshot). The root (Ubuntu)
  image has xemu too: `make test-xemu` runs in it (764 pass). xemu is
  CTalkobt/xemu `cc45-dev` (upstream dev with `XEMU_PREF_DIR`, the
  monitor's breakpoint list for dbg45, the hardware divider), pinned. The
  MEGA65 ROM is not included: mount yours at `/rom/MEGA65.ROM`; the
  `xemu-xmega65` wrapper sets xemu up from it on first use (an SD card made
  by `disk45 sd create --onboarded`, the ROM on it). The images run as the
  user `m65` (xemu refuses root). `doc/architecture/DOCKER.md`.
- tune45 compiles with musl (`<unistd.h>`): the Alpine images built again.
- `test_disk45_sd_xemu.bas` finds the ROM in `$XEMU_PREF_DIR`.

### Parameter copies: size or speed (#359)

- `-fzp-args` (a catalog entry): a static-allocation function's entry from
  another file copies its parameters through `__zp_args` / `__sac_args` and
  a list (smaller) at `-O1`, `-O2` and `-Os`, and inline with `lda` / `sta`
  from `-O3` / `-Ospeed` (20,000 calls of the issue's function: 14 frames
  → 6, about 320 cycles a call; 7 bytes larger). `-fno-zp-args` /
  `-fzp-args` override the level, `#pragma cc45 optimize(no-zp-args)` one
  function. Tests `test_zp_args_speed_xemu.c` (lists and inline, both
  conventions), `test_zp_args_xemu.c` also at `-O3`; `test_compiler.sh`.

### Base-page masks as addresses (#360)

- `.zp_uses` / `.zp_clobbers` / `.zp_release` record the addresses
  themselves, `$00`-`$FF`, in a new attribute record (`$F9`: the masks as
  ranges). The old record's 32-bit masks were relative to
  `cc45.zeroPageStart`, which the object did not record: ln45's bridge read
  the library's masks 6 bytes high (copying 8 bytes for 2) and nm45 showed
  cc45-based ones 6 low; and they covered only 32 bytes, so a routine could
  not name the parameter block's end, the register pool or the library
  temps. ln45, nm45 and objdump45 show the addresses (`uses:10-11
  clobbers:08,30-31,F2-F5`); the old `$FA` record is still read (base
  `$03`). An address over `$FF` is an error. Test in `test_assembler.sh`.

### An element address computed once (#361)

- CSE compares an operand by its value when it is cheap arithmetic of values
  that never change in the function (constants, globals' addresses,
  variables never assigned whose address is not taken, parameters only
  read): `&mons[m - 1]` in two blocks, each with its own `zext` and subtract
  of `m`, is computed once (the issue's function 69 → 48 bytes). With #356
  the examples are 290 bytes smaller. A loop-invariant element address was
  already hoisted (LICM); an extern struct's field is now a constant
  (#356). ca45 relocates `ldax #(sym - n)`, which cc45 writes for an extern
  array's `a[m - 1]` (it was an error). Test `test_cse_value_xemu.c`; the
  extern array in `test_extern_field_xemu.c`.

### A field of an extern struct is an absolute address (#356)

- `foldGlobalOffsetAccess` folds `extern` globals too (not `extern __zp`
  ones): a field of an extern struct or an extern array's element at a
  constant index is `lda _pl+86` / `sta _pl+86`, as for one defined in the
  file, not an address computed into a register pair (20 → 3 bytes a
  read). Test `test_extern_field_xemu.c` (two files, both conventions); a
  size check in `test_compiler.sh`.

### ln45: a weak default is replaced only by a live member (#358)

- A strong definition overrides a weak one only when its object is reached
  from live code: ln45's reachability walk is repeated, counting the strong
  definitions of the objects the walk before found live, until no more
  become live. A library member pulled in only by a reference from code
  that is then dropped no longer replaces a weak default (and brings in
  what its strong definition needs): the issue's program is 310 bytes, was
  2,315, and calls the default. Test `test_weak_member_xemu.c` (both
  conventions, with the member live and not).

### Weak defaults replaced from another file (#357)

- A `#pragma weak` function was inlined into the callers in its own file
  at `-O2`, so a strong definition linked from another file never
  replaced those calls. It is no longer inlined. In the stack convention,
  the calls in its file also stored their arguments in the weak
  function's static storage and called its `__sac` entry, which a strong
  replacement does not share (other parameter names; none at all in
  assembly): they are ordinary calls now. Struct methods (weak copies,
  all alike) are inlined as before.
- ln45 took a function's calling convention from every object that
  exports it, so a weak C default replaced by a hand-written routine of
  the other convention got no bridge: the replaced weak definition no
  longer counts.
- Test `test_weak_default_xemu.c` (both conventions): small bodies,
  parameters under other names, constant arguments, a replacement in
  assembly and one that clobbers the register pool.

### Example: map_decode

- `examples/c/map_decode`: what the CPU sees in its 64 KB for a MAP /
  `$01` / `$D030` configuration you edit, decoded per 4 KB block in the
  MEGA65 Book's order of priority and drawn with TGI (the 64 KB as a
  coloured bar, lines into the first 384 KB of chip RAM, the MAP's A / X /
  Y / Z). Pages: F1 / `?` the keys and the registers, F3 / CTRL+D each
  block in detail, F5 / CTRL+B a BASIC 65 program that POKEs the routine to
  `$1600` and SYSes it, F7 / CTRL+M / M the routine as machine code. On the
  demos disk; `make check` (the decoder and the drawing, and
  the editor run by keys pressed through `$D615`) in `test_examples.sh`.

### `<tgi.h>` smaller

- A program that only plots: 6,097 → 4,832 bytes. The one-page driver
  links no `malloc` (the two-page driver's heap functions are in its own
  member, `tgi_fcm2.c`; `tgi.c`'s weak defaults, in assembly: cc45 folds a
  weak C body into its callers); `tgi_load_driver` is a member of its own
  (`tgi_load.c`), so `tgi_static_stddrv` alone links one driver; the kernel
  variables are one block (`stdlib_asm/tgi_vars.s45`): `tgi_install` is a
  `memcpy` and a `memset`; the default palette is made when asked for (no
  256-byte table), and `tgi_init` / `tgi_done` restore the saved palette only
  after `tgi_setpalette`, so a program that sets none links neither.

### The chip RAM far heap in assembly

- `far_malloc`, `far_free`, `far_size_long`, `far_reserve`, `bank_reset`
  and `bank_reset_all` are assembly (`lib/stdlib_asm/far_heap.s45`,
  `__fastcall__`): the same allocator (first fit over 32 records a bank in
  address order, splits, merges, `far_reserve` ranges and the overlay store
  carved out), its records arrays of bytes for banks 4 and 5 only (a 1-byte
  state). A program using `far_malloc` / `far_free` links about 1.1 KB of
  code and 412 bytes of BSS instead of 3.9 KB and 1.9 KB; attic RAM's
  routes moved to `far_attic_hook.c`, so a program without attic RAM links
  none of them. A `<tgi.h>` program that only plots: 9,025 → 6,097 bytes.
  The rest of the API stays C (`far_malloc.c`). New test
  `test_far_malloc_xemu.c` (both conventions), written against the C
  version first: splits, merges, the 32-record limit, `far_reserve`,
  `bank_reset`, `far_realloc` / `far_calloc` / `far_malloc_current`, and
  1500 random operations compared with a model of the algorithm.

### `<tgi.h>`: cc65's TGI graphics

- cc65's Tiny Graphics Interface (https://cc65.github.io/doc/tgi.html), so
  TGI programs port with their calls unchanged: every function, cc65's
  constants (`TGI_COLOR_*` the C64's numbers), `<tgi/tgi-error.h>`,
  `<tgi/tgi-kernel.h>`, `<tgi/tgi-vectorfont.h>` (`lib/stdlib/tgi*.c`).
- Two linked-in drivers, 320x200 with 256 colours on VIC-IV full-colour
  characters (a byte a pixel, the palette entry): `tgi_static_stddrv` /
  `"mega65-fcm.tgi"` (one page, banks 4/5 through `far_malloc`, no heap) and
  `tgi_static_fcm2` / `"mega65-fcm2.tgi"` (two pages for double buffering).
  `tgi_done` puts the text screen and the palette back.
- Clipped lines, DMA-filled bars and clears, cc65's arcs, bitmap text from
  the VIC's font (both cases, magnified, turned) and cc65's `.vfn` vector
  fonts (loaded with `fopen`).
- `tgi_setpixel`, `tgi_getpixel`, `tgi_line`, `tgi_lineto`, the line loop
  and 1x bitmap glyphs in assembly (`stdlib_asm/tgi_pixel.s45`); a line
  wholly on the screen skips the clipping (and C's parameter thunks).
  Circles, ellipses and arcs are Kennedy's midpoint ellipse in assembly
  (32-bit Q-register adds; arcs keep the points between their angles by an
  incremental cross product: sines only for the two angles) instead of
  cc65's 12-degree polygons; `tgi_circle` / `tgi_ellipse` and the
  ellipse's set-up (the hardware multiplier) are assembly, so a program
  drawing circles links about 1.7 KB for them (the arcs' C only with
  `tgi_arc` / `tgi_pieslice`). `src/test/bench_tgi.sh` times the workloads in
  xemu with a checksum of what each drew; against the first C versions
  (frames, ZP convention): 1x text 114 → 11, long lines 76 → 30, short lines
  66 → 29, circles 53 → 10, setpixel 66 → 52, getpixel 63 → 49 (stack
  convention: setpixel 158 → 86, getpixel 121 → 49: `<tgi.h>` declares the
  assembly functions `__fastcall__`, also in cc45's list of the library's
  ZP routines); the same pixels but the curves'.
- Tests `test_tgi_xemu.c`, `test_tgi_vfn_xemu.c` (both conventions); new
  example `examples/c/tgi_demo` (on the demos disk); `make install` installs
  `include/cc45/tgi/`.

### rtc_read reads the clock only (#355)

- `rtc_read()` fills in only the fields the RTC registers hold (the date
  and time, `tm_isdst` 0); `tm_wday` and `tm_yday` are -1, and a program
  that wants them calls `mktime()` afterwards. It no longer calls `mktime`
  itself, so a program reading the clock no longer links the 32-bit date
  arithmetic: the issue's example is 987 bytes, was 4,176. `time()` is
  unchanged (it calls `mktime`).

### objdump45: an object's labels and operand names (#354)

- `-d` of an object shows only a section's own exports as its labels (not
  BSS, base-page or absolute symbols at the same numbers), and names each
  relocated operand from its relocation: `jsr $0000 ; <__divu16>`,
  `sta $0001 ; <_b>`, `; <_pl+2>`, `; <_pl> lo`; operands without one are
  not named. Test in `test_objdump45.sh`.

### Byte division (#352)

- An `unsigned char` divided or taken modulo a byte uses an 8-bit routine
  (`__divmodu8`: quotient in A, remainder in X); `x / c` and `x % c` of the
  same value share one divide (`x % c = x - (x / c) * c`); a byte times a
  constant is shifts and adds in A. 311 bytes over the examples; test
  `test_divmod8_xemu.c` (both conventions).

### Constant chains, what a return carries (#351)

- `(x + c1) + c2` is folded to `x + (c1 + c2)` (also with subtracts):
  `pl.items[7]` of a global struct is `lda _pl+18` (22 bytes → 7), `x - 25
  + 23` is `x - 2` (#353). So are `&`, `|`, `^` and shift chains by
  constants: `(x & 0x3c) & 0x0f` is one `and #$0c`, `w >> 4 >> 4` is
  `txa; ldx #0` (#353).
- cc45 tells ca45 which functions' callers read the flags (a `char`
  result: `.var cc45.retnz`) or X (`.var cc45.retx`) after the call; any
  other cc45 function's `rts` reads neither, so reloads kept for their
  flags and a dead `ldx #0` before it go. 737 bytes over the examples.
- Test `test_const_chain_xemu.c` (both conventions); sizes in
  `test_compiler.sh`.

### Known bits in code generation (#350, first part)

- cc45 computes the bits of each value known to be 0 (`KnownBits.cpp`) and
  builds 16-bit `and`/`or`/`xor` byte by byte where a byte is known 0, adds
  without carries that cannot happen (copied bytes, `ora` for bits that
  cannot overlap), and far stores of `x + c` with `ora #c`. 351 bytes over
  the examples; test `test_known_bits_xemu.c` (both conventions).
- ca45: register knowledge kept at a merge label both paths agree on (no
  reload of a `?:` result), calls to C functions not taken as reading N / Z,
  a byte holding a constant another register holds loaded by a transfer.
  933 bytes over the examples. The check for routines shared between procs
  no longer scans the file for each label (a 12,000-line file assembled in
  1.9 s, was 5.9 s).
- `byte << 2` without the scratch byte (`pha; rol; rol; rol; and #3; tax;
  pla; asl; asl`), also where known bits say the high byte is 0; Pass 1h
  tells a proc's own `rts` from its subroutines'. 149 bytes.
- Known bits for a local assigned once (`unsigned c = 0x1010 + k * 4;`
  then `c + 1` is `ora #1`, the high byte copied): #348's `vm_set` 145 → 128
  bytes.
- A commutative operation whose second operand was just computed takes it
  first (still in A/X: no store and reload). 346 bytes more.
- `x + c` whose `x` is not used after it is computed in `x`'s bytes: bytes
  it does not change are left, `+ (1 << 8k)` is an `inc` chain (`p + 256`:
  `inc p+1`). 284 bytes more.
- ca45: `inq` / `deq` on memory (the lexer's `incq` / `decq`) were not seen
  as writing it, so a load of the byte after an in-place `inq` could be
  dropped (`test_assembler.sh`).
- ca45 Pass 1h: the liveness of the base-page bytes over a cc45 function's
  branches; stores dead on every path go, and a byte reloaded after A was
  used is kept in a free Y or Z (`tay` / `tya`). 3,387 bytes over the
  examples (2.3 %). The older dead-store pass no longer drops stores of a
  routine another function calls (SeqExtract shares them).

### `__bank` variables out of the call graph (#349)

- ln45 counted a `__bank(n)` variable (a data overlay, never run) as a
  function: an extern one, whose address another file reaches through an
  import, was a target of every call through a pointer, so `__noescape`
  checks warned "can call into code overlay bank834 (... -> _mon_names)".
  Banked variables now take no part in the call graph.
- The map's overlay symbol list gives a banked variable's own bank and
  offset (it applied the code region's arithmetic: "bank 1067 $7BC4" for
  `$83405C4`).
- Test: `test_compiler.sh`.

### Far pointer code (#348)

- `p[c]` through a far pointer uses `p` with Z from `c` (`ldz #c`, `inz`);
  `p + (c & $FF00)` is computed once for a block's accesses; a leaf
  function's far pointer local lives in the base page (`[$30],z`), not
  copied there for every access.
- A 32-bit add of a constant skips its low zero bytes, and with a
  zero-extended source stores the constant's high bytes (`$08300000 +
  index`: no carries); `x + c` stored through a far pointer is added as it
  is stored.
- `byte << n` without a scratch byte (`pha; lsr...; tax; pla; asl...`),
  `x << 9` without a dead `lda #0`. (The `ora #0` before a `char`
  function's `rts` stays: callers test the result by the flags.)
- ca45: a pool / `.zar` store not read before the proc returns or the byte
  is stored again is dropped; 16/32-bit operations no longer stop the pass;
  a labelled store is never dropped (it took a SeqExtract routine's label).
- A game's map accessors: 89 → 70 and 278 → 170 bytes. Tests:
  `test_far_offsets_xemu.c` (both conventions), sizes in `test_compiler.sh`.

### Arrays of arrays through far pointers (#347)

- A `__bank(n)` (or otherwise far) multi-dimensional array is indexed
  (`t[k][v]`, `t[i][j][k]`; was an error), `T (__far *p)[N]` parses (as a
  parameter, local, global and cast), and a typedef'd row (`pair __far *p`,
  `(pair __far *)addr`) is a far pointer to the array (it was a near pointer
  to a far pointer).
- Normal pointers to arrays: `pair *p` (typedef'd row) as a parameter or
  local is a pointer to the array (was `T **`), `T (*p)[N]` parameters
  parse, `(T (*)[N])` casts parse (as `void *`); indexing a `void *` is an
  error (it loaded `void`).
- Test: `src/test-resources/bank/bank_rows.c` (both conventions).

### `<string.h>` declared as in the C standard

- `const` on the parameters the string and memory functions only read
  (`strlen`, `strcmp`, `strchr`, `strstr`, `memcmp`, `memchr`, the sources of
  `strcpy`/`strcat`/`memcpy`/`memmove`, …) and `restrict` on `strtok_r` and
  the `__builtin_` copies; the C implementations are const-correct.
  Declarations only: the code is unchanged.

### The overlay loader's unpacker and library overrides (#346)

- `<unpack.h>`'s `unpack` is a macro for the library's `__unpack`, which the
  overlay loader (`__ovl_unpack`) calls: a program's own `unpack()` (even in
  an overlay) no longer takes the call and crashes the start-up.
- ln45 refuses a link in which the overlay loader (`__ovl_init`, before
  `main`) reaches a function in a code overlay.
- ln45 warns when a library object's reference binds to the program's own
  definition of a library function (`'_putchar' of main.o45 overrides the
  library's ...`); `-Wno-override` silences it.
- Tests: a program's own `unpack()` with packed overlays (both conventions,
  attic RAM; `test_xemu.sh`), the link error and the warning
  (`test_compiler.sh`).

### Packed data: pack45, `<unpack.h>`, `ln45 --pack-overlays` (#345)

- `pack45` packs a file into a stream (format 1: a byte-oriented LZ with
  fills, 28-bit destination in the header, a format byte) and prints the
  in-place load address; `-x` unpacks one on the host. `<unpack.h>`'s
  `unpack(src)` unpacks a stream by DMA (literals and repeats copied,
  fills filled) to chip or attic RAM, also in place.
- `ln45 --pack-overlays` writes the overlay files packed: `__ovl_init`
  loads each in place (chip RAM) or into the staging bank (attic RAM) and
  unpacks it; nm45 and objdump45 read packed files (the `.ovd` says so).
- Tests: pack45 round trips (`test_compiler.sh`), `test_unpack_xemu.c`,
  and the overlay test packed (copied, mapped, two files, attic RAM).

### Smaller code (#340-#344)

- ca45 jump threading (#340): a `BRA`/`JMP` to an `RTS` becomes the
  `RTS`; branches to a `BRA`/`JMP` go straight to its target; an `RTS`
  after a tail `JMP` that nothing reaches is dropped, and `endproc` adds no
  `RTS` after a final `JMP`/`BRA`.
- #341: a `char` compared with 0 loads A only (no dead `ldx #0`); ca45
  knows at a label reached by one branch that a register still holds the
  base-page byte it was stored to (the reload goes), drops a store into
  the function's base-page block that nothing reads, and a compare that
  repeats the one before the only branch to its label.
- #342: values used only through their low byte are computed in 8 bits
  (also by 8-bit operations using them, `x >> n` of a byte, a `?:` result
  of several definitions; narrowing runs again after copy propagation);
  a `char` function returns in A alone (no `ldx #0`), a byte copy loads A
  only; ca45 drops a reload before a label nothing refers to.
- #343: a `char` global read where it is (no copy) loads its byte and
  `ldx #0`, not the byte after it.
- #344: `__jsr(..., .A = c)` with one computed 8-bit register loads it
  straight into the register (no store to `___jsr_a` and reload); a byte
  loaded or stored into a byte register loads A only; ca45's unread-store
  sweep covers the register pool (`$30`-`$7F`) of cc45's functions too.

### `__bank(n)` (#69)

- `__bank(n)` keeps a file-scope variable in bank 4 or 5 or in attic RAM
  (`$800`-`$87F`), or a function's code in bank 4 or 5. ln45 writes the
  variables (initial values or zeros) into the overlay files as data
  overlays kept in their bank, which the program loads at start; C reaches
  them as far objects (`x[i]`, `x.m`, `x op= v`, `&x`, `sizeof x`) through a
  hidden 4-byte address. A banked function is a `__far` function whose
  overlay is kept in that bank. A 16-bit reference to a banked variable is
  a link error. Test `src/test-resources/bank/`;
  `doc/bin/cc45.md#__bankn`, `doc/bin/ln45.md#__bankn-variables-and-functions`.
- ca45: `.dword sym` / `.long sym` make an `R_LINEAR32` relocation (the
  symbol's 32-bit address; they were rejected).
- ln45 places the overlays in far memory before resolving symbols
  (`placeOverlayStore`); an overlay can be kept in a given bank.
- cc45 warns when a far pointer becomes a 16-bit pointer without a cast.

### Far and near pointers (#68)

- `T __far *p` (or `__far T *p`): a pointer to any of the MEGA65's 28-bit
  address space, 4 bytes. `*p`, `p[i]`, `p->m`, `(*p).m`, array members,
  with `=`, `op=` and `++`/`--`, read and write with 32-bit indirect
  addressing (`lda [bp],z`, `ldq [bp],z`; IR `far_load`/`far_store`), no
  MAP or library call. Pointer arithmetic moves by elements, `p - q`
  counts them; `&p[i]` is a far pointer; a near pointer converts to a far
  one (bank 0), a cast back keeps the low 16 bits. Locals, globals
  (initialized with constants, addresses, `array + n`), parameters,
  returns, struct members, arrays, typedefs. Not through one: whole
  structs, floats, bit-fields (errors). `__far` functions keep their
  meaning (`__far int f(void)`, `int __far h(void)`); `char __far *f()`
  returns a far pointer. Test `test_far_ptr_xemu.c` (both conventions);
  `doc/bin/cc45.md#far-pointers`.
- `T __near *p`: a 1-byte offset into the program's base page (`__zp`
  variables), read and written base-page indexed (`$00,x`; IR
  `near_load`/`near_store`). The same accesses and arithmetic (8-bit,
  within the page); a normal pointer converts to it by its low byte, it to
  a normal or far pointer by adding the base page (`tba`, IR `near_addr`:
  casts, assignments, initializations, arguments, returns); static
  initializers `.byte <(label)`. Test `test_near_ptr_xemu.c`.
- `__far` / `__near` can start a declaration in a block
  (`__far char *p;` was a syntax error there).
- Fixed with them: cc45's dead base-page store pass counted `[bp],z` as a
  2-byte read (it reads 4).

### The mmemu tests on xemu

- The runtime checks of the mmemu-era scripts (`test_mmemu.sh`,
  `test_zpcall.sh`, `test_stdlib.sh`, `test_integration.sh`, the serialtcp
  and hardware-MCP runners) run in `test_xemu.sh`, both conventions: 69
  compiler test programs by their exit status (they were only compiled),
  the 23 `src/test-resources/stdlib/` programs (`test_stdlib_new.sh` never
  ran them), the multi-object `integration/` programs, `mega65.h`'s
  register overlays (`test_mega65_regs_xemu.c`: addresses instead of the
  constants `test_hw_extra_mmemu.c` wrote itself), the VIC-IV overlay, wide
  bit-fields, ZP-convention calls, inline asm's names for parameters
  (`test_asm_names_xemu.c`), and five assembler programs run from BASIC
  (16-bit stack, Q operations, `chknonzero`/`select`, opcode execution, a
  hand-written ZP-convention module; its `.zp_uses`/`.zp_release` records).
  The scripts, their make targets (`test-mmemu`, `test-stdlib`,
  `test-integration`, `test-zpcall`) and the programs other tests cover are
  removed.
- Fixed: `__cpu.X = 20` (or `.Y`, `.Z`, `.XY`…) loaded the constant through
  A, losing a value just written to `__cpu.A`; a constant, base-page or
  static value now loads into the register directly (`__cpu.XY` from a
  computed value took X twice).
- Fixed: a ZP-convention leaf function's parameter read only by inline asm
  through its static copy (`_f__param_x`, documented for both conventions)
  was left in the parameter block, the copy never written.
- Test programs with wrong expectations: `strspn("hello world", "helo")` is
  5, `many_locals`/`deeply_nested` 24 and 130, `sizeof` of a packed
  `{int; int; char}` 5, `"check_func_name"` 15 characters, string literals
  PETSCII (compared with character constants), `strcmp`'s result
  `signed`, `CLOCKS_PER_SEC` 50 or 60.

### The validation tests in one program (#96)

- `test_xemu.sh` about 1.5 minutes (from 3.3): most tests are one
  `xemu_case` line, compiled, linked and run as a background job; the job
  pool waits for whichever run ends; dbg45's tests run in the background
  from the start. Fixed in the parallel runs: every xemu run took one lock
  (`flock /dev/null`), so they ran one at a time; xemu instances starting
  together raced on rewriting a template in their preferences directory
  (one stopped with an error and no memory dump: the GCC torture runner's
  retry worked around it): each run, example, test step and torture test
  now has a directory of its own (`src/test/xemu_pref.sh`).

- The 16 C++ validation test programs (`test_validation_*`,
  `test_segment_emission`, `test_move_fill`) are one, `bin/test_validation`:
  a category per source (its `main` compiled as `tv_<category>_main`),
  their counters, `CHECK` and `readFile` from `src/test/test_harness.hpp`
  instead of a copy each (failures with the file and line; PASS lines with
  `TV_VERBOSE=1`). `make test-validation` runs all, `make
  test-validation-<x>` one. The same checks pass as before (one test the
  `simops` and `simops_extended` categories both had is kept once); the
  directives test moved from `src/test-resources` to `src/test`. Removed:
  three sources nothing built (`test_validation_const_comprehensive.cpp`
  and `test_smc_parameter_tracking.cpp`, failing on expectations cc45 no
  longer meets, and `test_smc_immediate_relocations.cpp`, written for
  GoogleTest).

### Faster tests

- `make test` no longer runs `test_xemu.sh` (the full suites ran it twice):
  `make test-xemu`. Its steps run in parallel (`src/test/test_steps.txt`,
  `src/test/run_parallel.sh`; the validation targets in one `make -j`), the
  examples too (each its own job; the disks after them): about 5.5 minutes
  instead of 13.
- `test_xemu.sh` runs xemu in the background on copies of each program and
  disk (`XEMU_JOBS`): about 3.3 minutes instead of 5.3. A run with a disk
  waits for any other's (instances using disks at once interfere);
  `XEMU_SYNC=1` for the tests that read the disk afterwards.
- Checks that would race in parallel use directories of their own (the
  loop-rotation trial files, `--save-temps` output).

### `<rom_ram.h>`: the C64 ROM space as RAM (#339)

- `romram_enable(ROMRAM_C64)` lifts the hypervisor's write protection of
  the ROM area (`$D641` trap) and checks that the C64 region takes writes;
  `romram_protect()` puts it back; `romram_ranges()` gives the region's
  ranges (`$2A000`-`$2BFFF`, `$2E000`-`$2FFFF`: 16 KB of chip RAM C65 mode
  never uses). crt0's `__exit` protects the area again when a program left
  it writable. Test `test_romram_xemu.c`.

### Fixed: negation of a signed integer (#338)

- cc45: `-x` (and `~x`) of a `signed` integer had an unsigned type, so
  `e > -d` compared unsigned (`2 > -5` false: a Bresenham loop ran
  forever), and `-d >> 1`, `-d / 2`, `-d % 2` and `long w = -d` were done
  unsigned too. The result now has the operand's type (a `signed char`
  promoted to `int`). Test `test_neg_signed_xemu.c`.
- cc45: unary `+` (`+x`) was a syntax error ("Expected expression"); it
  is the operand's promoted value.
- cc45: an `LL` constant a signed 32-bit `long` cannot hold
  (`4102790424LL`) is a `long long` in arithmetic, bitwise operations and
  comparisons with an integer: they are 64-bit (`~a & 4102790424LL` was a
  32-bit `long`, negative; GCC's pr59101 passed only while `~a` was
  wrongly unsigned). `<intwide.h>` comes with such a constant.
- cc45: `return x;` in a function returning `long long` (or another wide
  integer) with an integer `x` copied `x`'s bytes and the ones after it
  (`return ~a;` complemented `&a`): the value is converted, sign-extended
  when signed.
- cc45: a constant expression with an `LL` operand is folded in 64 bits
  (unsigned with a `ULL` one): `1LL << 40` was 0,
  `4102790424LL & 0xFFFFFFFFFFFFFFFFLL` and `-4102790424LL` lost their
  upper half. Test `test_ll_const_xemu.c`.

### `restrict` in the standard library

- Headers: the C99 prototypes take `restrict` (`memcpy`, `strcpy`,
  `strcat`, ..., the `printf` / `scanf` families, `fgets`, `fputs`,
  `fread`, `fwrite`, `strtol`, ...): the contract, no code change for
  callers.
- The C functions where it helps have it on their definitions (`fputs`,
  `strspn`, `strcspn`, `strpbrk`, `strlcpy`, `fcm_cputs`, the MIDI
  parser and synth, `__stridx_table`, wide-integer compare and shifts, the
  scanf source, memory streams): 339 bytes smaller over both archives,
  measured per function (no function grows).

### CSE keeps variables whose address is never taken

- cc45 `-O1`+: common subexpression elimination no longer forgets what it
  knows about every variable at a store through a pointer, a call or asm:
  only about variables whose address is taken (and all of them in a
  function with inline asm, `setjmp` or a computed goto, or in a file with
  nested functions). The standard library is 3,890 bytes smaller over both
  conventions (`digi_play_far` 350, `cbm_rel_open` / `cbm_rel_close` ~240
  each), the single-file examples 1,396 (invaders 448, sample_player 416).
  Test `test_cse_slots_xemu.c`.
- `restrict`: a parameter that is only stepped (`p++`, `p += k`) stays
  `restrict`; a copy loop reusing `*s` across stores is 22 instructions
  instead of 30.

### `restrict` pointer parameters (#77)

- cc45: a `restrict` pointer parameter (`T *restrict p`, `T p[restrict]`,
  `__restrict`) the function never assigns or takes the address of
  points to an object of its own. CSE reuses loads through it across
  stores into globals and through other `restrict` parameters; LICM hoists
  such loads out of loops that do not write the object (no store through
  it or an unknown pointer, no call, no asm): `out[i] = in[i] * *k` reads
  `*k` once (that loop: 72 instructions instead of 81). The parser kept
  `restrict` only as a word before; `T *restrict p` reached the parameter
  through the type's last star. Test `test_restrict_xemu.c` (both
  conventions, -O0); `test_compiler.sh` checks the passes act only with it.

### Sections: `#pragma section` and `__section` (#70)

- cc45: `#pragma section("NAME", address)` declares a section (or without
  the address: another file, or ln45 `--section NAME=ADDR`, gives it);
  `__section("NAME")` puts a global or `static` there (screen RAM, a
  character set where the VIC reads it, a table at a known address).
  GCC's `__attribute__((section("NAME")))` does the same for a declared
  section (ignored as before otherwise). Initial values are copied at
  startup by a DMA job each in `__zp_init`; section memory without one is
  not cleared.
- ln45: places each object's part of a section in link order and defines
  the variables; checks that sections stay below `$10000`, apart, and off
  the program, the stack and the overlay region (in the heap: a warning);
  `--section NAME=ADDR`; `SECT` lines in the map. Dead-section removal
  keeps the initial values. Test `test_section_xemu.c` (both conventions).
- cc45: `static __attribute__((...)) T x;` in a function parses (an
  attribute after `static` was "Expected expression").
- Functions in a section: `__section("NAME")` on a function puts its code
  there (ln45 links it to run at the section's address, ahead of the
  section's variables, and copies it there at startup; it is not
  inlined).
- cc45 `-Wl,a,b` / `-Xlinker a`: options for ln45 in a one-step build
  (`-Wl,--section,NAME=0x800`, `-Wl,-m`).

### Fixed-point types (#72)

- cc45: `__fixed(I, F)`, a signed number of I + F bits (16 or 32), F of
  them the fraction (`__fixed(4, 28)`, `__fixed(8, 24)`, `__fixed(1, 15)`
  ...); `__fixed8_8` and `__fixed16_16` are two of them. Constants are
  scaled when compiled (out of range: a warning); `+ -` and comparisons
  are integer code; `*` and `/` scale (16-bit types inline, 32-bit by
  `__fx32_mul` / `__fx32_div` on the MEGA65's multiplier and divider);
  fixed `*` / `/` an integer is integer arithmetic on the fixed value's
  integer (exact; the integer need not fit the type); `int`, `float` and
  other fixed types convert in assignments, initializers, arguments,
  returns, casts and `?:` (two of one size: a cast is asked for).
  `<fixed.h>` (automatic): `fixedToFloat`, `fixedToInt`, `toFloat8_8` ...
  (print with `%f`; no `printf` conversion of their own). About 4 to 18
  times faster than `float`. Tests `test_fixed_xemu.c`,
  `test_fixed_any_xemu.c` (both conventions).
- `examples/c/mandelbrot`: the C side's coordinates are `__fixed(4, 28)`
  (the assembly kernel's format): `cx = -0.5`, `cx + n * step`, the printed
  digits; `make check` renders two views and checks their pixels and
  status lines (the same as before the change).

### Loose ends of `__jsr`, `__bit` and `_Bool`

- An `__interrupt` handler saves and restores the library's `__jsr` bytes
  and `__rom_call`'s saved stack pointer (`__jsr_isr_save` / `__rc_isr_save`;
  crt0's defaults do nothing when those members are not linked): a handler
  using `__jsr` or `<cbm.h>` no longer corrupts a call the program is in
  the middle of. Test `test_isr_jsr_xemu.c`.
- `__zp __bit` flags tested in a function that leaves their byte alone
  (no store, call or asm) are `bbs`/`bbr` on the byte itself, not a copy
  loaded first.
- An address as a truth value in a static initializer: `&x != 0` is 1,
  `&x == 0` and `!&x` 0, and `_Bool b = &x` / `(_Bool)&x` 1 (it was refused,
  or the address's low byte). Test `test_addr_const_xemu.c`.

### `stridx` (#79)

- `<string.h>`: `int stridx(const char *s, ...)`, the 1-based index of
  the first of the strings after `s` (ended by `NULL`) equal to it, 0 for
  none: `switch (stridx(cmd, "load", "save", "quit", NULL))`. With literal
  candidates cc45 calls `__stridx_table(s, table)` (the candidates in one
  data block; no variadic call, the `NULL` optional), with a literal `s`
  the index; at `-O3` a small trie is inline. A missing `NULL` is added.
  Test `test_stridx_xemu.c` (-O2 and -O3, both conventions).

### String functions on literals (#78)

- cc45: `strlen("hello")` is 5, `strcmp` / `strncmp` of two literals a
  constant (the library's -1 / 0 / 1, the literals' bytes as stored);
  `strcmp(x, "lit") == 0` (`!= 0`, `!`, a condition; `strncmp` too) is
  byte compares at `-O3` (up to 8 bytes; at `-O2`/`-Os` only
  `strcmp(s, "") == 0`, the others no smaller than the call), and
  `strcpy(d, "lit")` a `memcpy` of its length. Also through `const char s[]`, `const char *const` and a
  local `const char *p` the function never changes. `-fno-builtin` keeps
  the library calls. Test `test_strlit_xemu.c` (both conventions).

### The `__bit` type: packed booleans (#73)

- `__bit flag;` at file scope is a bit of a hidden byte of the file, 8 to
  a byte (with initial values); `__zp __bit` ones in the base page.
  Writes are `TSB`/`TRB` (`SMB`/`RMB` in the base page), tests
  `AND #mask` (`BBS`/`BBR`); a value stored is 0 or 1. `__bit` struct
  members are 1-bit fields; locals, parameters and return values are
  `_Bool`s. `extern __bit`, `&flag` and `++`/`--` are errors. Test
  `test_bit_type_xemu.c` (both conventions).
- cc45: a global byte with bits set or cleared by a constant
  (`g |= 0x20`, `g &= ~4`) is `lda #m` / `tsb` or `trb`, not a load, an
  `ora`/`and` and a store.

### `_Bool` fixed

- A value converted to `_Bool` is 0 or 1 (C11 6.3.1.2): in an assignment
  (also `+=`), an initializer (local, global, static), a return value, an
  argument and a cast (`_Bool b = 512` was 0: the low byte).
- `_Bool` is one byte in the IR too: stores to a global, an array element
  or a struct member wrote two bytes, the next variable's as well. Test
  `test_bool_xemu.c` (both conventions).
- `++` of a `_Bool` makes it 1 and `--` turns it over (it went to 2 and
  255), `b++` gives the old value; an argument to a `_Bool` parameter
  through a function pointer is converted; a `long long` converted to
  `_Bool` is whether it is not 0 (its low bytes were taken). Test
  `test_bool_ops_xemu.c` (36 checks, both conventions).

### `__jsr` / `__jsr_raw` / `__jmp`; `<cbm.h>` made of them

- cc45: `__jsr(target, .A = v, .X -> x, ...)` calls an address with the
  CPU's registers: values for A X Y Z, AX AY AZ XY, Q and the carry
  (constants as immediates, others through library bytes, all computed
  before any register is loaded); results stored (`.X -> row`) or as the
  call's value (`__jsr(0xFFCF).A`, `.Carry`, `.Zero`, ...). A ROM address
  ($C000+) goes through `__rom_calli` (ROM base page and page-1 stack; the
  address in the word after the JSR, 5 bytes); `__jsr_raw` calls
  directly; `__jmp` jumps. Test `test_jsr_xemu.c` (both conventions);
  the extensions tour has a `__jsr` line (20).
- `<cbm.h>`: every wrapper is one `__jsr` (no more `__cbm_a/x/y/p`, or
  values left in A by a bare `return;`); `cbm_screen` documented as the
  MEGA65 KERNAL gives it (79, 24). New runtime test `test_cbm_xemu.c`.
- ca45: a symbol declared `.extern` and defined in the same file is the
  definition (as in C), not an import.

### `__bit` / `__bits`, ca45 `.assert` and `bit()` / `bits()` (#204)

- cc45: `__bit(v, n)` and `__bits(v, lo, hi)` read and write bits of an
  integer lvalue (char, int, long; a variable, member, element, `*p`, a
  volatile register) without a bit-field struct: the operand evaluated
  once, read once and written once (`__bits(VIC, 4, 6) = 3` is lda / and /
  ora / sta); compound assignment and `++`/`--` wrap in the field; the
  value is unsigned; in a condition a field is `v & mask` (`bbs`/`bbr`).
  Test `test_bits_xemu.c` (both conventions); the extensions tour has it
  (19 lines).
- cc45: a byte shifted by a constant is shifted in A alone (`lsr` / `asl`
  n times, was the 16-bit sequence through a scratch byte).
- ca45: `.assert expr[, "message"]` (checked when the code is generated:
  every symbol known, `*` its address); `bit(e, n)` and `bits(e, lo, hi)`
  in expressions; an instruction's operand keeps commas inside `( )`
  (`lda #bits(M, 4, 7)`); `*` before a comparison is the PC.

### `#embed` and `#include binary` (#91)

- cp45 / cc45: a file's bytes as an initializer's list of constants.
  `#include binary [char|word|long] "file"` (words and longs
  little-endian; an incomplete last one warns and is padded with zeros)
  and C23 `#embed "file"` with `limit(N)`, `prefix(...)`, `suffix(...)`,
  `if_empty(...)` and `cc45::offset(N)` (skip a PRG's load address);
  `__has_embed` and `__STDC_EMBED_*__`. Before this `#embed` was ignored
  without a word. Test `test_embed_xemu.c` (both conventions).
- `__INCLUDE_LEVEL__` and `__has_include` / `__has_embed` after an
  `#include` are the including file's again (they stayed at the included
  file's: `__INCLUDE_LEVEL__` was 1 in the main file).

### Example: a tour of the extensions

- `examples/c/ext_tour`: cc45's extensions to C in one program, a short
  function each with its check (18: struct methods and operators,
  `break N`, `continue <value>`, `repeat`, `__likely`, `__pure`, `__zp`,
  `__cpu`/`__flags`, `__fastcall__`, encodings, `optimize(off)`,
  `__noescape`, vectors, `long long`/`__int(N)`, `_Complex`, builtins,
  `#pragma weak`, `push_macro`); `make check` runs it built with both
  calling conventions (`test_examples.sh`). cc45.md's Features section
  points to it.
- cc45 / cp45 predefine `__CC45_ZPCALL__` (the ZP convention, the
  default) or `__CC45_STACK__` (`-fno-zpcall`).
- A decimal literal with an `LL`/`ULL` suffix over 32 bits no longer warns
  that it does not fit (`2432902008176640000ULL`), as a hex one did not.
- cc45.md: `_Pragma` takes every pragma (since #233).

### ca45 `.macro` / `.endmacro` (#232)

- Multi-line macros with parameters (`.macro store val, addr` …
  `.endmacro`, used as `store 5, $d020`): nested uses, macros that define
  macros, `\@` for labels of their own in each use, a recursion limit
  (64), messages at the line of the use. ca45 had only C `#define`
  (one line; nested `#define` composition is fixed by #233).
- asmCvt45: ca45 input's `.macro` is expanded as ca45 does; a macro's
  parameters in the other dialects are replaced as whole words (a
  parameter `a` turned `sta` into `st7`; #235).
- ca45 fix: an error in an `#include`d file named the main source (with
  the included file's line number, and an excerpt from the main source);
  it names the included file now (the lexer keeps `#line`'s file name).
- Tests in `test_assembler.sh` (`test_ca45_macro.s45`, errors in an
  `#include`d file) and `test_asmCvt45.sh`.

### Two more benchmarks

- `src/test/bench/bench_xemu.c`: `life` (a 25×80 grid's neighbour pass
  and copy back, `int` counters) and `rows` (a screen filled at
  `y * 80 + x`, `unsigned char` counters), the loops loop strength
  reduction speeds up; `run_bench.sh` prints eight results.

### Preprocessor: macro expansion as the C standard has it (#233)

- cp45 / cc45 expand macros on tokens with hide sets (C11 6.10.3): an
  argument is expanded before it is substituted (`XSTR(N)` is `"4"`, was
  `"N"`; `XCAT(v,N)` is `v4`), a macro is not expanded again inside its
  own expansion (`#define SELF SELF + 1` was expanded about 100 times),
  placemarkers for empty `##` operands, `XSTR(__LINE__)` gives the line.
  The objects of the examples, the library, the runtime tests and the
  GCC torture tests are unchanged (1,205 compared).
- `_Pragma` takes every pragma `#pragma` does (`signed_default`,
  `max_inline_ir_size`, ... were missing), also from a macro
  (`DO_PRAGMA(x) _Pragma(#x)`, which did not work); `#pragma` and
  `_Pragma` share one handler.
- Tests in `test_compiler.sh` (`test_pp_expand.c` against gcc's output).

### `-Rcodegen` works again

- cc45 `-Rcodegen` annotates the assembly with why each instruction is
  there (`lda #2  ; [CONST → v2(I8,ZP:$22) val=2]`). It had been parsed and
  ignored since the compiler driver became a pipeline (Phase 112).
- Fixed: the code generator's text passes (dead pool stores, dead `ldx`,
  flag restores, base-page operand rewriting) took a comment containing
  `:` for a label and a commented instruction's trailing spaces for an
  operand (a crash); with the comments the code was different. The
  objects of the examples, the library and the runtime tests are now the
  same with and without `-Rcodegen` (594 compared); test_debug_info.sh
  checks three.

### dbg45 finds the functions of a file without variables

- ca45: the debug records of each procedure (`func LABEL ...`, which
  ln45 `-g` writes as the debug file's functions) were written only when
  the object had variable or type records; a file whose functions have
  none (`int main(void) { puts("hi"); return 0; }`) had line info only,
  and dbg45 said "no function main". They are written whenever the object
  has line info too. Programs are unchanged (the records are in the
  object's options). test_debug_info.sh checks it.

### One diagnostic log for cc45, ca45 and ln45

- `include/Logger.hpp`: levels `-v` (INFO), `-vv` (DEBUG), `-vvv` (DEEP),
  `-vvvv` (TRACE), cumulative and capped at 4, `-v0` off; every line on
  stderr as `[tool:LEVEL] message`, standard output kept for what a tool
  was asked to write. Ported from the July logging work (7d22526b).
- cc45: its stage messages moved from stdout to the log; ca45 and ln45 of
  a one-step build run at cc45's level (before: ca45 `-v` at `-vv` only,
  ln45 never); the token dump is `-vvvv`. The level no longer reaches the
  code generator (`-vvv` turned on a SAC debug mode and reasoning comments
  that broke the build).
- ca45: `-v` … `-vvvv`; the token dump is `-vvvv`.
- ln45: `-v` … `-vvvv`; `ln45info()` / `ln45debug()` write log lines; the
  relocation trace is `-vvv` (was `-vv`), the call graph and the layout
  (base-page blocks, SAC overlay) stay at `-vv`.
- ar45, nm45, objdump45, disk45, asmCvt45, basic45, tune45 and dbg45 log
  the same way (`-v` … `-vvvv` anywhere among their arguments): ar45 the
  members, nm45 / objdump45 each file's kind, disk45 the images opened and
  written, asmCvt45 and basic45 their former verbose output (basic45's
  moved from stdout to stderr), tune45 the tunes and files, dbg45 xemu's
  start and every monitor command and reply. disk45's lone `-v` first
  stays `--version`.
- Test `src/test/test_logging.sh` (`make test`).

### Loop strength reduction; element addresses outside loops multiply by a call

The examples' code is another 1.1 % smaller (140,427 → 138,878 bytes).

- cc45 `loop-strength-reduction` (IR pass, `-O1`): `grid[r]` (a row
  size not a power of 2) and `i * K` in a loop over `r` / `i` become a
  variable set before the loop and stepped with the counter (`+= 80`), no
  multiply in the loop. A 16-bit counter, or an `unsigned char` counted up
  by 1 under the loop's `i < N`. Test `test_lsr_xemu.c`.
- cc45: an element address's index times its size outside loops calls
  `__mul16y` / `__mul16` (as a multiply does since #317), not the
  22-byte inline sequence.
- cc45 fix: `static` / `extern` / `const` / `volatile` before a tagged
  definition with its variable (`static struct S { ... } x;`, unions and
  enums too) was a syntax error at file scope.

### Smaller code: byte globals read by their one use

The examples' code is another 0.5 % smaller (141,191 → 140,427 bytes).

- cc45: a byte loaded from a global whose one use follows (an add or
  subtract, a compare, a store, a widening) is read by that use where it
  is (`lda _g`), not through a temporary (16- and 32-bit values already
  were); test `test_mulidx_xemu.c` [5].

### Smaller code: multiply / divide, byte indexes through pointers, widened bytes

The examples' code is another 2.3 % smaller (144,451 → 141,191 bytes over
42 objects); test `test_mulidx_xemu.c` (both conventions).

- ca45 `mul` / `div` (and the signed forms): operands stored from X, Y and
  Z directly (`stx $D771`, not `txa; sta`), the result loaded into them
  (`ldx $D779`, not `lda; tax`), a constant's byte loaded only when it
  differs from the one before (`mul.16 .AX, #c`: 22 bytes, was 24).
- cc45: a multiply by a constant below 256 outside loops calls the new
  `__mul16y` (`ldy #c; jsr __mul16y`: 5 bytes, was 11 with `__mul16`).
- cc45: a byte through a pointer in the base page at a byte index is
  `ldy i; lda (p),y` / `sta (p),y` (was the address built in 16 bits
  first: 21 bytes).
- cc45: a byte temporary zero-extended for one 16-bit add, subtract,
  and / xor or comparison right after it is read where it lives (as a byte
  variable already was), not widened into a 16-bit register first.
- cc45 fix: a byte cut from a wider variable (`p[i] = (char)l`) stored
  as `name,y` / `(p),y` with no address built loaded the cut's own,
  never written register instead of the variable's low byte.
- `test_heap_layout_xemu.c`: its array grown so the program still ends at
  `$B000` with the smaller code (the "no heap" warning check).

### Smaller code: six changes from the examples' most common sequences

The examples' code is 3.9 % smaller (150,159 → 144,291 bytes over 42
objects); test `test_peephole_xemu.c` (both conventions).

- cc45: a member of a global struct or an element at a constant index is
  stored and loaded at its address (`sta _g+2`), not through a pointer
  computed into registers (`foldGlobalOffsetAccess`, under
  `addr-elem-fusion`).
- cc45: a 32-bit shift by a constant over 8 moves bytes, then shifts the
  remaining 1-7 bits (`>> 28`: 11 bytes, was 84).
- ca45 `sxt.8`: 7 bytes without the stack (was 10).
- ca45 `and` / `ora` / `eor .16` / `.32` with a constant: bytes it leaves
  as they are are skipped, bytes it sets loaded.
- ca45 `CmpElimination`: `ora #0` / `eor #0` / `and #$FF` dropped when the
  flags already reflect A (an `ldx #imm` between moves before A's load).
- ca45 `RedundantLoad`: a load of a slot another register holds becomes a
  transfer (`tax` ...), moved right after the store when needed.
- ca45 `CmpElimination` fix: a `cmp #0` whose carry a later `sbc` reads,
  past a `txa` (a 16-bit compare), was removed when the flags reflected A:
  the check looked at only the first instruction after the branches; it
  now scans forward to what reads or sets the carry (the transfers above
  made the case appear: `ldexpf`'s overflow test).

### Glam Lambs: fluffier wool; the studio opens in the salon

- The salon's fleece is small soft tufts close together (a shadow under
  each, a lighter top, the gleam of a curl), lit from above and lumpy at
  the edge, in place of round curls; the forelock, the tail and the
  mirror's shoulders too.
- The styling studio starts with a sheep in the salon's chair; let go, a
  sheep returns to the field, where fire beside another styles it.

### Glam Lambs: more ways to style, a styling studio, code overlays

- New styles in the salon: eyeshadow (blue, purple, gold), rosy cheeks,
  headwear (a bow, a dotty bow, a flower, a tiara, a top hat), a pearl
  necklace or a ribbon collar, and hoof polish (red, pink, gold), in the
  profile and in the mirror. The tones are palette entries, the headwear and
  necklaces runs of cells; `gen_salon.py` checks every one of the 144
  combinations. The menu has nine rows in two columns. Lambs inherit the
  new styles; only the four original traits score (any headwear counts as
  the bow).
- The styling studio, chosen on the title page: no clock, score or
  shearer; fire beside any sheep takes it to the salon; RUN/STOP goes back
  to the title. `make demo-studio` and a check in `test_examples.sh`.
- The title page credits Kimberly Taylor.
- The game is three files: `title.c` and `salon.c` are code overlays
  (GLAMLAMBS.OV1, on the disks), sharing one region of bank 0; the field's
  background and the saved palette moved to colour RAM.
- `examples/capture_screens.py` can run a program with its disk.

### Glam Lambs: a full-screen salon in full-colour characters

- The salon is now a room of its own: the sheep in a salon chair, life
  size, and its face from the front in the vanity's mirror, with the menu
  on the cabinet's doors and the trend on a sign. It is a picture in the
  VIC-IV's full-colour characters on a two-byte cell screen (1,042
  characters after sharing), drawn by `gen_salon.py` (Python's PIL; `make
  salon`; the output is in the repository) and loaded from the disk as
  GLAMSALON (bank 4) and GLAMSALON2 (bank 5). The dye and the lipstick are
  palette entries, so the wool keeps its shading at any colour; lashes, a
  blink, a bow and a ram's horns are cells swapped in the profile and the
  mirror at once; the mirror's bulbs take turns and sparkles celebrate a
  change. Without the files the salon is the panel as before. To make
  room, the field's background moved to bank 5 and the screen is built in
  the ROM's screen RAM at `$0800` (shown from bank 5). On the games disk;
  `test_examples.sh` checks the demo shows the room.

### Library: stepped DMA, `palette.h`, `seam.h`, `cbm_load_far`

- `dma.h`: `dma_copy_far_step` / `dma_fill_far_step`, DMA with a step for
  each side (every other byte of a two-byte cell screen).
- `palette.h` is implemented (`lib/stdlib/palette.c`): set, get, a range,
  save and restore (register format), rotate, for all 256 entries with the
  nibble swap the registers need. The header declared fades, banks and
  names that never linked (and `lib/src/palette.c` wrote the wrong
  registers); those are removed.
- New `seam.h`: screens of two-byte cells (Super-Extended Attribute Mode)
  with full-colour characters above $FF among text: init, show and hide
  (the VIC-IV's registers saved and put back), cells, text, rows from a
  one-byte screen, character numbers from far memory.
- `cbm.h`: `cbm_load_far(name, len, device, linear address)`.
- `mega65.h`: `VIC4_FCLRHI` / `VIC4_FCLRLO` had each other's bit ($D054
  bit 2 is FCLRHI, bit 1 FCLRLO).
- Test `test_seam_xemu.c` (both conventions).

### Line info: an inlined call's line; ca45's code the same without `.loc`

- cc45: a statement whose call is inlined had no address of its own in
  the line table (`a.x = add(1, 2);` began with `add`'s lines), so a
  breakpoint on it and dbg45's `start` used another line, and `next` went
  through the inlined function's lines in the caller's frame. An inlined
  function's code now has the call's line (the outermost call when
  inlines nest): `next` and `step` go over it as part of its statement.
  dbg45's `next` also goes on past the same line again in one frame.
- ca45: `.loc` lines changed the code: they ended a sequence-extraction
  run, counted in the "load before a label" look-ahead of the
  redundant-load pass, and before an unreferenced local label dropped
  what the registers held. The passes look past them now, so a file
  assembles to the same code with or without line info (some programs
  get a few bytes smaller). `test_debug_info.sh` checks both.

### cc45: file-scope variables of an enum type (#337)

- `enum colour shade;` at file scope was parsed as a function declaration
  ("Expected '('"), with or without an initializer, and `enum colour *p;`
  / `enum colour arr[3];` failed too. The enum branch of the top-level
  parser now takes only definitions (`enum [E] { ... }`, `enum E;`); every
  other declaration of an enum type goes the way `static enum E x;` always
  did. Test `test_enum_global_xemu.c`.

### dbg45, a source-level debugger in xemu (#202, stage 3)

- New tool `dbg45`: debugs a cc45 program by its C source in xemu, from
  its debug file (`cc45 -g` / `ln45 -g`). gdb-like commands: run, start,
  continue, next, step, finish, stepi, break (function, file:line, line,
  `*ADDR`), delete, info breakpoints / locals / args / registers,
  backtrace, frame / up / down, print (variables, `*e`, `&e`, `.`, `->`,
  `[i]`), x, list; batch mode (`-ex`, `-x`, `--batch`) and `--timeout`.
  Values by type: integers, PETSCII chars and strings, the CBM float,
  pointers, arrays, structs and unions with bit-fields. `--dap` speaks the
  Debug Adapter Protocol; the VS Code extension (`tools/ide`) adds the
  `cc45` debug type (`m65.dbg45Path`). doc/bin/dbg45.md.
- It drives xemu's monitor socket and needs its breakpoint list that stops
  before the opcode (the `k` command, CTalkobt/xemu branch
  `feat/monitor-breakpoints`). Tests `test_dbg45.sh` (from `test_xemu.sh`,
  both conventions; skipped without such an xemu, `DBG45_XEMU`).
- ca45 gives every `.loc` line that reaches an instruction an entry at its
  address (a function's opening line, a statement whose code is an
  inlined call's had none); ln45 keeps lines at one address in order. The
  debug file lists the program's symbols.

### The program's debug file (#202, stage 2)

- `ln45 -g` (and `cc45 -g` in a one-step build) writes `<program>.dbg`:
  JSON with the source files, the line table, functions with their address
  ranges (static functions and overlays too), struct / union layouts and
  every variable at its final address (`{"addr"}`, a base-page byte
  `{"zp"}`, a frame offset, registers, or null), after library selection,
  dropped sections, overlays and the static-allocation overlay (ln45.md,
  Debug File). ca45 adds a `func` entry per procedure to `OPT_DEBUG_VARS`.
  `objdump45 -d prog.prg` uses `prog.dbg` when there is no map. Tests:
  `test_debug_info.sh` and `test_debug_file_xemu.c` (the addresses against
  a running program's memory, both conventions).

### Debug information in objects (#202, stage 1)

- cc45 describes every global, static, local and parameter for a debugger:
  its C type (integers by size and signedness, `char`, `bool`, `f40`,
  pointers, arrays, structs and unions with their layouts and bit-fields)
  and where its value lives (static storage, a base-page block byte, a ZP
  register, a frame offset, registers, or none when optimised away). The
  `; .debug_var` comments (wrong function names, struct types, missing
  locals) are replaced by `.dbg_var` / `.dbg_type` directives, which ca45
  stores in two new object records, `OPT_DEBUG_VARS` and `OPT_DEBUG_TYPES`
  (lib45.md 1.12), resolving locations to the object's segments; the code
  is unchanged (the directives stay outside functions: the static-storage
  sharing and ZP passes skip them). `objdump45 -g` shows an object's debug
  information. Test `src/test/test_debug_info.sh`.

### ca45 / ln45: label differences and the zp segment in objects (#336, #335)

- A difference of two labels of one segment (`#<(blk_end-blk)`, `.byte`,
  `.word end-start+1`) is a constant in `ca45 -c` objects: it was relocated
  like an address (`lda #<(blk_end-blk)` loaded part of an address, #336).
  An operand naming several labels is relocated by what its value holds (a
  label plus a difference once); `2*lbl`, `lbl>>1` or labels of two
  segments are errors instead of silently wrong code. `.byte <(sym+1)` now
  gets its relocation.
- Labels in `.segment "zp"` are base-page variables: their operands keep
  the base-page form in every base-page mode (`(ptr),y`, `[ptr],z` had no
  relocation, `sta ptr` was absolute $0002 in the ROM's page 0, #335), with
  `R_LOWX`; ln45 places the objects' zp segments in the program's base page
  below the `__zp` variables (`R_WORD` for `ldz ptr` gets the full address).
  Code an `__interrupt` handler reaches may not use them in base-page form.
  Test `test_ca45_reloc_xemu.c`.

### Examples: two disks, games and demos

- `examples/disk` makes two D81s instead of one: `games.d81` ("CC45 GAMES":
  invaders, rogue, hanger, Glam Lambs) and `demos.d81` ("CC45 DEMOS": the
  rest), each with its menu (`AUTOBOOT.C65`, `MENU`). The lists are
  `games.txt` and `demos.txt` (program, name on the disk, menu line);
  `menu.bas` is shared, with each disk's title and programs as `DATA`.

### Examples: Glam Lambs, with its band in tune45; glides and tune_seek

- New `examples/c/glamlambs`: Glam Lambs, a sheep makeover game. Its
  nine-voice band (SIDs 2-4) is tune45 text (`music.txt`), written from the
  game's own pattern-built band and checked against it frame by frame; the
  music (4.4 KB) is a file on the game's disk, loaded into bank 5 at start
  and played with `tune_play_far`. On the examples disk and in its menu
  (which also gets hanger, tunes and fcm graphics).
- `<audio_tune.h>`: glides (stream `$84 s k`, tune45 `note^s[,k]`: a note
  starts s semitones off and moves 1/2^k of the way a frame to its pitch)
  and `tune_seek(ticks)` (silently on, to where a tune was); tune45
  `convert` gives `TUNE_<NAME>_TICKS`, and `--bin --load-at <addr>` a file
  KERNAL LOAD can load.
- `<cbm.h>`: `cbm_setbnk` and `cbm_load` (a file into any chip-RAM bank).
- `doc/bin/tune45.md` was never committed (`.gitignore`'s `bin/` matched
  `doc/bin/`, now excepted); restored, so `make man` builds `tune45.1`.

### Library and tune45: a tune (song) player, and a tool for its music (Issue #314)

- `<audio_tune.h>` (`lib/stdlib_asm/tune.s45`): pre-composed music played
  once a frame on SID voices: `tune_play` / `tune_play_far` (tunes read
  where they are, in far memory too), `tune_stop`, `tune_update`,
  `tune_playing`, `tune_ticks`, `tune_note`; run-time controls
  `tune_voices`, `tune_tempo`, `tune_vibrato`, `tune_transpose`,
  `tune_detune`. Instruments with envelope, pulse width, vibrato (and its
  delay), staccato gap, pulse-width sweep and pitch slide; arpeggios and
  ties in the streams; PAL and NTSC. Assembly with no static allocation and
  no hardware multiplier: callable from an `__interrupt` handler. The SID
  register write (shadow, stereo mirror) moved into `sid_core.s45`, shared
  with `<audio_sid.h>`. Tests `test_tune_xemu.c`.
- `tune45`, a new suite tool: `convert` (pfest's `music.txt` format and
  additions → C, a far-memory blob or ca45 source), `list`, `play` (on the
  PC through four reSIDfp SIDs piped to `pw-play` / `paplay` / `aplay` or a
  WAV; `--emulator` / `--send` a player program on the MEGA65; `--watch`),
  `create` (examples/c/musicgen's composer: genre, tempo, length, voices,
  seed) and `import` (Standard MIDI Files). Its model of the player writes
  the same registers as the player, checked frame by frame in xemu.
  reSIDfp is vendored in `third_party/libresidfp` (GPL-2.0-or-later).
  `doc/bin/tune45.md`, tests `test_tune45.sh`.
- New `examples/c/tunes`: the pfest game's music played from a raster
  interrupt, with the run-time controls on keys.

### cc45: #pragma cc45 optimize(off) / optimize(on)

- The functions defined between `#pragma cc45 optimize(off)` and
  `optimize(on)` (or the one function whose body has `optimize(off)`) are
  compiled as written, to compare a function's code before and after
  optimizing: no IR pass, no inlining of them or into them, and ca45's
  passes leave their code alone (cc45 wraps it in `.noopt_start` /
  `.noopt_end`; ca45 knew only `.noopt_start`, and only its
  redundant-load pass honoured the region: now every pass does). Test
  `test_noopt_xemu.c`, checks in `test_optimizations.sh`.

### cc45/ca45: loop rotation, kept where it costs no bytes (Issue #138)

- A `for` / `while` loop ran its test at the top and a `bra` back at the
  bottom every iteration. Its test now follows the body (the loop's
  entry branches to it once): one branch less an iteration, the same
  code. ca45 starts a label reached only by one branch with the registers
  at that branch (forward, or backward with a resetting label between, as
  the rotated loop's body is), so the body still does not reload what the
  test loaded.
- Kept only where it costs no bytes: cc45 assembles the file with and
  without rotation (two ca45 runs at once) and keeps a function's when its
  code is no larger, and the result when the file's code is no larger; the
  object of the text it keeps is the output. `-frotate-loops` rotates
  without the check, `-Os` and `-fno-rotate-loops` not at all; `-Roptir`
  reports each decision. In the examples it is kept in 136 functions and
  undone in 36; every example is the same size or smaller (315 bytes over
  all), `run_bench.sh` 1.6% faster, loops 3-7%. Tests in
  `test_optimizations.sh`.

### Examples: fcm_graphics; conio's fcm_putglyph

- New `examples/c/fcm_graphics`: full-colour characters, a background for
  each character (the title, a table of the 16 colours) and a 36x21
  plasma of the program's own full-colour characters moved by palette
  cycling alone. On the examples disk, in `capture_screens.py` and in
  `test_examples.sh` (a test build runs 100 frames and reports).
- `<conio.h>`: `fcm_putglyph(x, y, n, fg)` shows a program's own
  full-colour character; `fcm_disable` leaves a space where one was.

### cc45: `T *const *p` is a modifiable pointer to const pointers (Issue #334)

- A `const` after any `*` of a variable's declarator made the variable
  itself read-only: `static const song_t *const *list; list = tbl;` was
  "Assignment to read-only location". Only the last `*`'s qualifiers are
  the variable's now; a `const` between stars marks the pointers it points
  to, and a store through them (`*p = q`, `p[i] = q`, `**p` of
  `int **const *p`) is the error. The second and later names of a
  declaration accept qualifiers between their stars too, and their
  `* const` (`int *a, *const q;`) is read-only after the declaration (it
  was forgotten with the group); `++`/`--` of a `* const` pointer is an
  error. Tests in `test_optimizations.sh`.

### Library: conio's full-colour mode, a background colour for each character; conio_set_width

- `fcm_enable`, `fcm_putch`, `fcm_cputs`, `fcm_cprintf`, `fcm_fill_rect`,
  `fcm_set_line_color`, `fcm_getattr_xy`, `fcm_disable` were declared in
  `<conio.h>` but in no library (`lib/src/conio.c` wrote backgrounds to an
  "attribute RAM" the VIC-IV does not have). Now built on the VIC-IV's
  full-colour characters: the screen becomes two bytes a cell (CHR16) in
  bank 4 or 5; a cell on another background than the screen's shows a
  glyph made from the font (64 bytes, its clear pixels in the background
  colour), kept in a cache of 256 (`fcm_set_cache_size`) from which glyphs
  no cell shows are dropped when it is full. The screen's contents are kept
  across `fcm_enable` / `fcm_disable`. The rest of conio works on two-byte
  cells too. `conio_set_width(40/80)` / `conio_get_width` switch H640,
  keeping the screen where it is (with full-colour mode too). Test
  `test_conio_fcm_xemu.c`.

### Library: malloc and calloc refuse sizes over 64 KB instead of returning short blocks (Issue #203)

- `malloc(n)` for `n` of `$FFFD` or more wrapped the size with its header
  to a few bytes and returned a 4-byte block; `realloc` to such a size did
  the same. `calloc(nmemb, size)` kept only the low 16 bits of the product:
  `calloc(300, 300)` returned a 24,464-byte block. Both now return `NULL`
  (calloc reads the multiplier's full 32-bit product, clearing its upper
  input bytes first). The functions #203 listed (`calloc`, `realloc`,
  `strlcpy`, `strnlen`, `strdup`, `strtok_r`) were already in the library.
  Test `test_malloc_xemu.c`.

### ln45: overlay call stubs of 6 bytes (Issue #332)

- A call into a code overlay from outside it went through a 21-byte
  resident stub (stores of A, the overlay's id and the function, then
  `jmp __ovl_call`). It is now `jsr __ovl_calli` followed by the id and the
  address: 6 bytes. `__ovl_calli` reads them after its return address,
  pulls it off and goes on in `__ovl_call` (A, X, Y, Z kept; a few cycles
  more per call). `--overlay-fast-stubs` keeps the 21-byte form.
- vim2's 159 stubs: 2,341 bytes less of bank 0 (resident 24,252 to
  21,911); pfest's 34: 466 bytes. The overlay test runs with
  `--overlay-fast-stubs` too.

### Examples: hanger

- New `examples/c/hanger`: hangman with a different animal on the gallows
  each level (human, cat, duck, giraffe, elephant, octopus), one player
  against the computer or two players. The words are the 500 most common
  English words of 3+ letters, harder each level. The pictures are generated
  by `gen_gfx.py` (PIL shapes cut into per-level character sets; the
  generated headers are checked in). On the examples disk, in
  `capture_screens.py` and in `test_examples.sh` (the title, and the
  self-playing build reaching a level).

### cc45: the second pointer member of a declaration line (Issue #333)

- `const unsigned char *a, *b;` in a struct made `b` a pointer to
  pointers: the type specifier had already taken `a`'s `*`, and each
  further declarator started from that level. `sp->b[i]` read 2-byte
  entries at `b + 2i`. Each declarator now starts from the type's own
  pointer level. Test `test_member_decls_xemu.c` (several forms, typedef'd
  pointer types, const pointers).

### cc45: a variable of a declaration of several names and a function of the same name are an error (Issue #331)

- `extern unsigned long a, save_line;` and a `static` function `save_line`
  in one file compiled without a word: the check that a file-scope name is
  either a variable or a function looked only at declarations of one name.
  The function then hid the variable, and `save_line` meant the function's
  address (in vim2, replace mode copied the line over the function's
  overlay stub; it worked until a base-page wrapper called through the
  stub). Now the same error as for a declaration of one name. ln45's
  wrappers were not at fault. Test in `test_optimizations.sh`.

### cc45/ln45: the program-wide base-page plan (Issue #304)

- cc45 chose a function's base-page block variables one file at a time
  (16 bytes at most), so deep call chains overflowed into wrappers while
  bytes elsewhere stayed unused. A two-pass build now lets ln45 choose for
  the whole program: `ln45 --zp-plan-out=FILE` writes the plan (greedy by
  estimated bytes saved per byte, every block fitting where ln45 places
  them: no wrapper), `cc45 -fzp-plan=FILE` follows it (no cap, over
  `-fno-zp-locals`). cc45 records its candidates in every object
  (`cc45.zc.<storage symbol>`). Every file should be built with the plan:
  a stale plan leaves overflowing blocks to ln45's save/restore wrappers
  (correct, but larger and slower).
- vim2: pass 2 is 6,716 bytes of code smaller than today's build (overlays
  146,480 to 139,721 bytes), with no wrapper; pass 1 is today's build.
- Test `zp_plan/` (both conventions, a block over 16 bytes, two passes
  converge, a stale plan).

### ca45: TailDedup no longer merges tails reading procs' own base-page blocks (Issue #327)

- A base-page operand of a proc with a `.zar` block is relocated against
  that proc's own block (`<proc>__zar`), so the same text in two procs
  names different bytes after linking. TailDedup merged such tails across
  procs: one function's tail read the other's stale pointer byte (silent
  wrong code). Such an operand now matches only in its own proc, in both
  the exact and the suffix match. Test `test_taildedup_zar.s45` in
  `test_assembler.sh`.

### ln45: several objects in one code overlay (Issue #328)

- Each object of a code overlay exports its marker `cc45.overlay.<name>`;
  a second object of the same overlay (two C files, or C and asm) was a
  "duplicate symbol" error, though files of one name share an overlay.
  The marker no longer counts as a duplicate. Test `overlay_shared/` (two C
  files and an asm file in one overlay, called from another; copied and
  mapped, both conventions).

### cc45/stdlib: shifts and division of wide integers (Issue #330)

- `<intwide.h>`'s `__int64` / `__int128` (`long long`, `int64_t`,
  `__int128`) get `<<`, `>>`, `/`, `%` and `<<=`, `>>=`, `/=`, `%=`:
  `>>` arithmetic, `/` and `%` signed and truncating toward zero (the
  structs have no signedness; the comparisons were already signed). The
  runtime adds `__intN_shr_s`, `__intN_divmod_u` (shift and subtract) and
  `__intN_divmod_s`.
- An integer argument of an operator method is widened to its parameter
  (a `char` shift count pushed X's stale high byte in the stack
  convention).
- A unit emits only the struct methods it calls (each unit that calls one
  has its own weak copy): a program adding two `long long` values was
  5,382 bytes with all of `<intwide.h>`'s operators linked, now 1,004.
- A comment naming `intwide.h` no longer stops the automatic include.
- Test `test_wide_shiftdiv_xemu.c` (both conventions, `-fsigned-default`).

### cc45: several wide integer operations in one expression (Issue #329)

- `v + v + k` on `__int128` (or `long long`) was wrong: the inner sum, a
  struct the type information calls a pointer, made the outer `+` pointer
  arithmetic (`k` scaled by 16) instead of the struct's operator. An
  operation on a wide integer now counts as a wide integer for the
  operation around it (`wideKindOf`), and the operator dispatch takes it.
  Test `test_wide_chain_xemu.c`.

### stdlib: smaller `sid_note_to_reg`; `__basic_call`, `__rom_call` out of crt0 (Issue #322)

- `sid_note_to_reg` uses 16-bit tables of one octave at the PAL and NTSC
  clocks (exact values; the NTSC ones were PAL * 0.963) and 16-bit shifts:
  157 bytes of code and a 48-byte table, was 402 and 48. Octave 8 is
  octave 7 shifted, 1 below the exact value at most (C7 35640, not 35641).
- crt0's `__basic_call` (a BASIC `SYS` of a C function, basic45 `--link`)
  and `__rom_call` (KERNAL calls on the ROM's stack: `<cbm.h>`, the
  overlay loader) are library members of their own (`basic_call.s45`,
  `rom_call.s45`), linked only when used; cc45 declares `__rom_call` only
  in modules whose asm names it. A minimal program: 561 bytes to 296.
  pfest 385 bytes smaller.
- Tests: `test_audio_xemu.c` (A4 at the NTSC clock), a link check in
  `test_assembler.sh`.

### cc45: loads of a global reused across stores to other globals (Issue #320)

- CSE never reused a load: `x[c]` read six times in pfest's `mux_commit`
  was loaded six times, between stores to other arrays. A load from a
  global not declared `volatile` (through `@g`, an element of it, or a
  pointer derived from it) is now reused until something may write that
  global: a store into it, a store through an unknown pointer, a call,
  asm, or any instruction not known to leave memory alone. Stores into
  other globals or locals leave it; a read-modify-write (`x--`) loads
  afresh, so it still updates in place; it carries from a dominating block
  across `?:` diamonds that do not write it. `Module::volatileGlobals`
  keeps loads of `volatile` globals (and static locals) apart.
- The CSE key of an element address now includes its constant offset.
- pfest 958 bytes smaller (471 in the program, 487 in its overlays), vim2's
  code 446.
- Test `test_load_reuse_xemu.c` (reused, read again after a store into the
  same array, through pointers, after a call, across `?:`, a struct
  member, a volatile global read twice).

### cc45: static-allocation locals never live together share storage (Issue #324)

- Every frame vreg of a SAC function had a slot of its own in the
  function's block, temporaries of different statements or branches too,
  and values kept in registers or folded away. `-fsac-slot-sharing` (on
  from `-O1`, `SacSlotShare.cpp`) lays the block out again from a liveness
  of each slot's bytes over the function's finished assembly: slots never
  live together share one `.res`, slots nothing stores take none.
  Conservative where the code is not understood (unknown or indexed
  instructions read every byte of the slots they name; jumps through
  pointers or out of the function keep everything live); address-taken
  slots keep their own storage; functions calling `setjmp` are left alone.
- The issue's `f`: 93 bytes to 5. vim2's SAC overlay 2,749 bytes to 2,347,
  pfest's 957 to 474; the code is the same.
- Test `test_sac_share_xemu.c` (two modules, both conventions, with
  `-fno-zp-locals`): branches sharing, a loop's and nested loops' values
  kept apart, an address-taken local.

### stdlib: `memcpy`, `memmove`, `memset` by DMA; `dma_copy_far` in asm (Issues #325, #319)

- `memcpy`, `memmove` and `memset` fill in one F018B DMA job and start it
  (`dma_mem.s45`): a downward copy for `memmove` when the destination is
  above the source (the command's direction bits 4 and 5), a fill job for
  `memset`. 16, 28 and 16 bytes with a shared 95-byte job builder. I/O at `$D000`-`$DFFF` as the CPU
  sees it; in programs with mapped code overlays an address in the window
  is read where the overlay is kept (`__ovl_dma_fix`). They now return
  their first parameter (the CPU loops returned it 256 higher per full
  page).
- `dma_copy_far` / `dma_fill_far` are asm (`dma_far.s45`, 121 bytes; the
  C was 643) and `__fastcall__`, sharing the job (`dma_job.s45`).
- pfest 480 bytes smaller (it uses `dma_copy_far`), vim2 467. A program
  using only `memcpy` or `memset` is about 125 bytes larger than with the
  CPU loops.
- Test `test_dma_mem_xemu.c` (overlapping copies both ways, lengths 0, 1
  and over 256, return values, colour RAM, the far functions); the
  `__noescape` overlay test copies from an overlay's constants.
- cc45 fixes the GCC torture test pr93213 needed once `memcpy` no longer
  happened to read address 0 as it did: an integer passed to a wide
  integer (`__int128`) parameter of a `static` function, or after a struct
  result's hidden pointer, was not converted (16 bytes were copied from the
  integer as an address); `u128 -= c` with a `char` variable used the low
  byte of `c`'s address; `-1` passed to an `unsigned long` parameter was
  `0x0000FFFF` (now all ones, as assigned). Test `test_wide_args_xemu.c`.

### cc45: static functions in array and struct initializers (Issue #326)

- A `static` function named without `&` in an array or struct initializer
  (`static const fn table[] = { a, b, c };`) was dropped as unused: the
  removal of unused static functions did not count the words of an
  initializer laid out byte by byte, and the build failed with an
  undefined symbol at assembly. They are counted now.
- `&f` of a function inside a nested initializer (an array of structs,
  `{ { 'a', &f } }`) was refused as "not a compile-time constant"; it is
  the function's address, as `f` is.
- Test `test_static_fn_table_xemu.c` (arrays, structs, arrays of structs,
  a function reached only through tables).

### ca45: dead `ldx #imm` over branches and labels (Issue #321)

- cc45 zero-extends a byte with `ldx #0` even when the value is used as a
  byte; ca45 removed such an `ldx` only when X was written again in the
  same straight-line code. It now follows branches and jumps to the file's
  labels: a backward liveness of X and of the N/Z flags the `ldx` sets.
  Anything not known counts as reading both (calls, returns, simulated
  instructions but `ldax #v`, Q instructions but `ldq`, X-indexed
  operands, jumps through pointers or out of the file, data, `.segment`).
- pfest: 845 `ldx #0` down to 631; the program 210 bytes smaller and its
  overlays 224. Test in `test_assembler.sh` (removed on every path dead;
  kept for a read on one path, a branch on its flags, a call, a return, a
  jump out of the file, a label with an offset, a `.segment`, an indexed
  operand).

### ln45: no false "symbols ... overlap" warning (Issue #316)

- The check for symbols of different segments at one address ran with
  every symbol resolution, also before the SAC overlay shares the
  static-allocation blocks: BSS could still reach into the code overlays'
  region then, and a block meeting an overlay function's address warned
  although the final addresses were apart (pfest: a parameter and
  `_set_entry__front__sac`). It now runs once, on the final addresses,
  leaves out constants and the linker's own symbols (the region's bounds,
  base-page blocks) and has the `ln45:` prefix. Test in
  `test_assembler.sh` (`make test`): the shape that warned, and a real
  collision.

### ln45: code overlays in attic RAM (Issue #315)

- `--overlay-store` takes ranges of attic RAM (`$8000000`–`$87FFFFF`) as
  well as chip RAM, any number of them in any banks: each 64 KB bank that
  holds overlays is a file (`.ov1` … `.ov9`). `__ovl_init` loads a file
  for attic RAM into the staging bank (`--overlay-staging`, default 5) and
  copies it up by DMA; `__ovl_call` copies overlays from there as from
  chip RAM (the tables already had the megabyte). Mapped overlays (and
  `__far` functions) cannot be there: a link error.
- `__ovl_attic_bank`/`_first`/`_last_bank`/`_last` give the span the
  files take; `far_attic_init`/`far_attic_enable` leave it out.
- `__ovl_file` is now the number of files, the name and a record per file
  (its name's last character, bank, attic address, length).
- cc45: a global's address as a condition (`if ((unsigned int)sym)`)
  tested only its low byte, so an address `$0800` was false; constant
  conditions branch one way (`test_addr_cond_xemu.c`).
- Tests: `overlay/attic_*.c` (attic RAM, the far heap around it, the link
  error with `--overlay-map`), the overlay test with a chip RAM and an
  attic RAM file.

### cc45: `-floop-idioms` — copy and fill loops as `memmove` / `memset` (Issue #323, off by default)

- A loop that only copies elements between arrays or fills them, with its
  count known before it runs, becomes calls of `memmove` / `memset`
  (`IRBuilderLoopIdiom.cpp`): shifts within an array in `memmove`'s
  direction, several arrays at once, inner loops over whole rows, the loop
  variable's final value kept. Values every call uses (the count, the low
  index, the bytes per element size) are computed once.
- Off by default: in pfest the only loop worth it (`hs_insert`'s shift of
  five member arrays) went from 530 bytes to 507 with the calls' setup, and
  the program linked `memmove` (128 bytes) for it. The decision belongs on
  the IR, comparing the two forms' sizes; and a smaller `memmove` (DMA)
  would change the balance.
- Test `test_loop_idiom_xemu.c` (built with `-floop-idioms`: the loops'
  results, 14 calls where intended, none for a smear or a body with a call).

### cc45: elements of global arrays as `name+off,y` (Issue #318)

- Reading or writing `t[i]` often built the element's address in a
  base-page pointer (`clc; adc #<t; sta p; txa; adc #>t; sta p+1`) and
  went through it (`ldy #0; lda (p),y`). Only a byte table of at most 256
  bytes, read once, used `lda t,y`. Now:
  - a byte element at a byte index of any global array, defined here or
    `extern`, is `ldy i; lda t,y` / `sta t,y`;
  - an element address used by several loads and stores (`t[i]--`,
    `t[i] += 3`, `t[i] |= m`) is `t+off,y` at each, provided the index is
    in the base page and unchanged up to the last use;
  - a byte widened only for the index (`t[i + 5]`) is read as the byte;
  - arrays of at most 256 bytes do the same with elements of 1, 2 or 4
    bytes.
- pfest: 900 bytes smaller (587 resident, 313 in overlays; element
  addresses built in a pointer 151 -> 112); vim2: 471 bytes smaller.
- Tests: `test_elem_y_xemu.c` (an extern array in another module, a
  600-byte one, read-modify-write, the index changed between accesses,
  loops), `test_compiler.sh`.

### cc45: multiplies outside loops are calls of `__mul16` / `__mul32` (Issue #317)

- A 16-bit multiply was the hardware-multiplier sequence inline (about 24
  bytes; 50 for 32 bits) unless `-fmul-call` / `-Os` was given. Now a
  multiply outside loops is a call of the library's `__mul16` /
  `__mul32` (3-11 bytes) by default, and one inside a loop stays inline.
  A constant factor outside loops is shifts and adds only when they are no
  bigger than the call; otherwise the factor goes to the routine through Y
  while A/X hold the multiplicand. `-fmul-call` makes every multiply a
  call (as before), `-fno-mul-call` none (the old default). Loops are the
  natural loops of the back edges (`ir::loopBlocks`).
- A constant factor is an immediate, not a register-pool temporary copied
  to the multiplier (`a * 1000` was 16 bytes of setup).
- pfest: 657 bytes smaller (31,908 -> 31,434 resident, 16,802 -> 16,619 in
  overlays); vim2 150 bytes; the C library 225. Test
  `test_mul_loop_xemu.c` (default, `-fmul-call`, `-fno-mul-call`, both
  conventions).

### cc45: constant decisions on typed values; `_Alignas` expressions (Issue #93, stages 4-5)

- The constant folder decided `if`, `?:`, `while`, `for`, `_Static_assert`
  and `_Bool` conversions on a literal's raw value: `(unsigned)65536` (0 in
  a 16-bit unsigned) was true, so `if ((unsigned)65536)` took the wrong
  branch and `while ((unsigned)65536)` ran. They use the value as its type
  says (`ConstValue::intValue`), as do alignments.
- `_Alignas(expr)` took any expression but a literal or `_Alignof` as 1
  (`_Alignas(sizeof x * 2)` aligned nothing); it is evaluated with ConstEval.
- IRBuilder's `sizeof` visitor and the constant `sizeof` share one
  computation (`staticSizeof`). With stages 1-3, cc45 has one evaluator of
  constant expressions, `ConstEval`. (Type sizes are still computed in three
  places: `TypeInfo`, the parser and IRBuilder.)
- The library, the GCC torture tests, the xemu tests and vim2 compile to
  the same code. Test `test_const_fold_xemu.c`.

### cc45: the parser's constant expressions through ConstEval (Issue #93, stage 3)

- Array sizes, enum values, `_Alignas`, vector sizes and designators were
  evaluated by the parser in host arithmetic without types: casts were
  ignored, so `char a[(unsigned char)300]` had 300 elements and
  `enum { E = (unsigned char)300 }` was 300 (both are 44). They use
  ConstEval now, with the parser's enum constants and the sizes of the
  variables declared so far.
- `_Static_assert(sizeof x == 2, "...")` was "not a constant expression"
  (the folder that checks it knows no variable's size): the parser
  evaluates the condition.
- Bit-field widths take constant expressions (`unsigned b : 1 + 2;`,
  `sizeof(char) * 4`); they had to be literals. One that is not a constant
  is an error.
- The library, the GCC torture tests, the xemu tests and vim2 compile to
  the same code. Test `test_const_parse_xemu.c`, `test_compiler.sh`.

### cc45: one constant-expression evaluator for initializers and case labels (Issue #93, stages 1-2)

- `ConstEval` (`ConstEval.hpp`) is cc45's evaluator of constant
  expressions: the literal arithmetic `ConstantFolder` used (which now calls
  it; the library, the GCC torture tests and vim2 compile to the same
  code), and whole expressions with `sizeof` / `_Alignof` of variables,
  `&&` / `||` / `?:` that evaluate only the operand that counts, casts and
  floats. Unit test `test_const_eval` (40 expressions).
- Static initializers use it: `sizeof x << 1`, `sizeof x % 3`,
  `sizeof lx > 2 ? 7 : 9`, `(sizeof x == 2) && ...` were "not a
  compile-time constant"; a cast's type is kept (`(signed char)200` was
  stored as 200, `(unsigned)-1` in a `long` as -1); `float f = 7 / 2` is 3
  (it was 3.5).
- Case labels use it: `case sizeof x:` was silently `case 0:` (any label
  but a literal was); a label that is not a constant is now an error.
- Test `test_const_eval_xemu.c`. Still to do: the parser's array sizes,
  enum values, `_Static_assert` and bit-field widths (stage 3).

### Internal: one AST walker (Issue #94)

- `ASTWalker` (`AST.hpp`): a visitor that walks into every child node in
  source order; a pass overrides only the nodes it acts on. `IRBuilder`'s
  `CaseCollector` uses it (39 lines instead of 89, the same nodes walked).
  The visitor classes that walked nothing are gone: `StructRegistrationVisitor`
  (never used), `FunctionAnalyzer::collectFunctionCalls` (never called), and
  `AddressTemplateDetector` is no longer a visitor (46 empty methods). The
  legacy code generator's visitors went with #92. Unit test
  `test_ast_walker` (`make test`): a call in each of 39 places is reached.
- Makefile: each host archive (`lib45-*.a`) is made anew; `ar rcs` never
  drops a member, so an object removed from the sources stayed in an
  existing archive.

### Removed: the legacy AST-level CodeGenerator (Issue #92)

- `CodeGenerator.cpp` / `.hpp` (about 400 KB), `CodeGeneratorDWARF.cpp`
  and the code only they used (`ZeroArgCallDetector`,
  `AddressSpaceValidator`, `AddressTemplates`, `FieldStripedOffsetCalc`)
  are gone. No tool had linked them since the IRBuilder → IRCodeGen path
  replaced them; they were only built into `lib45-phases.a`. Comments and
  docs that pointed at them are updated.

### cc45: `sizeof` of a variable in a static initializer (Issue #312)

- A static initializer with `sizeof` of a variable (an `extern` array, but
  also one defined in the same file) was emitted as zeros: a scalar
  (`unsigned x = sizeof m;`) went to BSS, and a braced list fell back to a
  path that wrote 2-byte words, so the issue's `{ { b, 4 }, { m, sizeof m } }`
  came out as two zero words, too short, losing every member. `sizeof` of a
  type or variable (not a variable-length array) is now a constant there,
  in expressions too (`sizeof m / sizeof m[0]`, `(unsigned)sizeof m - 1`),
  for globals and `static` locals.
- An initializer that is not a compile-time constant is an error
  (`initializer of 'x' is not a compile-time constant`, `initializer
  element of ...`) instead of zeros.
- Tests `test_extern_sizeof_xemu.c` (the arrays defined in another module),
  `test_compiler.sh`.

### ln45: up to 255 code overlays (Issue #313)

- From the 44th overlay on, a program called the wrong code: `__ovl_load`
  indexed the 6-byte entries of `__ovl_table` with `(id - 1) * 6` in X,
  which wraps past 255 (the 44th overlay read halves of the 1st and 2nd
  entries). ln45 now writes the table as six tables of a byte per overlay
  (`__ovl_table0`...`__ovl_table5`), which `__ovl_load` reads with
  X = id - 1, copied and mapped.
- 255 overlays work (an overlay's id is a byte); 256 or more, counting the
  `__far` functions' automatic overlays, are a link error instead of a
  program that misbehaves.
- Test: 44 and 255 overlays (and 255 mapped), each returning its own
  number, and the 256-overlay link error (`test_xemu.sh`).

### cc45: `unsigned (*fp)(long)` at file scope, `sizeof` of a function pointer type

- `signed` or `unsigned` alone as a function pointer's return type at file
  scope (`unsigned (*fp)(long);`, `const unsigned (*t[2])(int);`) was a
  parse error ("Expected return type"); it means `int` (C17 6.7.2p2).
- `sizeof(int (*)(long))`: a function pointer type name in `sizeof` was a
  parse error.
- A file-scope function pointer declared with `signed` before its type
  (`signed int (*sp)(long)`) returned an unsigned result (`sp(1) < 0` was
  always false); the result is signed, as it was for a local one.
- Test `test_plain_unsigned_fnptr_xemu.c`.

### ln45 / cc45: a call through a prototyped pointer reaches only functions with its parameters

- ln45 took every call through a function pointer to reach every function
  whose address is used, so none of those functions could share base-page
  block bytes or SAC overlay storage with any function that calls through
  pointers. cc45 now records each function's parameter slots
  (`cc45.fsig.<f>.<sig>`: `char`, `int`, pointers and structs by value 2,
  `long` 4, `float` 5, `v` variadic) and each prototyped pointer it calls
  through (`cc45.isig.<f>.<sig>`); ln45 adds the calls only to functions
  with the same slots. An unprototyped pointer (`int (*)()`), a cast at the
  call, a virtual call and inline asm still reach all of them
  (`cc45.icall.<f>`).
- The library's asm files say they make no calls through pointers
  (`cc45.icallinfo`) except crt0's `__basic_call` / `__rom_call`,
  `__ovl_call` and `__vformat`; a marked asm object's labels are not taken
  to be called through typed pointers unless they say `cc45.fsig.<f>.any`
  (`exit`, the `__builtin_*` aliases). Before, every label of crt0 counted
  as calling through any pointer, which undid any narrowing.
- A function called through a pointer of another type (a cast at the
  assignment) is undefined behaviour; such a pair may now share storage.
- vim2 is unchanged (it has no function pointers). Test
  `test_icall_sig_xemu.c`; `ln45 -vv` lists the indirect calls.

### ln45 / ca45: the base-page blocks' area starts where the register pool ends (Issue #291)

- The functions' base-page blocks and `__zp` variables were placed in
  `$80`-`$E9` (106 bytes). ca45 now exports `cc45.bptop` from every
  object: the end of the register pool (`$30`-`$7F`) its instructions name
  (an indexed operand counts as reaching every byte above it). ln45 starts
  the area at the largest, so a program whose code uses the pool up to
  `$45` gets `$46`-`$F1` (172 bytes). An object without `cc45.bptop` (from
  an older ca45) counts as using all of the pool.
- New ca45 directives: `.bptop $nn` states an object's pool end (the
  float code names the ROM's FAC at `$63`-`$71` with the base page at 0),
  `.bpindex n` how far the indexed operands that follow reach (cc45 says 5
  around its float copies; conio, `__vformat`, `pf_format` and `__zp_args`
  say theirs).
- cc45's 32-bit temporary moved from `$EA`-`$ED` to `$F2`-`$F5`, the float
  code's temporaries from `$F0`-`$F4` to `$F6`-`$FA`: the area ends at
  `$F1`. One file's `__zp` variables can take 98 bytes (they could reach
  the 32-bit temporary at `$EA` before).
- vim2 (176 bytes, `$42`-`$F1`): 10 of the 14 files it builds with
  `-fno-zp-locals` (edit, fileio, change, put, ex, disk, subst, mapkeys,
  mapcmd, map) can drop it together with no wrapped functions and the
  resident code unchanged: 3,265 bytes smaller (124,853 to 121,588). With
  the 106-byte area the same build needs 49 wrapped functions and does not
  link. All 14 files link now too, but with 15 wrapped functions. Test `test_zp_area_xemu.c`; the overflow test's
  chain is 14 functions long.
- Test `test_bp_cpuport_xemu.c`: with the base page moved off page 0,
  base-page `$00`/`$01` are RAM (the CPU port answers only at CPU address
  `$0000`/`$0001`), on xemu.

### cc45 / cp45: a macro redefined differently is warned about (Issue #311)

- A `#define` of a macro already defined with another replacement list or
  other parameters (C11 6.10.3p2; white space aside) warns at the new
  definition and notes the previous one (a file and line, the command
  line's `-D`, or that it is predefined). An identical redefinition is
  silent. In vim2 a second `REG_SMALL` silently replaced the first.
- `#warning` reports its own line (it said the next one).

### cc45: values computed in their local's base-page home

- A value whose one use stores it into a local kept in the base page (a
  function that makes calls keeps its most used locals there) is computed
  in that home instead of a temporary copied over, when nothing between
  the computation and the store mentions the local (`findStoreTargets`).
  vim2's code 212 bytes smaller. Test `test_store_target_xemu.c`.

### cc45: 16-bit globals read where they are used

- A 16-bit or pointer global (or an imported one) loaded for one use, an
  add, subtract, compare or store coming next, is read there instead of
  copied into a temporary first, as longs were; between the load and its
  use only instructions that write no memory and read none but the
  function's parameter storage are allowed (so `ga + x` with a parameter
  `x` qualifies). vim2's code 1.7% smaller (1.7 KB), the library's C part
  160 bytes. Test `test_load16_xemu.c`.

### cc45: call arguments computed in their slots

- An argument of a call (ZP convention) whose value is computed just for
  that call, in the same block, with nothing in between that may use the
  parameter block ($10-$2F: another call, division, float code, inline
  asm), is computed in its parameter slot instead of a temporary copied
  there before the `jsr` (`IRCodeGen::findArgTargets`; the allocator keeps
  such a temporary at its fixed address). vim2's code 3.4% smaller (3.6
  KB). Test `test_arg_target_xemu.c`.

### cc45 / ca45: 32-bit code, round two

- A long loaded from a global (or an imported one) whose one use is the
  next instruction (an add, subtract, compare or store) is read by that use
  where it is, not copied into a temporary first.
- A long `+ 1` / `- 1` (`++`, `--`, `+= 1`, `-= 1`, `+ 0xFFFFFFFF`) is `inq` /
  `deq`: in place (`g++` on a global: `inq _g`, 5 bytes for about 40),
  else `ldq` / `inq` / `stq`. The in-place increment of a global also looks
  past the IR's `nop`s (`h -= 1` was missed). ca45 accepts `inq` / `deq`
  (the 45GS02's names) for `incq` / `decq`.
- vim2 532 bytes smaller, the library's C part 140.

### ca45 / cc45 / objdump45: 32-bit code

32-bit values move and shift with the 45GS02's Q instructions (measured with
`src/test/opsize.py`: vim2's code 3.8% smaller, the library's C part 4.2%;
their 32-bit code 27% and 22%):

- ca45 **`QuadMove`** pass: a 32-bit store a byte at a time (`sta x` `stx x+1`
  `sty x+2` `stz x+3`) is `stq x`, 4 bytes instead of 8 on the base page, 5
  instead of 12 absolute; the same loads are `ldq x` when the flags of the
  last one are not read (`-PNoQuadMove` turns it off).
- The 32-bit shift simops (`lsl.32` `lsr.32` `asr.32` `rol.32` `ror.32`) are
  `aslq` `lsrq` `asrq` `rolq` `rorq`: 3 bytes a bit on `.q` instead of 13.
  `cmp.32` with a memory operand is `cpq` (it no longer changes A).
  32-bit `mul`/`div` move their operands and result with `stq`/`ldq`.
- cc45: a long plus a byte constant adds into Q and carries into X, Y and Z
  only as far as the carry goes; an `int`/`char` zero-extended to a long no
  longer loads X twice. `CC45_OPMARK=1` marks each IR instruction's code.
- objdump45 shows Q instructions (`ldq`, `stq`, `aslq`, `cpq` ...) instead of
  two `neg` and the base instruction.
- Test `test_quad_xemu.c`.

### cc45

- **`c ? x : 0` with a long** (Issue #310): an arm narrower than the
  result (a literal 0, an `int`, a `char` against a long) was copied in
  without being widened, so the result's top bytes kept whatever was in Y
  and Z. Arms are now widened to the result (zero or sign extension by the
  arm's type). Test `test_ternary_widen_xemu.c`.
- **A pointer in `&&` / `||`** (Issue #309): `k && b && c` with pointers took
  `c`'s low byte as its truth value (false for a pointer at `$xx00`) when an
  earlier function in the file had an `&&` result with the same vreg number:
  the set of vregs known to be 0/1 was not per function. Test
  `test_bool_ptr_xemu.c`.
- **`extern` in a block** (Issue #308): `extern int g;` or `extern int
  f(int);` inside a function was a syntax error. It declares the
  file-scope name for the block (a local of that name is hidden until the
  block ends; one defined in another module is imported).
- **Calls in a `?:`** (Issue #307): a call through a function pointer (a
  variable, an array element, a struct member, a parameter, `(*fp)()`) was
  typed `int` wherever its type was needed before the call was built, so
  `hook ? hook(a) : 0` kept only 16 bits of a `long` result; it has its
  pointer's result type now. And a call in an arm of a struct-valued `?:`
  passed a scalar argument by address (`k ? f(size) : z` gave `f` the
  address of `size`); arguments are values.
- **Purity inference** (`-fipa-pure-const`, from `-O1`): a function of the
  same file that reads only its parameters and own variables, writes only
  its own variables, has no loops or recursion and calls only const / pure
  functions is treated as const (or pure), as if declared so: repeated calls
  share a result, unused ones are dropped, calls in a loop's header are
  hoisted. It never reads memory itself, since volatile loads are not
  marked in the IR (a hardware register read must keep its calls).
- **CSE across basic blocks** (Issue #294): a costly value (a multiply, a
  division, an element address, a call of a pure / const function)
  computed in a block that dominates another is reused there, when nothing
  on the way changes its operands (it was carried only into a block whose
  one predecessor was the block before); and a constant operand compares by
  its value, so `a * 7` twice matches (each `7` had a vreg of its own).
  Cheap values (`len + 16`, the issue's example) are still recomputed:
  carrying them was measured larger on the library (by 3.2 KB) and smaller
  only on vim2. The library's C code is 8.8 KB smaller, vim2 201 bytes.
- **`**p` of a `char **`** (Issue #303): dereferencing a pointer to a
  pointer twice loaded 16 bits instead of one `char` (the next byte became
  the high byte) and compared them with `cmp.16`, so `**p < 'x'` was
  usually wrong. `*p` of a pointer to a pointer had no type for what it
  points to; it has now, down any number of levels (`***q`), for locals,
  parameters and globals (a global `char **` claimed to point at a `char`)
  and through pointer arithmetic on an array of pointers (`**(names + 1)`).
- **Smaller calls and labels** (Issues #296, #297): an 8-bit value is
  loaded with `ldx #0` (its high byte); before a ZP-convention call, whose
  arguments are all in `$10`-`$2F`, that load is dead and is dropped when
  the callee clobbers X anyway (`lda k / sta $10 / jsr f`). And the N/Z
  flags of a dropped load, restored with `inx / dex` (or `ora #0`) on the
  fall-through into a label, are not restored when the code there sets
  them before reading them. vim2: 176 bytes smaller, 43 -> 9 `inx/dex`.
- **Pure and const functions** (Issue #76): `__pure` / `__attribute__((pure))`
  (no side effects) and `__attribute__((const))` (the result depends on the
  arguments alone), on any declaration of a function. From `-O1`, a repeated
  call with the same arguments reuses the first result (a pure one's only
  while nothing writes memory in between), an unused call is dropped, and a
  call in a loop's header with invariant arguments is hoisted before the
  loop. `<string.h>`'s `strlen`, `strcmp`, `strchr`, `memcmp`… are `__pure`,
  `abs`/`labs` const. (`__const` stays GCC's spelling of the `const`
  qualifier.) An `__attribute__((const))` was not seen at all: the name is a
  keyword token, which the attribute parser skipped.
- **Function pointer parameters**: an attribute after a parameter's name
  (`void (*cb)(int *p __attribute__((noescape)))`, as Clang headers write
  it) or an array suffix (`int (*f)(const int a[])`) in a function pointer
  type was a syntax error ("Expected ')' after function pointer parameter
  list"); both are accepted (an array parameter is a pointer).
- **A warning for `__noescape` data leaving its overlay** (Issue #301,
  phase 2): cc45 records each call that passes the address of data kept
  with an overlay's code (followed through copies, offsets, a pointer read
  from a kept table, a local it is stored in), and ln45 warns, with the
  line and the chain of calls, when the callee can call into another
  overlay (as `msgf` -> `vfmt`), where the data is not in the region. vim2
  with the pragma in its overlay files: 25 such calls.
- **Constants kept with an overlay's code** (Issue #301): `__noescape` (or
  `__attribute__((noescape))`) on a read-only object, and `#pragma cc45
  noescape_strings` for the string literals in functions (`__escape "…"`
  keeps one resident), promise that the address stays in the file's code;
  cc45 then keeps the data in the overlay's image (copied or mapped), or in
  the far chunk of the `__far` functions that use it, instead of bank 0.
  Literals stored in static initializers stay resident; ln45 refuses a
  reference from outside the overlay (no call stub for data). The starting
  values of local arrays and structs are always kept with their code. vim2
  with the pragma in its overlay files: 1,993 bytes less resident data.
- **Capital letters are `$C1`-`$DA`** (incompatible; with Issue #300): in
  PETSCII literals (the default encoding and `p"…"`), cc45 and ca45 (`.text`,
  `'A'`) wrote `A`-`Z` as `$61`-`$7A`; now `$C1`-`$DA`, BASIC's `ASC("A")`
  (193) and what disk45's `-p` writes, so a string compiled by cc45 and a
  text file converted by disk45 have the same bytes. basic45's `p"…"`
  follows. The two forms of the capitals look the same on screen, and the
  ctype functions still take both; the library follows: printf's `%E`/`%G`
  print cc45's `'E'`, scanf's `L` modifier, `<input.h>`'s SHIFT+letter
  (`$C1`-`$DA`). Code comparing with `$61`-`$7A` by number needs changing.
  A character constant is now its byte read as a `char`: negative from
  `$80` up when plain `char` is signed (`-fsigned-default`; `'\xff'` is -1,
  as in GCC), so `c == 'S'` still holds for a signed `char c`.
- **Shorter parameter thunks** (Issue #292): a ZP-convention SAC function's
  entry copied its parameters from `$10`-`$2F` into their storage with an
  `lda`/`sta` per byte (4-5 bytes each). It now calls `__zp_args` with a
  list of the parameters' sizes and homes (3 bytes a parameter), as the
  stack convention's thunks already did, when that is shorter. vim2: 614
  bytes smaller. The copy is a loop now: a few dozen cycles more per call.

### Standard library

- **`far_malloc` from attic RAM** (Issues #305, #306), off by default:
  `far_attic_enable(first, last)` checks the range of attic RAM
  (`$8000000`-`$87FFFFF`) can be written and read back and lets the far heap
  hand it out: `far_malloc(n, BANK_ATTIC)`, `far_malloc_long(n, BANK_ATTIC)`
  for more than 64 KB (`far_size_long`), and `far_malloc_current` after
  banks 4 and 5 are full. A buddy allocator: power-of-two blocks aligned to
  their size (one of 64 KB or less never crosses an attic bank), merged with
  their buddy when freed, any number of them (two bitmaps; `far_attic_init`
  takes the granule and the program's memory for them, 128 bytes for 32 KB
  granules; `far_attic_enable` uses 4 KB and 1 KB of its own). A program
  that never enables attic RAM links none of it, and one that uses only
  attic RAM (`far_attic_malloc`, `far_attic_free`, `far_attic_size`) not
  the chip RAM heap either: 3.2 KB, and 1.3 KB for `far_attic_init` (a
  member of its own; both can be compiled into a program's overlays).
  `far_attic_init` sets up only the allocator; `far_attic_hook()` (which
  `far_attic_enable` calls) lets `far_malloc`/`far_free` reach it, so a
  program that calls `far_attic_malloc` itself takes no address of it
  (ln45 assumes a call through a pointer can reach any such function). The
  bookkeeping is 16-bit, in granules. A `far_ptr_t` keeps its 3
  bytes: banks `$80`-`$FF` are attic RAM (bank `$80 + n` is
  `$8000000 + n * 64 KB`), so `far_add` and the other `far_ops.h` functions
  cross its banks, and the `far_read_*`/`far_write_*`/`far_memcpy*` DMA jobs
  reach it unchanged. `far_attic_available()` gives the free bytes. Attic
  RAM is slower (DMA only, through the hyperRAM) and not on every MEGA65
  (`far_attic_enable` returns 0 then). Test `test_far_attic_xemu.c`.
- **`far_reserve(first, last)`** (Issue #306): ranges of banks 4 and 5 the
  far heap never hands out (a program's buffers at fixed addresses), as the
  code overlays' store already was; `bank_reset` keeps them.
- `far_malloc` with a bank full: its "no free block" (`-1`) was compared as
  unsigned and never seen, so it went on with a record past the end.

### disk45

- **`-p` / `-a2p` / `-p2a`** (Issue #300): `|` became `$7D` (the byte of
  `}`, so the round trip turned `|` into `}`) and `~` `$A8`; punctuation now
  keeps its ASCII byte, as cc45 encodes it and the MEGA65's ASCII fonts
  (`FONT A`/`B`) show it. Back to ASCII, both forms of the capitals
  (`$61`-`$7A`, `$C1`-`$DA`) are `A`-`Z` (`$61`-`$7A` came back lower case),
  and a `$00` byte no longer ends the file.
- **BLOCKS FREE** (Issue #300): D64, D71, D81 and D65 counted the directory
  track's free sectors (D81: 3196 on an empty disk, 36 too many, and 36
  "free" on a full one); now as the drives count them (664, 1328, 3160).

### ln45

- **The SAC overlay takes functions in code overlays** (Issue #302): the
  static-allocation blocks (`<f>__ar`) of SAC functions never active at the
  same time share storage, but a function in a code overlay was always left
  out: the check that its object holds the definition in use compared its
  address with a place in the resident text, and an overlay function's is
  in the overlay region. Each overlay function kept a block of its own in
  bank 0. Now they share like resident ones (calls through the stubs are
  calls in the graph, so overlay A -> resident -> overlay B keeps them
  apart). vim2: 5,120 bytes of bank 0 freed (BSS 12,742 -> 7,622).
- **Code overlays in two banks** (Issue #299): the overlay store was one
  64 KB bank, so a program whose overlay code grew past it could not link.
  `--overlay-store` now takes a second range in the next bank
  (`--overlay-store=0x41800-0x4FFFF,0x50000-0x5FFFF`): each overlay goes
  into the first range with room for it, those of the second into
  `<program>.ov2` (`<PROGRAM>.OV2` on the disk), which `__ovl_init` loads
  after the first (it loads each file to the address the file starts
  with). `__ovl_store2_bank`/`_first`/`_last` give the second bank's part,
  which `far_malloc` leaves alone. An overlay that fits nowhere is a link
  error naming the range to add.
- **The overlay description is no longer loaded** (Issue #298): ln45 wrote
  the description of the overlays and their symbols (for nm45 and
  objdump45) at the end of the overlay file, so the program loaded it into
  the overlay store: it counted against the store's 64 KB bank (vim2's link
  failed with 56.3 KB of code) and took far memory past
  `__ovl_store_last`. The code is now `<program>.ov1` (on the disk
  `<PROGRAM>.OV1`, was `.ovl` / `.OVL`), the description `<program>.ovd`,
  never loaded; only the code counts. nm45 and objdump45 read either file
  (with the other next to it); the old `.ovl` files are not read.

### cc45

- **"could be 'unsigned int'" note**: given for a `static` function's
  parameter that every call passes a non-negative value, even when it was
  already unsigned (`unsigned int`, or a plain `int`, unsigned by default).
  Now only for a parameter declared signed.
- **`__likely(x)` / `__unlikely(x)`** (Issue #75): branch hints. On an
  `if`'s condition (also under `!`) the branch not expected to run is
  placed after the function's `rts` (a new IR pass, `-freorder-blocks`, on
  from `-O1`), so the expected path falls through the conditional branches
  and into the return. `__builtin_expect(x, c)` with a constant `c` is a
  hint too (it was ignored).
- **`~` on a constant** (Issue #289): the constant folder computed `~` in 64
  bits, so `~0x8000` (an `unsigned int`) was -32769 instead of `0x7FFF`:
  cc45 warned "integer literal -32769 exceeds 16-bit range, promoted to
  long" and computed `p & ~0x8000` in 32 bits; `~0xFFFF` was -65536, not 0.
  `~` now folds in the constant's width. `~` and `-` of a char cast are
  ints, as C promotes them (`~(unsigned char)1` was 254, now -2).
- **Byte operations with an out-of-range constant** (Issue #288): `p & ~0x80`
  on an `unsigned char` became `and #-129` (the int constant of a 16-bit
  AND narrowed to 8 bits), and ca45 warned "8-bit operand overflow" at every
  build; `p - 300` was `sbc #300`, `p + -3` `adc #-3`. The constants of the
  narrowed operations are now the bytes (`and #127`). The code was right;
  the warning was noise.
- **Smaller code** (Issues #290, #292, #293, #295; vim2: 72,087 → 68,347
  bytes, -5%):
  - constant arguments are stored straight into the parameter block (`lda
    #'d' / sta $10`), not computed into a register-pool temp, truncated and
    copied there: a `ZEXT`/`SEXT`/`TRUNC` of a constant is a constant, and a
    constant used as a ZP-convention argument is not materialized (#290);
  - the arms of a ternary compute into its result (no temp copied to it;
    an arithmetic or logic result, not a constant),
    and a store to a register-pool temp that the same straight-line code
    stores again before reading is removed (#293);
  - a 16/32-bit value in memory is tested by OR-ing its bytes in place
    (`lda b0 / ora b1 / ora b2 / ora b3`), not loaded into A/X/Y/Z and OR-ed
    through scratch; a test whose outcome is known on the path (`if (!block
    && !len) ... else if (!block || ...)`) becomes a plain branch (#295);
  - a parameter used only where no call has run yet stays where the caller
    put it in the parameter block, also outside the entry block (the entry
    thunk does not copy it) (#292).
- **`break N`** (Issue #71): leaves the N innermost loops and `switch`es in
  one jump (`break 2;` out of two nested `for` loops), instead of a `goto`
  or a flag. A `switch` counts as a level, `repeat(N)` does not; more
  levels than enclose it is an error. The VLAs of the loops it leaves are
  released.
- **Conflicting redeclarations of a global are errors** (Issue #287): a
  file-scope object declared again with another type (`unsigned int
  a[27];` then `static unsigned int a;`, another array size, signedness,
  qualifier or `__zp`), `static` after a non-static declaration (or a
  non-static definition after a `static` one), or initialized twice, was
  accepted, and the later declaration won: the array got 2 bytes, and
  writes to it overwrote the BSS after it. Compatible ones (tentative
  definitions, `extern` then the definition, `extern int a[];` then
  `int a[27];`, `static` then `extern`) are still accepted.
- **`__zp` globals** (Issue #67): `__zp int counter;` (or a `static __zp`
  local) lives in the program's base page: every access is a base-page
  instruction (2 bytes, 1 cycle less). ln45 places the variables at the top
  of `$80`-`$E9`, below them the functions' base-page blocks; initial values
  are copied there at startup (`__zp_init`, generated by ln45, called by
  crt0). Code an `__interrupt` handler reaches may not use them (its base
  page is another; a link error). The earlier `__zp` support put them in a
  `zp` segment at `$02` of every object, unrelocated, and dropped initial
  values. ca45 has `.zpsym` for it.
- **A local that shadows an enum constant** (Issue #286): the parser put
  the constant's value in for its name everywhere, also where a local,
  parameter or `for` variable of that name hid it (`{ char E = c; s = E; }`
  read the constant; `for (char G = 0; ...; G++)` was an error). The
  declaration hides the constant until its scope ends, and an enum defined
  in a block ends with the block.
- **A local that shadows a global** (Issue #285): a local or parameter
  with the name of a `const` global could not be assigned ("Assignment to
  read-only location"); it is a new, writable variable. And a variable
  declared in an inner block with a global's name stayed in force after
  the block: `{ char g = c; } return g;` read the block's `g`, not the
  global.
- **Dead stores to temporaries' registers left out**: a temporary was
  stored to its zero-page register (`$30`-`$7F`) even when every use took
  it from A/X and nothing read the register (`return a[i];` stored the
  index and the element and never read them). Such stores are no longer
  emitted (not in functions with inline asm, that index a register or
  take its address (a float copied byte by byte), or in a file with nested
  functions; `CC45_NO_POOL_PRUNE=1` keeps them). 1662 bytes smaller over
  the test programs and examples (ZP convention), 2275 (stack).
- **Char subtraction and negation in 8 bits** (Issue #182): `c = a - b`
  and `c = -a` on chars were computed in 16 bits and truncated (only `+`,
  `*`, `&`, `|`, `^`, `<<`, `~` were narrowed). A difference used as an int
  still keeps 16 bits. The narrowed operation reads its operands' bytes
  directly instead of 16-bit extensions of them, and an 8-bit negation is
  `neg a`, an 8-bit `~` is `eor #$FF`. 2063 bytes smaller over the test
  programs and examples (rogue 509, musicgen 329, invaders 322).
- **A bitfield wider than its type is an error** after a comma and when
  unnamed too: `int a, e : 17;` and `int : 17;` were accepted and kept 16
  bits (only the first declarator of a member line was checked). A
  `long long` bitfield's error names the problem instead of "at most 16
  bits". GTE `bitfld-4` (`int b:20`, a 32-bit int) is skipped like
  `pr98366`: it passed only because its value fit in 16 bits.
- **Parameter narrowing** (`-fparam-narrowing`, from `-O1`): an `int`
  parameter of a `static` function that every call passes 0-255 (a
  constant, an `unsigned char`, `x & 0xFF`) is passed as a byte, when each of
  its uses costs nothing zero-extended (a byte use, a 16-bit add/sub,
  and/xor or comparison). A parameter used otherwise (multiplied, stored,
  passed on, ...) keeps its type, so the function does not grow. Test
  `test_param_narrowing_xemu.c`.
- **Zero-extended bytes read in place**: a byte variable or parameter
  zero-extended for one 16-bit add/sub, and/xor or comparison is read where
  it lives, with 0 for its high byte (`lda x; clc; adc c; bcc *+3; inx`,
  `cpx #0; bne +; cmp c`), not first widened into a 16-bit temporary. LICM
  leaves such an extension at its use. 1115 bytes smaller over the test
  programs and examples (ZP convention), 1330 with parameter narrowing.
- **A signed int against an unsigned char is signed**: `signed int s = -3;
  unsigned char c = 245;` compared and divided unsigned (`s >= c` was true,
  `-6 / c` with `c = 3` was 21843), also with `-fsigned-default`; the
  char's values all fit in the signed type, which C promotes it to. `/=`,
  `%=` and `*=` follow the same rule (they did not consider a wider signed
  type at all: `signed long l; l /= (unsigned int)u` divided unsigned).
  Test `test_char_promotion_xemu.c`.
- **A signed char against an unsigned char**: both promote to int, but they
  were compared in 8 bits, where -1 and 255 are the same byte (`sc < uc`
  was false for -1 and 255, also for -1 and 1), and divided unsigned (`/`,
  `%`, `/=`, `%=`). They are now computed in 16 bits, signed.
- **Compound assignment widens its right side by its signedness**: the
  right side was always zero-extended to the left side's type, so
  `long l; l += (signed char)-1` added 255 and `int s; s /= (signed char)-3`
  divided by 253.
- **Char sums keep their carry**: `+ - * <<` of chars are ints, also as
  the operand of another char operation: `a + (b + c)` and `a + b + c` of
  unsigned chars cut `b + c` (or `a + b`) back to 8 bits (200 + 200 + 200
  gave 344).
- **Narrow arguments widen by their own signedness**: an `unsigned char`
  passed to a `signed int` or `signed long` parameter was sign-extended
  (200 arrived as -56); this hit every `int` parameter with
  `-fsigned-default` (the library is built with it). A constant still
  takes the parameter's signedness (`f(-1)` to a `signed long` is -1).
  Test `test_char_promotion_xemu.c`.

### ca45 / ln45

- **The dead `LDX #imm` pass removed loads a Q instruction needed**: an
  `ldx #imm` followed by `stq` (Q is A:X:Y:Z) and another `ldx` was taken
  for dead, since the pass listed the instructions that read X and the Q
  instructions were not among them: `ldx #252 / stq $10 / ldx #0` passed
  -1000 as `$FFFF0018`. The pass now passes over only the instructions
  known not to read X. (cc45 had not emitted this sequence before.)
- **Overlay → resident → other overlay returns into the right code** (Issue
  #284): `__ovl_call` brought a caller's overlay back on the return only
  when the call came from the region, so when resident code that overlay
  `a` called called overlay `b`, `b` stayed in the region and the resident
  function returned into `b`'s bytes at `a`'s return address. The return
  now brings back the overlay the innermost overlay call still running
  entered (none at the top level, so `main` calling `a` and then `b` copies
  nothing back). Test `src/test-resources/overlay/` result [6], copied and
  mapped overlays, both conventions.
- **ln45: a C program must end below `$C000`** (Issue #283): `$C000`-`$CFFF`
  reads as ROM in C65 mode, but the only check compared the program's end
  with the 16-bit stack top, so a program built with `-fno-stack16` (stack
  top 0) or `-fstack-top=$FFF0` linked with its BSS and base page above
  `$C000` and failed at runtime. ln45 now fails for a program ending above
  `$C000` with either stack, and for a stack top at `$C000` or above;
  `--ram-top=ADDR` moves the limit for a program that maps RAM there. The
  "above the stack top" error no longer suggests `-fno-stack16`.
- **Redundant loads kept for their flags** (Issue #282): the
  redundant-load pass removed an `lda`/`ldx`/`ldy`/`ldz` whose register
  already held the value although the load's N/Z were read: `cr = c == 13;
  if (c == 13 ...)` reloaded the boolean for a `bne` after an `ldx #0`, and
  the branch tested X (a CR was never recognised at `-O2`). Its guard
  against a following branch compared lowercase mnemonics with uppercase
  names and never applied. A load now goes only when the flags already
  reflect the register or are set again before anything can read them (a
  branch on N/Z, `php`, a jump, a return, a call to a function not known
  to set them). The flag tracking also records that `pla`/`plx`/`ply`/`plz`
  set N/Z, and that `plp`, `bit` and the instructions it does not model
  change them. Tests `test_ca45_redundant_load_xemu.s45`,
  `test_redundant_load_flags_xemu.c`.
- **Weak absolute symbols**: `.weak x` / `x = value` is used at its value
  in the defining object; such an object now records the ones its code
  used (`OPT_WEAKUSE`), and ln45 refuses a program that gives one of them
  another value (before, the object silently kept its own value while the
  rest of the program got the new one). Overriding a default nothing uses
  stays possible.
- **`.extern` expressions**: an imported symbol in a form a relocation
  cannot hold (`ext * 3`, `.word ext / 2`), where its value is needed while
  assembling (`.res ext`, `x = ext + 1`), or in a form the assembler does
  not relocate (`#(ext + 2)`, `.byte <ext`) is an error; these were
  assembled with the import's placeholder 0 or a relocation of the wrong
  value, without a word.
- **Data after a return**: `.byte`/`.word`/... (and the code after them)
  right after an `rts`/`rti` with no label in between was skipped as dead
  code, leaving zeros (or nothing at a segment's end) where the parser had
  placed it.

### objdump45 / nm45 / ln45 / cc45

- **A directory as input**: `objdump45 -h <directory>` (any option, and
  `-D`), `nm45 <directory>` and `ln45 <directory>` (also `-l <directory>`)
  ended with an uncaught `std::ios_failure`; they now report "is a
  directory" and exit with status 1 (objdump45 and nm45 go on with the
  other files). ln45's library search skips a directory with the library's
  name. `objdump45 -D` also exits with 1 when it cannot open its files (it
  exited with 0).
- **cc45 with a directory as input**: `cc45 <directory>` (and cp45) read
  it as an empty source file (a one-step build then failed with "undefined
  symbol '_main'"); it is now an error ("Input file is a directory"). The
  `#include` search skips a directory with the header's name.

## [v1.1.0] - 2026-10-16

Programs can be larger than bank 0: code overlays (`#pragma cc45
overlay(name)`, copied into a region or mapped into a window with MAP) and
`__far` functions (kept in far memory and mapped in when called, packed by
the call graph), with their file inspected by nm45 and objdump45 and shown
in the linker map. Much of the standard library was rewritten in assembly
(conio, the scanf engine, strtol/strtoul, strtok, qsort/bsearch, clock,
rand); cc45 generates smaller code for constant addresses and byte joins;
ca45, ln45 and cp45 fixes. xemu runtime tests 220 → 295, GCC torture tests
537 → 552 in each convention. Details: `doc/bin/*.md`, `doc/architecture/`.

### cp45

- A function-like macro call whose arguments go on over the next lines is
  expanded whole: the lines are joined first (a blank line out for each,
  line numbers kept). It used to expand with the arguments of the first
  line only, or not at all.

### `__far` functions

- `__far` on a function keeps its code in far memory: cc45 emits it in the
  text sub-segment `far`, and ln45 packs each file's far code into automatic
  mapped overlays (`far1`, `far2`, …; 8 KB windows, 16 KB when a file needs
  more) reached through the overlay stubs. The packing follows the call
  graph: files whose far code calls each other share an overlay when they
  fit. No pragma or option is needed;
  the specifier can come anywhere among the others, and only the definition
  needs it. Far functions are not inlined; a far `__interrupt` handler is a
  link error, and so is any overlay function (far or `#pragma cc45 overlay`)
  an interrupt handler reaches through its calls, directly or through
  function pointers (the overlay runtime is not reentrant; ln45 names the
  chain of calls). New example `examples/c/far_functions` (`far functions`
  on the examples disk). xemu tests in both conventions, with and without function
  sections (`src/test-resources/far/`).
- `setjmp`/`longjmp` work across code overlay calls: `jmp_buf` grows to 8
  bytes; `setjmp` saves the overlay return stack's depth and the overlay in
  the region, and `longjmp` drops the overlay calls it leaves and brings
  that overlay back (hooks `__ovl_jsave`/`__ovl_jrestore`: `ovl.s45`, empty
  weak ones in crt0). Before, each `longjmp` out of overlay calls left
  entries on the 32-deep overlay return stack, and a `longjmp` back into
  overlay code could run in the wrong overlay.
- `far_malloc` leaves the code overlays' store alone: ln45 defines where
  the overlay file lies in far memory (`__ovl_store_bank`/`_first`/`_last`)
  and the allocator never hands out that part of its bank (bank 5 by
  default; it used to overwrite the overlays once it reached bank 5).
- ln45: a code overlay is now a property of each text chunk, not of a whole
  object, so one object can have resident code and code in overlays.
- **ca45 fixes** (found with `__far`): a reference into a later text
  sub-segment (`far`, `init`) held the target's address in its own segment
  instead of its place in the object's text; a `JSR`/`JMP` into another
  segment could become a relative `BSR`/`BRA`; line info in a later text
  sub-segment, or before a function's static storage, was placed at wrong
  offsets; two `proc`s at the same address in different segments lost one
  function attribute record.

### Code overlays

- A program can be larger than bank 0: a file with `#pragma cc45 overlay(name)`
  (cc45 `-foverlay=name`, ca45 `.overlay name`) has its code in that overlay.
  ln45 links every overlay to run at one region below the stack's share (the
  heap ends there), writes their code to `<program>.ovl` (loaded from the
  program's drive as `<PROGRAM>.OVL` into bank 5 at start: `--overlay-store`,
  `--overlay-name`, `--overlay-out`), and sends every reference from outside
  an overlay through a resident stub: `__ovl_call` (`stdlib_asm/ovl.s45`)
  copies the overlay in by DMA and swaps the return address, so both calling
  conventions, thunks, function pointers and calls between overlays work.
  `<overlay.h>`: `__ovl_current`, `__ovl_region`. New example
  `examples/c/overlays` (on the examples disk as `overlays`); xemu tests in
  both conventions and link errors (an interrupt handler in an overlay, an
  overlay too large).
- New example `examples/c/mapped_overlays` (`map overlays` on the examples
  disk) checks that mapped overlays run in place. The CPU sees each
  overlay's code in the window, and the overlay reports what MAP maps there.
  DMA reads and writes the same bytes in bank 5, a store through the window
  is visible there and the other way round, and an overlay calling another
  gets the window back. With copied overlays only 2 of the 6 checks pass.
- The examples disk's menu has two pages of 13 examples (space turns the
  page): 23 examples no longer fit on one screen.
- Mapped overlays (ln45 `--overlay-map`): each overlay runs where it is
  kept, through a window of `$4000`–`$7FFF` that `MAP` points at it (only
  the map's lower half changes: the KERNAL stays mapped at `$E000`); no
  copying. The program ends below the window, the heap starts above it.
- crt0 calls `__ovl_init` (weak, empty without overlays) after
  `_init_features`, `__ovl_rom_leave` after ROM calls (`__bp_prog`) and
  `__ovl_exit` in `__exit`.
- The linker map (`-M`) shows where the overlays run and where each is
  kept (bank and addresses). It lists overlay objects at their run
  addresses and tags each stub with its overlay. New sections, Overlay
  Symbols and Overlay Lines, list each overlay's symbols and source lines
  separately; each symbol shows its run address, where it is kept and
  its stub.
- The overlay file ends with a description of its overlays and symbols:
  nm45 lists the symbols at their run addresses with their overlay (`-h`
  the overlays), objdump45 shows a section per overlay (`-f -h -t -s -d`,
  disassembly with labels).
- **ca45 fix**: a value loaded with `lda #>sym` and read back as an
  immediate (`cpx #>sym`, from the known zero-page value) kept the wrong
  byte for the linker's carry, so the high byte could be off by one with
  some layouts (seen in `test_parse_fixes`).
- **ca45 fix**: `lda #sym` of an external symbol assembled as `#0` without
  a relocation; it is now relocated as `#<sym`.

### cc45

- **Fixes**: a `__naked` function returning a value assembled with a
  branch to an epilogue it does not have (`undefined local symbol
  '@__return'`); `static` after `__naked`, `__interrupt`, `__fastcall__`,
  `_Noreturn` or `__regparm` was dropped (the function was exported under
  its plain name: two files with the same static function did not link);
  these specifiers may now come in any order.
- **Code size**: loads through a constant address are absolute
  (`lda $D012`, was through a zero-page pointer); a value put together from
  bytes (`a | b << 8 | (long)c << 16`, byte swaps, `(x & 0xFF00) | lo`) is
  built byte by byte from where each byte lives; an operation on two
  constants, also a variable assigned a constant once, is folded. The
  library is 1.35 KB smaller (`clock` 464 → 218 bytes, conio's `scr_addr`
  430 → 220, `__builtin_bswap16` 65 → 11). `test_bytejoin_xemu.c`.
- **Fix**: `volatile T *p` made the variable `p` volatile (kept in memory,
  its constant value hidden); now only what it points to is, and
  `T * volatile p` the variable (parameters too).
- **Fix**: the DMA job starts (`dma_copy_far` / `dma_fill_far`, crt0's BSS
  fill, ca45's `__dma_copy` / `__dma_fill` expansion) set the DMA registers
  with interrupts held off: an interrupt in between could leave the list
  address of its own, so a far copy failed depending on where code landed
  (`test_far_string_xemu.c` failed after unrelated size changes).
- **Speed** (benchmark `src/test/bench/run_bench.sh`, ZP convention: 1344 ms
  at v1.0.6 → 763 ms): leaf `char`/`int` locals in ZP; shifts for element
  strides 2/4/8; constant element stores; stack frames made by moving SP;
  `a[i + c]` as element `i` of a shifted base; the element address kept in
  `__zp_scratch` and reused by later loads and stores of the same array and
  index (across ZP stores, pointer accesses, compares, branches and into a
  block with a single predecessor).
- **Warnings**: a variable of a plain integer type (unsigned by cc45's
  default) warns when a negative constant is stored in it or compared with
  it, and on `x < 0` / `x >= 0`: `'r' is unsigned (plain int is unsigned in
  cc45): -1 becomes 65535; declare it 'signed' (or use -fsigned-default)`.
  Checked before constant folding, which used to remove such comparisons.
- **Fixes**: `_Alignas` anywhere among the declaration specifiers
  (`_Alignas(8) static int x;`); the comma operator in `for` clauses; the
  preprocessor substitutes each macro parameter once (an argument's text was
  scanned for later parameters' names: `F(dst, src, len)` with
  `src = g(len)` passed `g(<len's argument>)`); `<float.h>` constants exact;
  `_Complex int` division; operators on small-struct temporaries; a struct
  operand without an operator is an error; no false "unused" warning;
  `x op= y` on a struct calls its `operator op=` (a struct of 4 bytes or
  less was added as a 32-bit integer, carrying from one member into the
  next), and is an error without one; `sizeof x[i]` / `sizeof *p` in
  constant expressions (`int a[sizeof t / sizeof t[0]]` got 2 bytes, so
  writing it overran into the next object); a non-constant array size at
  file scope, `static` or in a later declarator of a declaration
  (`int a, b[n]`) is an error (it was a 2-byte object or 1 element).
  A struct member that is an array of pointers (`const char *d[3]`):
  `s->d[i]` loaded one byte and `s->d[i][k]` scaled `k` by 2.
- `__int(8)`, `__int(16)`, `__int(32)` and `__uint(...)` are the native
  `char`, `int` and `long` (`__int(32)` was an "Unknown struct" error); only
  wider ones include `<intwide.h>`.
- Bitfields over 16 bits in a `long`: a narrower value stored in one is
  widened first (a `short` -55 in a `signed long : 29` read back positive);
  a struct passed by value to an inlined function keeps a memory copy (its
  members were read through the address of a register temporary).
- Struct methods: a method called on a global object (`g.set(9)`) gets the
  object's address as `this` (it got its contents); a method with an
  `unsigned`/`signed` return type parses; a base struct's method is found
  through a derived struct (`struct D : B`).
- Nested functions: the enclosing function's variables keep their types (a
  `char *` was read 16 bits wide, an array was treated as a pointer); a
  nested function's return type can be `unsigned char`, `unsigned long`.
- The preprocessor expands `F()` of a macro without parameters.
- Code size: 16-bit shifts by a constant and array index scaling shift the
  high byte in a scratch byte (`asl; rol s`) instead of `asl; pha; txa;
  rol; tax; pla` per bit; a byte index times 2 is `asl; bcc; inx`; a byte
  index times another constant (3, 5, 10, 13...) is shifts and adds instead
  of the hardware multiplier (24 bytes). The examples are 802 bytes smaller.
- Division by powers of two: 16-bit right shifts by a constant use a
  scratch byte (`lsr`/the 45GS02's `asr` on base page, `ror`) instead of
  pushes and pulls per bit, 9-15 bits move the high byte; a signed `x / 2^k`
  and `x % 2^k` add the bias 2^k - 1 to a negative x (from its sign) and
  shift or mask instead of calling the division routine; a `char` divided
  by a constant is reduced too (strength reduction runs again after the
  passes that make the promoted divisor a constant). The examples are
  1112 more bytes smaller.
- A block reached only by falling through from the conditional branch
  before it gets no label (a switch's next comparison): the switch value is
  not reloaded before every case. A `char` parameter of a statically
  allocated function gets one byte at the call (not the slot's unused high
  byte, from a stale X). ca45 drops an `ldx #imm` whose X is written again
  before it is read (cc45's zero extension of a byte used as a byte). The
  examples are 1060 more bytes smaller.
- An element of a global array of at most 256 bytes (1- or 2-byte elements,
  strides 1, 2, 4) is `lda name+off,y` / `sta name+off,y` with the scaled
  index in Y, instead of an address built in `__zp_scratch` and `(zp),y`.
  The examples are 4554 more bytes smaller (forth by 16%).
- `goto *table[i]` through a static label table of at most 256 bytes is
  `asl; tax; jmp (table,x)` (the 45GS02's indexed indirect jump) instead of
  the table entry patched into a self-modified `jmp`: about 16 bytes less
  per dispatch and much faster (forth 570 bytes smaller, calc_graph 207).
- A comparison used as a value is built from the flags without branches:
  `lda #0; rol` (and `eor #1`) for `<` / `>=`, `php; pla; lsr; and #1` for
  `==` / `!=`. `g += c` on a global (`count++`, `sp += 2`) is done in place:
  `inc g` / `inc g; bne; inc g+1`, or an add on the variable, not through
  temporaries. Loop-invariant code motion leaves constants and global
  addresses (`&g + c`) where they are used (hoisted they were variables live
  across the loop, kept in memory across its calls and copied to zero page
  for each use); pointer temporaries dereferenced across calls are kept in
  the function's base-page block. Loop-invariant code motion moves only
  instructions with a variable operand (`k * 7`): constants, global
  addresses (`&g + c`) and what is computed from them alone stay where they
  are used (they cost nothing there; hoisted they were variables live across
  the loop, kept in memory across its calls). CSE carries multiplies, element
  addresses and divisions into a block whose one predecessor is the block
  before it. A function's base-page block holds up to 16 bytes (the library
  is built with 8). The examples are 2263 more bytes smaller.
- ln45: calls after a computed-goto label (cc45 exports `f__lbl_x` for
  `&&x` in a table) are the function's: the static-allocation overlay gave
  a computed-goto interpreter and the functions it calls the same storage.
- Block scope: a variable declared in an inner block, a `for` header or a
  statement expression hides an outer one of the same name only there
  (after `{ int a = 7; }` the outer `a` was the inner one).
- Array designators take any integer constant expression (`[ENUM]`,
  `[(2)]`, `[1 + 1]`); an unsized array is as long as its highest
  designated element (`{ [2] = 5, [0] = 1 }` had 2 elements).
- Nested functions: a recursive one ran forever (its static link shared a
  frame slot with its parameter); a forward-declared one (`int h(int);`
  or `auto int h(int);`) is the nested function, not an external; no
  "unused variable `__static_link`" warning.
- Struct layout: `sizeof(type)`, `sizeof` in an array dimension, a
  variable's storage and the member offsets now come from one layout
  (`include/StructLayout.hpp`). An `__unpacked` struct aligns members to
  their natural alignment (a nested struct to its own, not its size) and is
  padded at the end (`{char a; long l; char c;}` is 12 bytes, was 9);
  `sizeof` of a bitfield struct was the sum of its member types (5 for 3
  bytes); `char buf[sizeof(struct S)]` got 2 bytes for any struct; a
  flexible array member took one element in a variable but not in `sizeof`.
  `struct __unpacked S v;` declares a variable (was a parse error).
- `#pragma encoding` (and `asm(".encoding ...")`) also sets the encoding
  of the unprefixed character constants that follow: `'A'` is `$41` under
  `ascii` and 1 under `screencode` (was always PETSCII).
- A struct member `const T *p` (pointer to const) was a const member:
  `s->p++` and `s->p = q` were errors. Only `T *const p` is.
- An undeclared name in a static initializer is an error (it was stored
  as 0). The preprocessor treated `"\\"` as ending in an escaped quote: the
  macros after such a string on the same line were not expanded.
- A commutative operation (`+ * & | ^`) with the constant first is
  simplified like one with it second: `0 ^ x` and `1 * x` were kept (`1 * x`
  called the multiply routine), `4 * x` is a shift like `x * 4`. A
  constant of another width (`x ^ 0` on a `char` or `long`: the 0 is
  converted first) is seen as a constant; all ones in `&`/`|` is recognized
  also when written `-1`; the simplification runs again after type
  narrowing (`x & x` on a `char`).
- A local or parameter assigned a constant exactly once, in the entry block
  before anything reads it, is that constant to the IR passes (`one = 1;
  one * x` is `x`, `n = 4; ... n * i` a shift). Not for variables whose
  address is taken, volatile ones, ones a nested function reaches, register
  variables, or in functions with inline assembly (`test_constprop`).
- scanf with floats is linked like printf's: `_scanf_float` is referenced
  when `scanf`/`fscanf`/`sscanf` gets a `float *`, or a unit with float code
  calls `vscanf`/`vfscanf`/`vsscanf`. `clock`, `rand` and `srand` are no
  longer treated as assembly ZP routines (they are C now).

### Standard library

- **The scanf engine in assembly** (`stdlib_asm/scanf_core.s45`): 4.8 KB →
  1.7 KB; a program using `sscanf("%d")` 9972 → 6794 bytes. Its callbacks
  (`__scan_getc`, `__scan_ungetc`, `__scan_float`) are `__fastcall__`, so no
  bridge thunks in the stack library. New `test_scanf_xemu.c`: integers and
  their prefixes, sizes (`hh`…`ll`, `%n`), widths, sets, suppression, the
  counts returned, floats (the same results as the C engine gave).
- **More of the library in assembly**: `clock` (222 → 32 bytes), `rand` /
  `srand` (336 → 114; the LCG's multiply on the hardware multiplier),
  `strtoul` / `strtol` (1733 → 677), `strtok` / `strtok_r` (584 → 136),
  `qsort` / `bsearch` (2.2 KB → 1.2 KB, about 16% faster; the comparator is
  called through a small C function compiled in each calling convention).
  All `__fastcall__` in their headers. `test_qsort_xemu.c` now tests
  `bsearch`, `test_stdlib2_xemu.c` the reference `rand` sequence and
  `strtok_r`.
- **conio in assembly** (`stdlib_asm/conio.s45`; `cprintf`/`cprintfxy` stay
  in C as `conio_printf.c`): a row's screen and colour RAM addresses are
  32-bit pointers (row × stride by the hardware multiplier) and characters
  go out with flat stores (`sta [$08],z`) instead of a long multiply and a
  DMA job per character. 4000 characters with scrolling: 16 frames → 1; a
  program using `cputs` 8374 → 1848 bytes. Clearing and scrolling are DMA
  jobs. `test_conio_xemu.c` also checks a 40-column stride and an 80x50
  screen in bank 4.

- Library functions without tests got runtime tests (`test_stdlib2`,
  `test_math2`, `test_time2`, `test_cbmio`, `test_stdio3`), which found:
  - `strtol`/`strtoul`: upper-case hex digits in a C string (`"0x1F"`: cc45
    writes `F` as `$66`) and `0X` were not accepted; no `ERANGE` on
    overflow; `strtoul` ignored a `-`.
  - `<ctype.h>`: `'A'`–`'Z'` as cc45 writes them (`$61`–`$7A`) were not
    upper-case letters (`isupper('A')` was 0); `tolower` maps them too.
  - `atof`/`strtof`: fractions were summed from 0.1, 0.01, … (`"-0.25"` was
    not -0.25); now digits form an exact integer scaled by exact powers of
    ten; `endptr` is the start when there are no digits.
  - `srand` did nothing: after it, `rand` is C's reference generator (a
    seed repeats its sequence); before it, the hardware RNG as before.
    `RAND_MAX` is defined.
  - `atexit` handlers never ran: `exit()` and a return from `main` call
    them (up to 32, in reverse order). A failed `assert`/`assert_msg` calls
    `abort()` (exit status `$FFFE`) instead of `BRK`.
  - `div_t`/`ldiv_t`/`div`/`ldiv` are declared in `<stdlib.h>`.
  - `ldexpf`/`frexpf` set the exponent byte (exact, `ERANGE` out of range);
    `log2f` is exact for powers of two.
  - `clock()` returned BCD minutes:hours: the C65 KERNAL's `RDTIM` reads the
    CIA time-of-day clock, it has no jiffy clock. `clock` counts video
    frames (the KERNAL's counter at `$110C`), `clock_t` is `unsigned long`
    and `CLOCKS_PER_SEC` the frame rate (50 PAL / 60 NTSC). `time()` is
    the RTC in seconds since 2000 (was the jiffy value); `gmtime`/
    `localtime` convert their argument (they returned the RTC); `mktime`
    normalizes out-of-range fields and dates before 2000; `time_t` is
    `signed long`.
  - `cbm_seek`/`cbm_tell` were stubs and `cbm_eof` read the last status:
    files track their position, seek forward by reading and back by
    reopening. `cbm_readdir` parsed the directory listing as raw 32-byte
    entries (nothing matched): it reads the listing's lines. `CBM_T_USR`/
    `REL`/`CBM`/`DIR` are the directory codes (`$83`–`$86`). REL functions
    on a never-opened handle used fd 0 before the first `cbm_rel_open`.
    `cbm_k_chrin`/`cbm_k_chrout` are declared.
  - `fscanf`/`vfscanf` were stubs and `sscanf` minimal: one scanf engine
    (`scanf_core.c`) for `sscanf`/`vsscanf`/`fscanf`/`vfscanf` and new
    `scanf`/`vscanf`: widths, `*`, `%i %n %p %[set]`, `hh h l ll`
    modifiers, `EOF` before the first conversion; float conversions in
    `scanf_float.c`, linked only when needed.
  - `setvbuf` was a stub, `tmpfile` returned NULL and `tmpnam` an empty
    name: `setvbuf`/`setbuf` set the buffering, `tmpfile` is a memory
    stream (never on disk), `tmpnam` gives `TMPnnnn` names no file has.
  - Far pointers and DMA (`test_far2`): the allocation policies only set
    a variable; they now choose `far_malloc_current`'s bank (fixed, first
    fit 4→5, round robin), whose default bank is 4 (was the unusable 0).
    `bank_reset` no longer uses `assert` (which linked printf).
  - The far-pointer versions of `memcpy`/`memset`/`strlen`/`strcpy`/
    `strcmp`/`strcat`/`memcmp` (`memcpy__fpvst` …, `stdlib_overloads.c`)
    were declared nowhere (the comment's "compiler selects the variant" is
    not so): `<far_string.h>` declares them. Far destinations return the
    far pointer (was a `far_ptr_t` returned as `char *`), strings are no
    longer cut at 256 characters, 256-512-byte buffers are gone, and the
    typed far array helpers take any index (`test_far_string`).
  - **`<input.h>`** (new, `test_input`): one way to read the keyboard and
    joysticks. `input_key` reads the keyboard's hardware queue (`$D610`,
    where typed keys wait) and gives letters as cc45 writes them, PETSCII
    cursor/RETURN/DEL codes, RUN/STOP 3 and F1-F14 `$F1`-`$FE`;
    `input_pressed`/`input_modifiers` read held keys; `input_joy` reads
    either port with 3-button sticks (C64GS style) or Sega pads (B, C) on
    the paddle lines. conio's `kbhit`/`getch` and the invaders, musicgen,
    sample_player and keyboard_viewer examples use it. The test presses
    keys through the virtual key registers (`$D615`), the path of real
    typing (the earlier tests wrote the KERNAL's buffer, which typed keys
    never reach).
  - **Audio** (`test_audio`): `<audio_sid.h>`, `<audio_digi.h>` and
    `<audio_midi.h>` were a software synthesizer model written for a 32-bit
    `int` that never touched the sound hardware (no program made a sound
    with them). New APIs drive it: `audio_sid` the four SIDs as 12 voices
    (notes, instruments, envelopes, filter, volume, left/right mirroring,
    a shadow of the write-only registers), `audio_digi` the four audio DMA
    channels (8/16/4-bit samples, rates in Hz, looping, volume and
    panning), `audio_midi` a MIDI byte parser and a synth on SID voices
    (allocation, sustain, pitch bend, program change). The `invaders` and
    `musicgen` examples use `audio_sid` (musicgen's generated note table
    is gone).
  - `<conio.h>` (`test_conio`) wrote to the C64-mode screen at `$0400`
    with PETSCII codes as screen codes, put the background colour into
    colour RAM's attribute bits, and `getch`/`kbhit`/`cursoron`/`cursoroff`
    were stubs. It now follows the VIC-IV's screen (80x25 in MEGA65 mode),
    converts to screen codes, wraps and scrolls, writes colour RAM by DMA,
    sets `$D021` for the background, reads keys through the KERNAL (`kbhit`
    also sees the hardware queue at `$D610`, where typed keys wait),
    shows the cursor in `getch`, and has `revers`.
- `rtc_read` (and `localtime`, `gmtime`) read the RTC through a 16-bit
  pointer, i.e. `$7110` (zeros, month -1): the registers at `$FFD7110` are
  copied by DMA; the weekday is computed from the date.
- **`dma_copy_far` / `dma_fill_far`** (`<dma.h>`, `lib/stdlib/dma_far.c`):
  DMA at 28-bit linear addresses (enhanced F018B jobs): chip RAM above
  64 KB, all of colour RAM at `$FF80000`.
- **Far pointers** (`far_ptr.h`, `far_ops.h`) and **`dma_controller.h`**
  reimplemented on them: they wrote the bank number to the CPU port `$01`
  (or used `$DE00` as DMA registers) and accessed bank 0. The far allocator
  uses banks 4–5 only (the program, BASIC and the ROM are in 0–3).
- `__dma_fill` works (the documented "fills with 0" issue was stale).
- `key_pressed`, `atoi` and `isblank` fixed: a conversion of the assembly
  library had added 13 to some constants (`key_pressed` scanned the wrong
  column/row: no key was ever seen; `atoi` did not skip tabs and newlines;
  `isblank('\t')` was 0).
- `key_pressed` reads the MEGA65's keyboard matrix registers (`$D614` row
  select, `$D613` row) instead of scanning through CIA 1: the CIA scan used
  the code's row and column the wrong way round (Z and X were never seen) and
  shares its lines with the joysticks and the KERNAL's interrupt scan.

### ca45

- **Fix**: with `-ffunction-sections` (`.function_sections`), an operand
  holding both a `-` and a hex number (`sbc #$41 - 10`) hung the assembler
  (the scan for label differences stopped at the `$`).
- Tail deduplication numbered its shared-tail labels from 0 in every
  optimizer round: a later round's `__tail_opt_dedup_0` took the name of an
  earlier one, and the jumps made for the earlier tail went to the new one
  (a function's epilogue jumped into another function's code). The names
  are unique per file; the jump to a tail in another proc is a relocated
  `JMP` (a relative branch between procs breaks when ln45 drops unused
  sections of a sectioned object); labels the optimizer inserts get their
  segment (a reference to them was not relocated). SeqExtract leaves the
  routines of an earlier round alone. `-l` with a non-numeric level is an
  error message, not an abort.
- **SeqExtract** (repeated instruction runs → `BSR` routines) rewritten and
  on by default (#89): it called routines it never labelled, inserted
  statements while holding indices, let runs span labels and appended the
  routines outside any proc. `-PNoSeqExtract` / cc45 `-fno-seq-extract`
  turn it off; `--experimental` gates nothing now.
- `.var` reassignments hold by position in the generated code (each use got
  the last value); `$00xx` is an absolute address; `#<(sym+n)` /
  `#>(sym+n)` are relocated.
- SeqExtract could move the instruction a `bne *+5` lands on (cc45's
  16-bit decrement skips one instruction) into a routine: the branch then
  skipped the whole `BSR`. A run no longer contains a `*±N` target except
  as its first instruction.
- `-ffunction-sections`: a branch the optimizer inserted (the `BSR` to a
  SeqExtract routine) had no target the section builder could evaluate, so
  every proc with an extracted run was merged into the object's residual
  and never dropped. The library's unused functions are dropped again
  (a program calling one conio function: 4179 → 924 bytes; the CBM I/O
  test's code: 43 KB → 9.7 KB).

### disk45

- A directory longer than one sector continued on a data track (the
  allocator for file data skips the directory track): the DOS follows the
  chain on the directory track only, so files after the 8th could not be
  found (`DLOAD` gave FILE NOT FOUND). New directory sectors are taken from
  the directory track (D81 40, D64 18).
- `repair`, `diff`, `list --petscii`, `basic`, `add` placement options,
  interactive `shell`, `edit` (#160–#167); BAM system sectors per format.

### Examples

- **mandelbrot**: points in the main cardioid and the period-2 bulb are
  recognised without iterating (the kernel is 2-3 times faster over the
  whole set, exactly the same counts), and a cell whose border is mixed is
  checked again as four quadrants. The opening view renders in 343 frames
  (was 604), the same picture.

- invaders: a title screen (the name in block letters in cycling colours,
  the score table typed out with the aliens marching in place and the UFO
  sprite, the high score, the controls); after about 5 seconds without
  input the attract mode plays for about 20 seconds, then the title comes
  back. The sprite images moved to bank 4 (16-bit pointers reach all chip
  RAM), which keeps room for the heap `fopen` needs at `-O2`.
- New `overlays`, `mapped_overlays` and `far_functions` (code overlays,
  copied and mapped, and `__far` functions; on the examples disk).
- Every example Makefile passes `-O2` explicitly: a personal `cc45.conf`
  no longer changes how an example is built.
- New `far_scroller` (a map in bank 4 scrolled with DMA, parallax).
- New `invaders`: a Space Invaders game (object extensions, a DMA-copied
  character set, 16-colour sprites, SID sound, joystick/keyboard); the
  high score is saved to and loaded from `INVADERS.HI` on the disk.
- New `mandelbrot`: a Mandelbrot viewer (FCM 320x192 bitmap at 8 bits a
  pixel, palette cycling, an assembly kernel on the Q register and the
  hardware multiplier, zoom to 2^20).
- New `forth`: a tiny Forth (a programmable calculator) whose inner
  interpreter dispatches with computed goto; `make check` runs a test script.
- New `musicgen`: a random music generator in seven styles (Markov chord
  tables with fixed cadences, AABA or 12-bar blues form, motif-based
  melodies on chord tones, voice-led chords, walking/boogie/Alberti bass,
  drums with swing), 14 SID instruments, tempo and style keys.
- New `calc_graph`: a scientific calculator that plots y = f(x); a
  shunting-yard compiler and a computed-goto bytecode evaluator, a raster
  interrupt hooked through the KERNAL's `$0314` (safe while the float
  routines map the BASIC ROM in), GCC extensions throughout.
- New `rtc_clock`: the real-time clock in big digits with the date, a
  seconds bar and a stopwatch; reads the RTC registers at `$FFD7110` with
  `dma_copy_far`.
- All examples read the keyboard and joysticks through `<input.h>`
  (rtc_clock, mandelbrot, rogue and calc_graph read `$D610` directly).
- New `sample_player`: a drum machine on the audio DMA (`<audio_digi.h>`);
  the kick, snare, hi-hat and a looped tone are synthesized at start, a
  16-step pattern plays them, panned across the four channels.
- New `keyboard_viewer`: the keyboard on screen, held keys lit (several at
  once, `key_pressed`), and conio's `kbhit`/`getch` codes: the interactive
  keyboard test for a windowed xemu or a MEGA65.
- New `rogue`: a mini rogue-like (random rooms and corridors per level,
  lit rooms and map memory, monsters by depth, combat, items, experience,
  the amulet on depth 8).
- New `disk`: every example on one D81 (`make -C examples/disk`, disk45)
  with a basic45 menu saved as `AUTOBOOT.C65` that `DLOAD`s them.
- `text_scroller`: 80 columns, screen-code message, a bouncing ball sprite
  passing in front of and behind the text; `game_of_life` (80x25 screen,
  signed neighbour offsets), `bitfield_registers` (`$D031`/`$D054` layouts
  per the MEGA65 Book), `vic4_colors` and `memset_screen` fixed;
  `make -C examples` builds all of them.

### Tests

- xemu runtime tests 220 → 295 (stdio, element offsets, aligned objects,
  SeqExtract, far DMA, far pointers, parser fixes, library regressions,
  scanf, code overlays and `__far` functions in both conventions);
  signedness warnings; all examples in `test_examples.sh`. GCC torture
  tests: 552 in each convention.

## [v1.0.6] - 2026-10-14

A large release: the calling conventions, the code generator and the
standard library were reworked, the documentation was validated against the
source, and runtime tests moved to xemu (220 programs, both conventions;
GCC torture tests 537 in each convention). Details: `doc/bin/*.md`,
`doc/architecture/`.

### cc45

- **Calling conventions**: the ZP convention (`$10`–`$2F` parameter block)
  with static allocation (SAC) is the default; the stack convention is
  `-fno-zpcall`. Structs, unions, floats and `long long` are returned through
  a caller-supplied pointer. `__regparm`, `__fastcall__`, variadic functions
  with static allocation, `__interrupt` handlers on their own base page.
- **Relocated base page**: programs run on a private base page placed by
  ln45 after BSS; ROM calls switch to page 0 and back. 16-bit CPU stack by
  default (`-fno-stack16`, `-fstack-top`, `-fstack-size`).
- **Startup**: one-step `cc45 file.c -o file.prg`; `main(argc, argv)` from
  the BASIC line; BSS filled at startup (`-fbss-fill`); `__basic_call` runs a
  C function from BASIC `SYS`.
- **Language**: GCC vector extension, nested functions, statement
  expressions, computed goto, case ranges, `continue <value>` in a switch,
  `_Alignas`/`aligned`, variable-length arrays, `_Complex`, `int64_t` and
  `__int128` as operator-overloaded structs, `p"…"`/`s"…"`/`a"…"` string
  encodings, file-scope `asm("…")`, `-fsigned-default`, `-funsigned-char`,
  `-fimplicit-function-declaration`, `__has_include`/`__has_builtin`,
  uninitialized static locals in BSS.
- **Optimization**: nine IR passes at `-O1`+ (`-f<name>`/`-fno-<name>`,
  `#pragma cc45 optimize`), automatic inlining at `-O2`, loop interchange and
  unrolling at `-O4`; `-Os` (multiplies as library calls); base-page blocks
  for the busiest variables of functions that make calls; post-increment
  sinking, in-place read-modify-write, division and remainder as library
  calls, signed compares by subtraction, sign tests, smaller stack-convention
  calls (pushed constants, no result save around the pops, arguments pushed
  directly by frameless callers, parameter thunks through `__sac_args`).
- **Per-function sections** (`-ffunction-sections`): ln45 drops what a
  program does not reach.
- Many code generation fixes (sign extension, bitfields, floats, struct
  copies, frames, inlining); see the git history.

### Standard library

- printf family in assembly (`__vformat`, `pf_format`), `%f %e %g` over the
  whole float range from the BASIC 65 ROM; float math through the ROM with
  `errno` on domain/range errors; double math functions.
- File I/O on disk drives (`fopen` r/w/a and `+` modes, `fseek`/`ftell`,
  REL files), heap rewrite (`malloc`/`calloc`/`realloc`, `__stack_size`),
  `setjmp`, time, `snprintf`/`vsnprintf`, `strdup`, `strlcpy`, ...
- One set of C sources for both conventions; hand-written assembly with
  sections. Library code: `c45.lib` 117,738 bytes, `c45_stack.lib` 126,478
  (the stack convention's parameter entries and calls made smaller).

### ca45 / ln45 / ar45 / nm45 / objdump45

- ca45: expressions, directives, simulated instructions and string escapes
  fixed; section table for per-function linking; unknown directives warn;
  `(sym,x)` / `(sym)` with a symbol use the base-page form unless the
  instruction has the absolute one.
- ln45: SAC overlay (functions never active together share storage),
  base-page block placement, calling-convention bridge thunks in both
  directions, unreachable sections dropped (`--gc-inputs`), `-basic -t ADDR`,
  heap warnings.
- The `.o45` format gained section tables and function attribute records.

### disk45

- 25 formats: D64, D71, D81, D65, D80/D82 (8050/8250 layout), D9090/D9060
  (VICE's layout, now read/write), X64, G64/G71 writing, NIB/NBZ, Zipcode,
  T64, TAP, ARK, ARC/SDA, LNX, P00, CVT; images inside `.zip` and `.gz`.
- CMD D1M/D2M/D4M/DNP in the real layout: `disk.d2m:N` opens any partition
  (native, or emulated 1541/1571/1581), `create --partitions`, native `DIR`
  subdirectories.
- Subdirectories: `DIR/NAME` paths in add/extract/rm/mv/lock, `mkdir`/`rmdir`,
  and the FUSE mount reads and writes them.
- REL files on every sector format (super side sectors on D81/D65, D82, D90,
  CMD); GEOS files (VLIR and sequential) as Convert (CVT) files; MEGA65 SD
  card images (`disk45 sd`); SQLite catalog of images in zips and on cards.

### basic45

- Programs run on BASIC 65: label-based source, long variable names, block
  IF / proc, string encodings, `--link` C functions, `--decompile`,
  `--disk`, `--emulator`, MEGA65 escape codes checked against the ROM.

### cvt_asm

- The ca45 reader reads the source as written (lossless ca45 → ca45).
- One shared reader for ca65, ACME, KickAssembler, Merlin 64, Oscar and x65:
  every flat test source converts to each dialect and back to the same
  bytes, and programs in each dialect's own syntax assemble as ca45.
- Strings and character constants keep their bytes in every direction.

### Tooling and tests

- Runtime tests on xemu (`test_xemu.sh`, both conventions); mmemu is no
  longer used for testing. GCC torture tests in both conventions with
  documented known failures. Installed toolchains find their headers and
  libraries; Alpine and Ubuntu Docker images. `make test` builds its
  `.o45` unit-test binary itself (it failed after `make clean`).

---

## Optimization System Refactor (2026-08-19, released in v1.0.5)

### Standards-Compliant Optimization Flags

#### Breaking Change: New -f Flag Format
- **Changed:** Individual optimization flags now use `-f` prefix with kebab-case naming
  - Old format (no longer supported):
    - `-OConstantFolding` / `-OLoopUnrolling` / `-PNoDeadStoreElim`
  - New format (standards-compliant):
    - `-fconstant-folding` / `-floop-unrolling` / `-fno-dead-store-elimination`
- **Rationale:** Matches gcc/clang conventions for feature control flags
- **Compliance:** Follows C compiler tradition (-finline-functions, -fno-strict-aliasing, etc)

#### Implementation Details
- **CLI Parsing:** OptimizationController::parseOption() completely rewritten
  - `-O<level>`: Optimization levels (-O0 through -O9) — unchanged
  - `-f<name>`: Enable individual optimization (kebab-case)
  - `-fno-<name>`: Disable individual optimization (kebab-case)
- **Pragma System:** Updated to use kebab-case notation
  - `#pragma cc45 optimize(loop-unrolling)` — enable
  - `#pragma cc45 optimize(no-branch-folding)` — disable
- **Configuration Files:** Updated ~/.config/m65/cc45.conf examples

#### All 24 Optimizations Refactored
- Levels 1-9: All optimization names converted to kebab-case
- Examples: `constant-folding`, `tail-call-optimization`, `loop-invariant-code-motion`
- Flag naming verified: kebab-to-camel conversion working correctly

#### Documentation Improvements
- **doc/architecture/optimizations.md:** Complete rewrite
  - All command-line examples updated to -f format
  - Reference table showing all 24 optimizations with new flags
  - Configuration file section with new examples
  - Troubleshooting section updated
- **CLAUDE.md:** Updated all configuration examples

#### Migration Guide
Projects using old flag format must update:
- `-O2 -OConstantFolding` → `-O2 -fconstant-folding`
- `-O0 -PNoBranchFolding` → `-O0 -fno-branch-folding`
- Config: `-PNoSeqExtract` → `-fno-seq-extract`

---

## [v1.0.5] - 2026-07-19

Bug fixes and verification release. All mmemu tests compile successfully.

### Bug Fixes

- **Fixed Variable Offset Corruption Bug** (Commit 05aeb1e)
  - Root cause: ConstantFolder was aggressively replacing variables with their initialization constants
  - Impact: Variables accessed after function calls now correctly load from frame instead of using immediates
  - Test coverage: All 6 mmemu tests now compile correctly

- **Verified Frame Pointer Infrastructure** (Commit ef57870)
  - TSY/TSX/INX frame pointer calculation verified correct
  - Handles all SPL values (0x00 → 0xFF) with proper 16-bit carry propagation
  - No fix needed — frame pointer working as designed

- **Related Issues Already Fixed**
  - Issue #192: BFINS missing result load-back (Commit b3807da)
  - Issue #193: ZP slot collision workaround (Commit 77390b6)

### Verification Results

- ✅ All 6 mmemu tests compile and link successfully
- ✅ Stdlib libraries built: c45.lib (102 members), c45_zp.lib (96 members)
- ✅ 150+ regression tests passing
- ✅ No breakage from bug fixes

### Documentation

- Comprehensive bug fix documentation in CLAUDE.md
- v1.1 optimization roadmap with expected 5-15% code size reduction
- Complete verification results documented

---

## basic45 Preprocessor & Advanced Features (2026-08-13, released in v1.0.5)

### basic45 Preprocessor and Advanced Features

#### Preprocessor Support (#include, #define, #ifdef)
- **New:** `BasicPreprocessor` class implements C-like preprocessing
  - `#include "filename"` — File inclusion with recursive support
  - `#define NAME VALUE` — Compile-time constant definitions
  - `#ifdef SYMBOL` / `#ifndef SYMBOL` / `#else` / `#endif` — Conditional compilation
  - Circular include detection and error reporting
- **New:** `-I <path>` flag to add include search directories
- **Features:**
  - Macro expansion with word-boundary checking
  - Nested conditional compilation support
  - Max include depth limit (100) to prevent runaway includes

#### Documentation Generation
- **New:** `BasicDocGenerator` class extracts program structure
- **New:** `--docs <file>` flag generates markdown documentation
- **Output:** Section numbering, label names, line numbers
- **Format:** Markdown for easy integration with project docs

#### Line Number Customization
- **New:** `--increment <n>` flag for custom line number increments
- **Examples:** `--increment 1` (dense), `--increment 100` (sparse)
- **Default:** 10 (preserves backward compatibility)

#### Test Coverage
- 11 new tests for preprocessor features (100% pass rate)
- Tests cover: #define, #ifdef, #ifndef, #else, includes, increments, docs
- All existing 11 label tests still passing

#### Example Programs
- **stdlib_basic.bas** — Standard library with constant definitions
- **preproc_demo.bas** — Demonstrates #include and #ifdef usage

---

## basic45 Label Support (2026-08-13, released in v1.0.5)

### basic45 Enhancements

#### Label Support (--labels flag)
- **New:** `--labels` command-line flag enables symbolic label mode (replaces explicit line numbers)
- **New:** `--label-table <file>` flag outputs label→line number mapping table (tab-separated format)
- **Features:**
  - Labels defined with `identifier:` syntax at start of line
  - `#` comments at line start are silently stripped (not emitted as REM statements)
  - Empty lines are skipped (not included in output)
  - Auto-generated line numbers: 10, 20, 30, ... (10-increment)
  - GOTO/GOSUB statements automatically resolve label references to line numbers
  - Backward compatible: normal mode still requires explicit line numbers
- **Testing:** 11 comprehensive tests covering labels, comments, empty lines, GOTO/GOSUB resolution
- **Example:**
  ```basic
  # This is a comment
  start:
  print "hello"
  
  loop:
  x = x + 1
  if x < 5 then goto loop
  ```
  Compile with: `basic45 program.bas --labels -o program.prg`

---

## Phase 1 Simplification (2026-07-07, released in v1.0.5)

### Code Simplification and Complexity Reduction

Phase 1 of the simplification roadmap focused on eliminating redundant code and establishing reusable patterns. **221 lines of duplicate code removed**, establishing foundation for 15-25% total complexity reduction across 3 phases.

#### 1.1: Unified Type Size Calculation (a58380d)

- **New:** `TypeSystem.hpp` / `TypeSystem.cpp` — unified type size calculation across compiler phases
- **Changed:** `CodeGenerator`, `IRBuilder`, `ConstantFolder` now use shared `TypeSystem::getTypeSize()`
- **Result:** Eliminated ~150 lines of duplicate type-size logic. Single source of truth for all types (char, int, long, float, __int(N), struct/union, pointers)
- **Testing:** All 500+ unit tests passing; zero regressions

#### 1.2: Constant Folding Optimization Audit (07274e8)

- **Audited:** `ConstantFolder` (159 lines, AST-level) vs `IROptimizer` (1243 lines, IR-level)
- **Finding:** No redundancy — both work at different compilation phases and provide distinct value
  - ConstantFolder: Early AST-level folding reduces IR size before code generation
  - IROptimizer: Comprehensive IR-level optimizations (CSE, strength reduction, algebraic)
- **Decision:** No consolidation needed; both passes are essential and non-overlapping

#### 1.3: Disk Image Refactoring with BAMOperations Pattern (83c627f, a18313c, 2480746)

- **New:** `BAMOperations.hpp` / `BAMOperations.cpp` — abstract base class + implementations for disk format BAM operations
  - `D64BAMOperations`: Single-BAM sector (25-sector variant) disk format support
  - `D81BAMOperations`: Dual-BAM sector (40-sector variant) disk format support with multi-sector complexity
- **Changed:**
  - `D64Image`: Refactored to use D64BAMOperations (27 lines saved; 323 → 296)
  - `D81Image`: Refactored to use D81BAMOperations (44 lines saved; 341 → 297)
- **Pattern:** Reusable template for D71, D80, D65, and other disk formats (5,054+ lines total)
- **Testing:** All 500+ unit tests passing; zero regressions

### Phase 1 Summary

- **Time:** 48 hours (within 55-hour budget)
- **Lines Removed:** 221 lines
- **Files Changed:** 13 files (4 new, 9 modified)
- **Commits:** 6 commits (4 major + 2 documentation)
- **Test Status:** All 500+ unit tests passing; zero regressions ✅
- **Ready for Phase 2:** CodeGenerator/IRBuilder consolidation (1,500+ line savings)

---

## [v1.0.4] - 2026-06-30

- Update version to 1.0.4

---

## [v1.0.3] - 2026-06-30

Major feature release: OOP system, operator overloading, **full floating-point support**, `__int(N)`/`__uint(N)`, GTE compatibility from 65.8% to 96.4% (581 tests).

### Object-Oriented Programming System

- **Struct Methods**: Define methods inside struct bodies with implicit `this` pointer
  ```c
  struct Point { int x, y; int sum() { return this->x + this->y; } };
  ```
- **Single Inheritance**: `struct Dog : Animal { }` with parent member layout at offset 0
- **Virtual Dispatch**: `virtual` keyword, vtable as global data, `__vt` pointer auto-initialized
- **`final` Keyword**: Methods and structs — prevents override/inheritance, enables direct call
- **Devirtualization**: Single-implementation vtable slots optimized to direct calls at compile time
- **Auto-Inline Methods**: Methods ≤3 statements automatically inlined at call sites
- **Final Struct Propagation**: All methods on `final` structs devirtualized
- **Operator Overloading**: `operator+`, `operator*`, `operator==`, etc. for structs
  - Binary: `+ - * / % == != < > <= >= << >> & | ^`
  - Unary: `- ~ ! ++ --`
  - Compound assignment: `+= -= *= /= %= &= |= ^= <<= >>=`

### Floating-Point Support (CBM 40-bit via BASIC 65 ROM)

- **`float` / `double` / `long double` types**: All downgrade to CBM 40-bit (5 bytes). Supported in all type positions: variables, function parameters/returns, struct members, arrays, pointers, casts, sizeof, _Alignas, va_arg, typedef, function pointer parameter lists
- **Float literals**: Decimal (`3.14`, `1.5f`) and exponent notation (`1.5e-3`, `3.14e0`). Positive integer exponents (`1e2`) remain integer literals
- **Arithmetic**: `+ - * /` via ROM routines (`FADDT`, `FSUBT`, `FMULTT`, `FDIVT`), unary negation (`NEGOP`)
- **Comparisons**: `== != < <= > >=` via `FCMP` (returns -1/0/1) with unsigned equality mapping for correct 8-bit flag behavior
- **Casts**: `(float)int_val` (`GIVAYF`), `(int)float_val` (`AYINT`), implicit promotion in mixed expressions
- **Indirect access**: Pointer dereference (`*float_ptr`), struct member (`s.f`, `p->f`), array element (`arr[i]`) — all correctly handle 5-byte LOAD/STORE via `(ZP),Y` loops
- **Function calls**: 5-byte push/pop for float arguments (both simple inline and two-phase ZP temp paths)
- **Global initialization**: Compile-time IEEE-754 → CBM 40-bit conversion (`doubleToCBM40()`)
- **`printf %f` / `sprintf %f`**: Float-aware printf linked automatically via weak/strong symbol pattern. Compiler emits `.extern _printf_float` sentinel when F32 args are passed to variadic calls; linker pulls float-capable `printf`/`sprintf` only when needed (zero cost for integer-only programs)
- **`sscanf %f`**: Float parsing via `strtof()`
- **`strtof()` / `atof()`**: String-to-float conversion with sign, integer, fractional, and exponent parts
- **`#pragma cc45 weak`**: Mark next function as weak export (IR path). Used by integer-only printf to allow float printf override
- **Math library** (`<math.h>`): 27 float functions total
  - ROM-backed: `sinf`, `cosf`, `tanf`, `atanf`, `logf`, `expf`, `sqrtf`, `fabsf`
  - C-implemented: `powf`, `fmodf`, `ceilf`, `floorf`, `roundf`, `truncf`, `atan2f`, `log10f`, `log2f`, `ldexpf`, `frexpf`, `modff`, `copysignf`, `fmaxf`, `fminf`, `fdimf`, `__isnanf`, `__isinff`, `__fpclassifyf`
  - Constants: `M_PI`, `M_PI_2`, `M_PI_4`, `M_E`, `M_LOG2E`, `M_LOG10E`, `M_LN2`, `M_LN10`, `M_SQRT2`, `M_SQRT1_2`, `HUGE_VALF`, `INFINITY`
  - Double aliases: `sin(x)` → `sinf(x)`, `pow(x,y)` → `powf(x,y)`, etc. (all 19 functions)
- **`<float.h>`**: `FLT_RADIX`, `FLT_MANT_DIG`, `FLT_DIG`, `FLT_MIN_EXP`, `FLT_MAX_EXP`, `FLT_MIN_10_EXP`, `FLT_MAX_10_EXP`, `FLT_ROUNDS`, `FLT_MAX`, `FLT_MIN`, `FLT_EPSILON` (plus `DBL_*` and `LDBL_*` aliases)

### New Headers

- **`<complex.h>`**: Complex number types via operator-overloaded structs
  - `_Complex_int`: integer complex (`+`, `-`, `*`, `~` conjugate, `-` negation, `==`, `!=`)
  - `_Complex_float`: float complex (`+`, `-`, `*`, `/`, `~` conjugate, `-` negation, `==`, `!=`), `__builtin_conjf`
  - `_Complex`/`__complex__` keyword: `_Complex float`, `__complex__ double`, `float __complex__`, `_Complex long int`, `_Complex long double` all supported via `COMPLEX` token
  - Imaginary literals: `1.0fi`, `1.0i`, `2.2if` → `(struct _Complex_float){0.0, value}`
  - `__real__` / `__imag__`: parser-level unary operators (not macros). Support both `__real__ z` and `__real__(z)` forms, work as lvalues (`__real__ z = 1.0`) and rvalues (`float r = __real__ z`)
  - Unary operator overloading: `~`, `-`, `!`, `++`, `--` dispatch to struct `operator_*` methods
- **`<float.h>`**: CBM 40-bit float characteristics and limits

### Arbitrary-Width Integer Types (`__int(N)` / `__uint(N)`)

- **Architecture**: Library-based via operator-overloaded structs. Preprocessor maps `__int(N)` → `struct __intN` via token pasting. Operators call width-parameterized runtime with byte count. Zero compiler codegen changes.
- **`<intwide.h>`**: `struct __int64` (8 bytes) and `struct __int128` (16 bytes) with operators `+`, `-`, `*`, `==`, `!=`, `~`, unary `-`. Extensible to any width by adding a struct definition.
- **Runtime library** (`intwide.c`): `__intN_add`, `__intN_sub`, `__intN_mul`, `__intN_cmp_u`, `__intN_neg`, `__intN_not`, `__intN_and`, `__intN_or`, `__intN_xor`, `__intN_shl`, `__intN_shr_u` — single set of routines handles all widths. Also available as optimized 45GS02 assembly (`intwide_rt.s45`, 525 bytes).
- **`long long`**: Maps to `struct __int64` — true 64-bit via `<intwide.h>` operator-overloaded struct. Requires `#include <intwide.h>` for struct definition.
- **`__int128` / `__int128_t` / `__uint128_t`**: Preprocessor macros → `struct __int128`
- **`_Decimal32` / `_Decimal64` / `_Decimal128`**: Preprocessor macros → `float`. Decimal literal suffixes (`.DD`, `.DF`, `.DL`) consumed in lexer. Same struct+operator pattern extends to decimal types.
- **`int64_t` / `uint64_t` / `intptr_t` / `uintptr_t`**: Added to `<stdint.h>`
- **`sizeof(*this)` fix**: Correctly returns struct size in method bodies (was returning pointer size)
- **Operator name disambiguation**: Unary `operator-()` → `operator_neg` vs binary `operator-(o)` → `operator_sub`

### GTE Compatibility (316→560/581, 65.8%→96.4%)

Remaining 24 failures: 9 unfixable (sys/mman.h, stdout/FILE\*, \_\_builtin\_va\_arg\_pack, #define L, missing file), 8 nested function closure/label issues, 7 parser edge cases (statement expressions, macro re-expansion, funcptr-in-funcptr).

- **101 float/double/complex torture tests added** from GCC test suite (previously excluded)
- **ADDR_GLOBAL prefix fix**: global variable address-of (`&var`) had double `_` prefix, causing 33 assembler undefined symbol errors
- **Static function DCE fix**: functions used as function pointers but never called directly were incorrectly eliminated. DCE now scans all global operand references, not just CALL instructions
- **Function pointer extern fix**: functions used as values (`fp = exit`) now emit `.extern` for linker resolution
- **Wide literals**: `L'x'` and `L"str"` accepted (downgraded to 8-bit on this target)
- **Integer imaginary literals**: `200i`, `1i` for complex number initialization
- **Volatile function pointer arrays**: `int (* volatile fp[])(void)` — qualifiers between `(*` and name now skipped
- **`_Complex` type completeness**: `_Complex unsigned short`, `_Complex char`, `_Complex long int` all resolved correctly
- **Compound literal postfix**: `(int[]){1,2,3}[i]` — subscript/member access after compound literals
- **`__alignof__`/`__alignof`**: Added as ALIGNOF keyword aliases with expanded type list (typedef, unsigned, signed, float, union)
- **const double-pointer**: `const T **pp; *pp = val;` no longer falsely rejected as read-only
- **Built-in type aliases**: `__int128`, `__int128_t`, `__uint128_t`, `__int64_t`, `__uint64_t` as parser typedefs
- **Nested Functions**: Closure conversion with static chain — all `nestfunc-*` tests pass
- **32-bit Bitfields**: `long`-backed storage units, `bfext32`/`bfins32` simulated ops
- **`__builtin_*` Aliases**: 22 GCC builtins mapped to stdlib (`__builtin_printf` → `printf`, etc.)
- **`__builtin_offsetof`**: Parses `__builtin_offsetof(struct S, member)` with nested member/array support
- **`sizeof(void *)`**: `void`, `const`, `volatile` types recognized in sizeof expressions
- **Function Pointer Casts**: `(long (*)(int))expr` parsed correctly
- **Array Cast Syntax**: `(int [])` and `(int [N])` in compound literal casts
- **Comma Operator**: In parenthesized expressions AND statement-level (`i++, x--;`)
- **Elvis Operator**: `expr ?: default` (GCC ternary shorthand)
- **Computed Goto**: `&&label` (label address) and `goto *expr` (indirect jump)
- **`__label__`**: Local label declarations parsed and skipped
- **Implicit Int**: `static max;`, `unsigned d;`, `static inline f()` → implicit `int` type
- **Array Parameters**: `int a[]`, `int *a[N]`, `int a[][M]` in function params (decay to pointer)
- **Unnamed Function Pointer Params**: `int (*)(int, int)` in prototypes
- **Unnamed Bitfields**: `int : 6;` (padding) in structs
- **Type Order Flexibility**: `short unsigned int`, `long unsigned int` in params/typedefs/vars
- **Typedef Function Pointer Arrays**: `typedef void (*frob)(); frob f[] = {abort};`
- **String Literal Concatenation**: `"hello" " world"` → `"hello world"`
- **Float Literals**: `0.0`, `1.5f`, `1.5e-3` now produce CBM 40-bit float values (previously truncated to integer)
- **Enum Return Type**: `enum E foo(...)` at file scope
- **Struct Def + Variable**: `struct S { } arr[2];` with array dims and multi-var comma at global and local scope
- **Flexible Array Member**: Relaxed "must have at least one other member" check
- **Function Pointer Struct Members**: `void (*p)();` in struct bodies
- **K&R Function Support**: Stray `;` at top level, implicit int returns

### Preprocessor Enhancements

- **`__cc45__`**: Predefined compiler identification macro
- **`__builtin_va_list`**: Predefined as `void *`
- **GCC Keyword Synonyms**: `__volatile`, `__const`, `__inline`, `__restrict`, `__signed` as macros
- **`#if(` without space**: `#if(__SIZEOF_INT__ >= 4)` now parsed correctly
- **`__extension__`**: Skipped at top-level declaration context
- **`va_arg`**: `const`/`volatile` qualifiers before type, `struct`/`union`/`enum`/`typeof` types
- **`__attribute__` expansion**: 25+ GCC attributes silently accepted (`always_inline`, `unused`, `weak`, `pure`, `const`, `cold`, `hot`, `packed`, `noinline`, `deprecated`, `visibility`, `section`, `format`, `malloc`, `constructor`, `destructor`, etc.). `__attribute__` before `typedef` at top level now works.

### Assembler Enhancements

- **Encoding prefixes**: `s'A'` (screencode), `p'A'` (PETSCII), `'A'` (PETSCII default) for char literals in expressions (`lda #s'A'`). String directives: `.text s"HELLO"` (screencode), `.text p"HELLO"` (PETSCII), `.ascii` defaults to raw ASCII, `.screencode` defaults to screen codes. Prefix overrides directive default.
- **Char literal support**: `CHAR_LITERAL` token now handled in expression evaluator — `lda #'A'` works (was previously unsupported)
- **FCMP peephole**: `CMP #$FF; BEQ` → `BMI` and `CMP #$FF; BNE` → `BPL` when N/Z flags reflect A. Saves 2 bytes per float `<` / `>=` comparison.
- **I8 comparison optimization**: I8 comparisons use `loadOperandA` (A-only) instead of `loadOperand` (A:X with `ldx #0`). Saves 2 bytes per I8 comparison and avoids N/Z flag clobbering.

### Standard Library Additions

- **`vsprintf(buf, fmt, ap)`**: Formatted string output with `va_list`. Supports `%d %u %x %o %s %c %% %ld %lu %lx %lo`.

### Assembler Fixes

- **16-bit Branch Offsets**: All LBRA/LBCS/BSR use `PC+2+offset` per MEGA65 book (was `PC+3`)
- **`bfext32`/`bfins32`**: 32-bit bitfield extraction/insertion simulated ops
- **`.vtable_entry` Directive**: Metadata for future linker devirtualization
- **Extern Label Resolution**: Labels can override earlier `.extern` declarations
- **Global Dedup**: Extern declaration + definition → emit only the definition

### Compiler Flags

- **`-fset-bp=N`** / **`#pragma cc45 set_bp N`**: Set base page register in startup prologue

### Bug Fixes

- **neg.16 off-by-one**: Two's complement negation had `sec; adc #1` (adds ~val+2 instead of ~val+1). Fixed to `sec; adc #0`.
- **Struct return frame allocation**: Deterministic vreg allocation order — named locals first (alphabetical), then temporaries. Fixed vregOffset_ vs alloc_ mismatch.
- **Const-pointer increment**: `const char *p; p++` no longer falsely rejected as "read-only variable"
- **Legacy validator false positives**: Unknown struct, dot/arrow non-struct, compound literal struct, const assignment made non-fatal
- **Pointer dereference store bug**: `*p = val` overwrote the pointer variable instead of storing through it. The dereference handler in address-only mode returned the local-slot vreg directly; STORE handler treated it as a local-slot write. Fixed by emitting COPY to a fresh vreg. Affected both float and non-float pointer stores.
- **String label prefix mismatch**: `ADDR_GLOBAL` added `_` prefix to symbol names but `emitStrings()` emitted labels without it, causing `___str_0` undefined symbol errors in relocatable mode. Fixed by adding `_` prefix to string label definitions.
- **F32 arg push in two-phase call path**: Float args to variadic functions were pushed as 2 bytes (`push .ax`) instead of 5 bytes. Fixed both phases: ZP scratch slots now use variable sizes, and F32 args push via 5-byte `pha` loop.
- **Operator overloading with struct return types**: `isFunctionDeclaration()` didn't recognize `struct S operator+(struct S o)` — expected IDENTIFIER + `(` but got `operator` + `+`. Fixed lookahead to handle `operator` keyword followed by operator symbol(s). Also added operator dispatch in IRBuilder `BinaryOperation` visitor (was missing entirely — struct `a + b` was treated as regular arithmetic instead of calling `StructName__operator_add`).
- **sizeof(\*this)**: `getExprTypeInfo` for pointer dereference returned IR type size (2 bytes for PTR) instead of actual struct size. Fixed to use `getTypeSize(typeName)`.
- **ADDR_GLOBAL double prefix**: global variable address-of (`&var`) had double `_` prefix in ADDR_GLOBAL emission.
- **Static function DCE**: functions used as function pointers but never called directly were eliminated. DCE now scans all global operand references.
- **Preprocessor # stringification**: inner quotes not escaped per C99 §6.10.3.2.
- **Unary vs binary operator- disambiguation**: `operator-()` (unary negation) and `operator-(o)` (binary subtraction) both mangled to `operator_sub`. Fixed: unary maps to `operator_neg`.
- **const double-pointer false positive**: `const T **pp; *pp = val;` incorrectly rejected. Fixed: check `localPointedToType_` for multi-level pointers.

### Parser Refactoring

- **`parseTypeSpecifier()`**: Unified type parsing function replaces 14 duplicated inline type-matching blocks. Adding a new type keyword now requires editing only one function. Net -403 lines.
- **`isTypeStartToken()` / `isTypeStartAt()`**: Unified type detection for statement routing and lookahead.

### Hardware I/O Testing

- **MCP-based test runner** (`test_hw_mcp.sh`): documents MCP sequence for mega65 mode hardware tests (VIC-IV, SID, CIA, DMA, keyboard)
- Boot mega65 via breakpoint at KERNAL loop `$E1C6`, clear MAP via `set_map_state`, load + run tests
- VIC-IV test verified passing via MCP; SID/CIA/DMA/devices partially pass (timing-dependent registers, unimplemented devices)
- Filed mmemu#79 (load_image bank 0 default) and mmemu#80 (CLI step doesn't apply MAP changes)

---

## [v1.0.1] - 2026-06-01 — Release Notes

Bug fix release addressing assembler code generation crashes and missing signed 32-bit math operations.

See also: [GitHub Release](https://github.com/CTalkobt/M65Compiler/releases/tag/v1.0.1)

### Bug Fixes

- **Fix assembler simulated op size mismatch causing BRK crashes** — The generator's MachineState tracking diverged from pass2 sizing predictions, causing `tsxCached()` to skip TSX instructions and produce fewer bytes than allocated. Gap bytes (`$00`/BRK) corrupted the binary at runtime. Affected any program with function calls between stack-frame operations (e.g., `stax.fp` followed by `ldax.fp` across a `jsr`).
- **Fix BSR MachineState tracking** — The assembler optimizer converts JSR→BSR for position-independence, but BSR had no MachineState invalidation in the generator's branch instruction path, allowing stale X=SP assumptions to persist across subroutine calls.
- **Fix PHW MachineState tracking** — `phw #imm16` and `phw abs` modify SP but didn't call `spModified()`, leaving the TSX cache stale after push-word operations.
- **Fix #101: Add missing 32-bit signed mul/div/mod assembler ops** — `mul.s32`, `div.s32`, `mod.32`, `mod.s32` were emitted by IRCodeGen for `long` arithmetic but not recognized by the assembler lexer/parser. `mul.s32`/`div.s32` crashed with a `stoi` exception; `mod.32`/`mod.s32` produced "Unknown instruction" errors.
- **Fix signed math register-clobber bug** — Both 16-bit (`emitSignedMathOp`) and 32-bit signed math ops destroyed register A during sign detection before `neg_16`/`neg_32` could negate the full operand. Fixed by saving A via PHA before sign detection.
- **Fix signed `mod.s32`** — Was falling back to unsigned division; now uses proper sign-corrected remainder.

### Release Process

- `make test` now enforces mmemu execution tests (removed `-@` error suppression)
- `test_mmemu.sh` and `test_stdlib.sh` detect missing mmemu-cli with a prominent warning and non-zero exit
- Updated `RELEASE-STEPS.md` to require mmemu-cli and all tests passing for release

---

## [v1.0] - 2026-05-31

Final release of the MEGA65 C Compiler Suite. All v1.0 blockers resolved, comprehensive test coverage, production-ready optimizations.

### Summary

The v1.0 release includes:
- Full C99 subset compiler (cc45) with 32-bit long support, volatile/const/register/inline/repeat support
- Complete 45GS02 assembler (ca45) with relocatable object format, stack-relative addressing, simulated ops
- Linker (ln45) with calling convention safety, automatic thunk generation, interprocedural optimization
- Archiver (ar45) and symbol inspector (nm45)
- Minimal but functional C standard library with stdio, stdlib, string, ctype, math, time, dma, mega65, cbm headers
- Comprehensive test coverage: 176 assembler tests, 55 segment tests, 131 objdump tests, mmemu integration

### Game of Life Optimization Case Study

The `game_of_life.prg` example demonstrates the cumulative effect of all optimizations:
- **Before optimization**: ~7KB
- **After Phase 1 (hardware register overlays)**: 5.3KB (25% reduction)
- **After Phase 2 (MachineState tracking + store-fused ops + const suppression)**: 4.6KB (34% total reduction)
- **Final (with all optimizations enabled)**: 4,656 bytes

This represents a >50% code size reduction from baseline through careful register tracking, dead variable elimination, strength reduction, and fused operations.

## 2026-05-31 (released in v1.0)

Future work for v1.1+

### Added
- **MachineState Register & Memory Tracking Framework**: Unified value tracking for CPU registers (A/X/Y/Z/SP), CPU flags (N/Z/C/V), and three-tier memory (ZP full, stack full, 512-entry ring buffer for absolute addresses). Replaces ad-hoc `xHoldsSP_`, `aEqualsX_`, and string-based `RegState` in the assembler optimizer. Enables constant propagation, flag-derived optimizations, and store-forwarding across the entire toolchain.
  - Phase 1: Register tracking (CONSTANT, SAME_AS_REG, UNKNOWN). All M65Emitter instruction methods update state.
  - Phase 2: Three-tier memory tracking. Stores propagate register values to memory; ZP loads propagate known values back.
  - Phase 3: RANGE/NONZERO value kinds. FlagState derives exact N/Z from known constants. ALU immediate ops propagate constants through and/ora/eor/adc/sbc/asl/lsr/neg/inc/dec. Compare instructions derive exact N/Z/C.
  - Phase 4: AssemblerOptimizer integration. MachineState replaces ad-hoc RegState for redundant load elimination and memory tracking.

### Optimizations
- **CMP #0 Elimination**: Assembler optimizer detects redundant `cmp #0` when N/Z flags already reflect the accumulator from a prior load instruction. Safe when only BEQ/BNE/BMI/BPL follow (not BCC/BCS).
- **Store-Forwarding in IR Codegen**: When a STORE's source vreg was produced by the immediately preceding instruction, skip the redundant ZP reload — the result is still in A:X.
- **CONST Direct Store**: When a CONST is immediately followed by STORE to a ZP local, store constant bytes directly to the local's ZP address without round-tripping through a temp vreg.
- **I16 INC/DEC Peephole**: `local += 1` / `local -= 1` for ZP-allocated I16 locals emits `inc $ZP; bne *+4; inc $ZP+1` (5 bytes) instead of full load + add.16 + store + reload + store (~20 bytes). Handles both immediate operands and CONST vregs.
- **Skip TAX/TAY/TAZ for Duplicate CONST Bytes**: When a CONST instruction has identical high/low bytes (e.g., -1 = 0xFFFF) and the destination is ZP-allocated, skip the transfer instruction since storeVreg uses `sta` via `regsEqual()`. Also use `sta` instead of `sty`/`stz` for I32 ZP stores when Y==A or Z==A.
- **ZP Addressing in Text Mode**: Simulated op text emission uses 2-digit hex for addresses < 256, allowing the assembler to select base-page mode (saves 1 byte per instruction).
- **ZP Addressing in Binary Mode**: Simulated ops converted from hardcoded branch offsets to `emitBranchPlaceholder`/`patchBranchTarget` (20 forward branches). All 141 memory-access calls changed from `_abs` to `_addr`, auto-selecting base-page for ZP-range addresses in binary mode.
- **Constant-Memory Forwarding**: M65Emitter `_addr` read-type methods (lda/ldx/ldy/ldz/adc/sbc/and/ora/eor/cmp) check MachineState for ZP locations holding known constants and emit immediate mode instead of memory read. Assembler generator preserves memory state across non-label statement boundaries to enable cross-statement forwarding.
- **Relocatable Constant Forwarding (RELOC_CONST)**: When `lda #<_symbol; sta $ZP` stores a relocatable symbol's lo/hi byte to a ZP scratch location, subsequent reads from that ZP location (`adc $ZP`) are forwarded to immediate mode (`adc #<_symbol`) with proper R_LOW/R_HIGH relocation records. Eliminates ZP memory round-trip for global address arithmetic in relocatable objects. Enabled by per-instruction MachineState tracking in the assembler generator — no blanket register invalidation at statement boundaries.
- **CPX for Unsigned 16-bit Compare**: `cmp.16` now uses `cpx #hi` for the high byte instead of `txa; cmp #hi`, saving 1 byte per unsigned comparison and preserving A. Applies to both immediate and memory operand paths. Signed `cmp.s16` unchanged (needs EOR #$80).
- **Store-Fused I16 Add/Sub**: When an I16 add/sub result is immediately stored to a ZP local, emit `lda lo; clc; adc src; sta $ZP; lda hi; adc src+1; sta $ZP+1` — no ldx, txa, pha, or pla. Loads src1 hi byte directly instead of round-tripping through X.
- **Frame INC/DEC Pseudo-Ops**: New `inc.fp`/`dec.fp` (8-bit) and `inc.16f`/`dec.16f` (16-bit) pseudo-ops for direct stack-relative increment/decrement. IRCodeGen I16 INC/DEC peephole extended to IN_FRAME variables. `gen++` on a stack variable: 25 bytes → 9 bytes.
- **Push/Pull Value Tracking**: MachineState tracks register values through `pha/phx/phy/phz` and `pla/plx/ply/plz` via an 8-entry push stack. Cross-register patterns (`pha; plx`) correctly propagate values. The `add.16 .AX` simulated op's `pha/txa/adc/tax/pla` sequence now preserves knowledge that A holds the lo result after `pla`, enabling downstream forwarding through `sta $ZP`.
- **Reverse Store-Forwarding in Assembler Optimizer**: After `STA $ZP`, zpMem mirrors the register. A subsequent `LDA $ZP` is now detected as redundant when the register hasn't changed (memory mirrors register, not just register mirrors memory). 42 redundant loads eliminated in game_of_life.
- **Per-Simulated-Op Clobber Tracking**: Assembler optimizer no longer blanket-invalidates all state for simulated ops. Each op type declares what it clobbers: `add.16`/`sub.16` etc. clobber A/X/flags but preserve Y/Z/memory; `stax.fp` preserves registers but invalidates memory; `inc.16f` clobbers A/flags/stack.
- **Store-Fused ADDR_ELEM**: Array indexing (`base + index * stride`) emits inline add instead of `add.16` simulated op when result stored to ZP. Eliminates `pha/pla` overhead for every array index computation.
- **Extended Store-Fused Add/Sub**: Store-fused peephole now fires for any ZP-allocated result vreg, not just when followed by an explicit STORE instruction. Catches ADD results that feed into ADDR_ELEM or other ops. Zero `pha/txa/tax/pla` patterns remain in game_of_life.
- **CONST Suppression for ADD/SUB src2**: CONST vregs used only as ADD/SUB src2 operands are now suppressed — no emission, no frame slot. The store-fused ADD and `src2MemOperand` use immediate mode via `vregConstVal_`. Eliminates `lda #N; ldx #0; sta $ZP; stx $ZP+1` for small constant operands.
- **Parameter Narrowing Advisory**: Compiler emits `note:` when a static function's `int` parameter could be `char` — detected by checking all call sites pass values 0-255. Guides user to change signature for I8 codegen benefits.
- game_of_life.prg: **5301 → 4656 bytes** (further reduction from MachineState-enabled optimizations).

## 2026-05-27 (released in v1.0)

### Added
- **`mega65.h` Hardware Register Header**: VIC-IV register struct overlay (`vic4->border = 0`) mapping all 128 registers ($D000-$D07F). Includes nested sprite position struct, `VREG_*` direct register defines, bit/colour constants, and convenience functions (`vic4_unlock`, `vic4_fast`, `vic4_sprite_pos`).
- **SID Struct Overlay**: 4 SID instances (`sid1`-`sid4` at $D400/$D420/$D440/$D460) with voice struct (frequency, pulse width, waveform, ADSR), filter, volume. `SIDn_VOICE(n)` helpers for voice access. Waveform, filter routing, and filter mode constants.
- **CIA Struct Overlay**: 2 CIA instances (`cia1`/$DC00, `cia2`/$DD00) with ports, data direction, timers A/B, TOD clock, serial data, interrupt control, and control registers. ICR/CRA/CRB bit constants, joystick direction constants, `joy1_read()`/`joy2_read()` convenience functions.
- **DMA Controller Struct**: `dma` at $D700 with control, address, and enhanced trigger registers. DMA command constants.
- **Math Accelerator Structs**: `math_div` ($D760) and `math_mul` ($D770) for hardware 32-bit divide and multiply. `MATH_BUSY`, `HW_RANDOM` direct access defines.
- **Audio Mixer Struct**: `audio_mixer` ($D63C) for SID left/right volume panning. `AUDIO_LEFT()`, `AUDIO_RIGHT()`, `AUDIO_BOTH()` helper macros.
- **Memory Pointers**: `SCREEN_RAM` ($0800) and `COLOUR_RAM` ($D800) convenience pointers.
- **Floppy Controller Struct**: `fdc` ($D080) with track/sector/side/data registers and FDC command/status constants.
- **SD Card Controller Struct**: `sd` ($D680) with sector address, command, buffer address, and read data. SD command/status constants.
- **Ethernet Controller Struct**: `eth` ($D6E0) with control, TX frame size, MAC address. ETH control bit constants.
- **Hypervisor Trap Struct**: `hyper` ($D640) with 64-byte trap register array and common trap constants.
- **`key_pressed()` Keyboard Scanner**: `__regparm` library function for direct CIA1 matrix scan. Supports simultaneous multi-key detection. 66 `KEY_*` constants for the full C64/MEGA65 keyboard matrix. Both stack and ZP calling convention variants in `c45.lib`/`c45_zp.lib`.

### Optimizations
- **Constant-Address Direct Store**: `*(volatile unsigned char *)0xD020 = val` now emits `lda #val; sta $D020` instead of loading the address into a ZP pair and using indirect addressing. Tracks vreg constant values through the IR to detect constant addresses at STORE time.
- **Constant-Arg Function Call Push**: When all arguments are simple (constants, globals), pushes inline with `phw #imm16` (3 bytes) instead of round-tripping through ZP temp slots (~100 bytes → ~15 bytes for `memset(grid, 0, 1000)`). 32-bit constants use two `phw`. Falls back to two-phase ZP temps for complex args.
- **CONST Vreg Suppression**: Pre-scan identifies CONST vregs only used in constant-address STOREs or as args to all-simple CALL sites. Suppresses emission, frame slot allocation, and STORE-to-local-slot. `VREG_BORDER = 0` → `lda #0; sta $D020` (2 instructions). Dead call-arg local slots eliminated.
- **Global Address `phw` in Calls**: `phw #_symbol` for global address args (3 bytes, linker-resolved) instead of `ldax #_symbol; push .ax` (5 bytes).
- **PLZ Frame Cleanup**: Function epilogues use `plz` to pop frame slots instead of `pla`. PLZ doesn't clobber A/X/Y, eliminating return value save/restore (4-6 instructions saved per function). I32 returns save Z to scratch.
- **Stdlib Single-TSX Param Load**: `memset`, `memcpy`, `memmove` load all stack params with a single `tsx` instead of one per param. `pha/plx` for Y→X transfer avoids ZP temp.
- **Static DMA Jobs in CRT**: ZP save/restore uses static 12-byte DMA command blocks in data segment instead of runtime-built jobs (~40 bytes each). `__exit`: 95 → 23 bytes.
- **TSX Caching**: `lda_stack` skips redundant `tsx` when X already holds SP within a simulated op expansion. Saves one `tsx` per `ldax.fp` param load.
- **`ldax.fp` pha/plx**: 16-bit stack param loads use `pha/plx` to transfer hi byte instead of ZP scratch temp `$02`. No ZP clobber.
- **Short-Circuit `&&` / `||`**: Logical AND/OR now use short-circuit branching — LHS evaluated first, RHS skipped if result already determined. Matches C standard semantics.
- **ORA Zero-Test**: `x == 0` / `x != 0` for ZP-allocated 16-bit values uses `lda zp_lo; ora zp_hi` (5 bytes) instead of `cmp.16 .AX, #0` (~12 bytes). Sets Z flag directly.
- **CONST Suppression for CMP Operands**: CONST vregs used only as CMP src2 are suppressed — the comparison already reads the constant value directly.
- **Boolean Materialization Elimination**: `if`/`while` with `&&`/`||`/`!` conditions use `emitConditionBranches()` to chain branches directly to true/false targets without materializing intermediate boolean vregs.
- **Unused Static Function Elimination**: Static functions never called by any surviving function are removed at compile time. Handles transitive call chains.
- game_of_life with mega65.h: **7037 → 5301 bytes (25% total reduction)**.

### Improved
- **Function Declaration `.loc`**: Prologue and parameter loading code attributed to the function declaration line (e.g., `int foo(int a)`) instead of the first statement. Makes `objdump45 -d` source interleaving more readable.

### Fixed
- **Cast-Pointer Dereference Store Width (Issue #83)**: `*(volatile unsigned char *)ADDR = val` was generating 16-bit stores, clobbering the adjacent byte. `IRBuilder::getExprTypeInfo()` now derives the correct pointee type from cast expressions (not just variable references), producing proper 8-bit stores.
- **Nested Struct Array Member Access (Issue #84)**: `ptr->array_member[n].field` was generating a spurious dereference (loading from the address instead of using it) and using wrong element stride. Two fixes in `IRBuilder`: (1) array/struct-typed members now decay to address instead of generating a LOAD; (2) `ArrayAccess` now derives element size from struct member info when the array base is a `MemberAccess`. Enables `vic4->sprite[n].x`, `sid1->voice[n].freq_lo` etc.
- **Empty-Parameter Function-Like Macros**: `#define FOO() body` was not expanding when invoked as `FOO()`. The preprocessor now correctly handles zero-parameter function-like macros in both definition parsing and expansion.
- **`-I` Flag Space-Separated Path**: `cc45 -I dir` was treating `dir` as the source file instead of an include path. Now handles both `-Idir` and `-I dir` forms.
- **debug.json Bloat (Issue #85)**: `.debug.json` line map files now only emit entries when file or line changes, using range-based lookup. ~94% size reduction. Fixed in both `ln45` and `ca45`.
- **Cast-Pointer Subscript Element Size**: `((unsigned char *)ADDR)[n]` was using stride 2 (int) instead of 1 (char). `ArrayAccess` now derives element size from the expression's pointed-to type when the root is not a variable or struct member.
- **Undeclared Identifier Diagnostic**: `map::at` crash on undeclared variables replaced with proper `"file:line: error: use of undeclared identifier 'name'"` message via `lookupVar()` helper in CodeGenerator.
- **Error Line Numbers After `#include`**: Preprocessor now emits `#line` directives after includes; lexer consumes them to restore original source line numbering. Error messages and `.loc` debug info now report original source lines instead of preprocessed line numbers.
- **`.o45` Line Map Offsets (Issue #87)**: Line map entries in `.o45` files were offset by the data segment size, causing wrong source line attribution in `objdump45` and `debug.json` after linking. Fixed by computing offsets relative to the code segment start instead of global base 0.
- **`.loc` Before Function Prologue**: Function prologues (`phw` frame setup) were attributed to the previous function's last source line. Now emits `.loc` before the prologue so `objdump45` shows the correct function entry line.
- **objdump45 TEXT/DATA Boundary**: Disassembly now stops at the TEXT segment end when a map file is available, preventing DATA arrays from being shown as `brk` instructions.
- **objdump45 Source Line Lookup**: Source line interleaving now uses range-based lookup (`upper_bound`) instead of exact match, working correctly with deduplicated debug entries.
- **cc45 Binary Path Resolution**: System include path (`lib/include`) now resolved via `/proc/self/exe` or `realpath()` instead of `argv[0]`, fixing include search when invoked from any directory.
- **Removed `.debug.json` Generation**: `ln45` and `ca45` no longer emit `.debug.json` files. Use `-M` flag for map file output which contains correct line info.
- **`.word` Symbol References (Issue #88)**: `.word` directive now supports symbol operands with relocations, enabling static data tables with linker-resolved addresses.
- **ln45 Unused Symbol Warnings**: Suppressed "unused global symbol" warnings for `__`-prefixed internal symbols (CRT internals like `__exit`, `__init`, `__sp_base`). Only user-facing symbols are reported.

## 2026-05-26 (released in v1.0)

### Added
- **`math.h` Integer Functions**: `min(a,b)`, `max(a,b)`, `gcd(a,b)`, `lcm(a,b)` — each in a separate translation unit for selective linking. Both stack and ZP calling convention variants.
- **`abs`/`labs` Macros**: `abs` and `labs` default to inline macros in `stdlib.h`, eliminating call overhead. Define `__NOMACRO_ABS` or `__NOMACRO_LABS` to use the function versions instead.
- **Thunk Warning by Default**: The linker now always warns when generating calling convention bridge thunks, not just with `-Wthunk`. Use `--no-thunks` to error instead.
- **`time.h`**: `clock()`, `time()`, `difftime()`, `CLOCKS_PER_SEC` (60Hz jiffy clock). Both stack and ZP calling convention variants.
- **`#pragma cc45` Namespace**: All compiler pragmas now use the `#pragma cc45 <option>` prefix (e.g., `#pragma cc45 heap`, `#pragma cc45 no_bssinit`). **Breaking change**: `#pragma crt <option>` is no longer accepted. `#pragma once` and `#pragma weak` remain unchanged.
- **Inline Function Expansion**: `inline` keyword now triggers function body inlining at call sites. `-finline-functions` flag enables auto-inlining of small functions (≤20 statements) even without the `inline` keyword. Eliminates JSR/RTS overhead for small leaf functions. Recursive, variadic, interrupt, and naked functions are excluded.
- **`repeat()` Loop Unrolling**: Compile-time loop unrolling via `repeat(N) { body }` and `repeat(type var, N) { body }` with optional loop variable (1..N). Zero loop overhead — body is duplicated N times.
- **DMA Intrinsics**: `__dma_copy(dst, src, len)` and `__dma_fill(dst, len, val)` for MEGA65's F018B DMA controller (~40MB/s). Compiler builtins, no library needed.
- **`__regparm` Function Attribute**: First parameter passed in A (char) or AX (int/pointer) register instead of ZP/stack. Saves 2–4 bytes and 3–6 cycles per call. Remaining parameters use normal convention.
- **`.repeat N` / `.endrepeat` Assembler Directive**: Compile-time loop unrolling in assembly. Supports nesting and expression counts.
- **`-Roptimizer` Flag**: Reports assembler optimizer actions to stderr with source file, line, pass name, and action (for both `ca45` and `cc45`).
- **`-Rcodegen` Flag**: Annotates assembly output with IR codegen reasoning comments.
- **JMP→BRA Peephole**: Converts 3-byte JMP to 2-byte BRA when target within ±127 bytes.
- **JSR→BSR Peephole**: Converts JSR to BSR (relative16) for local symbols, enabling position-independent code.
- **Standalone CRT Return Value**: Main return value preserved across ZP restore via $02/$03.
- **`__interrupt` / `__naked` Function Attributes**: `__interrupt` emits PHA/PHX/PHY/PHZ + RTI; `__naked` suppresses all prologue/epilogue.
- **Case Ranges**: GCC-style `case 'A' ... 'Z':` syntax for matching value ranges in switch statements.
- **Packed Structs by Default**: All structs packed (no alignment padding). `__unpacked` keyword opts into traditional C alignment.
- **`-Rcodegen` Flag**: Annotates assembly output with codegen reasoning comments showing which IR instruction generated each line.
- **objdump45 Enhancements**: Auto-discovers `.map` files for PRG symbol annotation; interleaves source line comments in disassembly; linker map includes Source Lines section.
- **Integer Literal Auto-Promotion**: Literals > 65535 automatically promoted to `long` with compiler warning.

### Optimizations
- **palette_fade.prg: 2151 → 1003 bytes (53% reduction)** across all optimizations below:
- **Fused Compare-and-Branch**: CMP/AND/OR result + BR_COND → direct branch on flags, skipping boolean materialization.
- **BBS/BBR Single-Bit Tests**: `if (var & power_of_2)` on ZP variables emits 3-byte BBS/BBR instruction.
- **Branch Inversion**: `Bcc +2; BRA target` → `B!cc target`, saves 2 bytes per occurrence.
- **Pointer Constant Propagation**: `*p = val` where p holds constant address → `sta $ADDR` directly.
- **Dead Local Variable Elimination**: IR pass removes unread vregs and dead stores.
- **8-bit Char Arithmetic**: Native `and`/`ora`/`eor`/`adc`/`sbc`/`cmp`/`inc a`/`dec a` for char operations.
- **Bidirectional Store/Load Tracking**: Assembler eliminates `lda $ZP` after `sta $ZP` when A still holds the value.
- **Tail-Call Optimization**: `JSR + RTS` → `JMP` in assembler optimizer.
- **32-bit Shift Byte-Shuffle**: Immediate shifts of 8/16/24 bits use register shuffling instead of loops.
- **`while(1)` Constant Loop**: Detected at IR level, emits single unconditional back-branch.
- **Dead Trailing Block Elimination**: Unreachable code after infinite loops removed.
- **Void Call Cleanup**: `CALL_VOID` for void functions prevents spurious return value stores.
- **Return Constant**: `return N` emits immediate load directly, no vreg round-trip.
- **`chknonzero.8` Elimination**: Redundant `cmp #$00` removed when Z flag already set from load.
- **`loadVregA`/`loadOperandA`**: I8-only load paths skip `ldx #0` zero-extension.

### Fixed
- **`rts #N` Stack Mismatch**: `B#` (char) parameters counted as 1 byte for stack cleanup but caller pushes 2 bytes (C promotion). Fixed to use promoted size.
- **`cmp.32` A-Clobber**: 32-bit comparison clobbered A (byte 0) before final byte comparison. Fixed by saving A to ZP scratch.
- **ZEXT I8→I32**: Zero-extension from 8-bit to 32-bit now clears Y and Z registers.
- **Signedness Defaults**: Integer literals and function returns default to unsigned, matching cc45's type system.
- **CRT ZP Save/Restore**: `crt0.o45` and `crt0_zp.o45` now save/restore ZP $08-$FF using `move` pseudo-op.
- **Legacy Codegen Removed**: `--legacy-codegen` flag removed; all compilation uses IR pipeline.

## 2026-05-22 (released in v1.0)

### Added
- **CPU and Flag Intrinsics**: High-level access to processor state via `__cpu.R` and `__flags.F`.
    - Supports all physical registers (A, X, Y, Z) and virtual pairs/quads (AX, Q, etc.).
    - Supports processor flags (Carry, Zero, Negative, Overflow).
    - Optimized code generation: `__flags.Carry = 1` emits `SEC`; `__cpu.X = 5` emits `LDX #5`.
    - Integrated safety: compile-time error if taking address of registers/flags.
- **`mod.32` support**: Added 32-bit unsigned modulo support to the assembler.
- **Hardware Register Header**: Centralized MEGA65 math and DMA register definitions in `include/Mega65Registers.hpp`.

### Fixed
- **Math Accelerator**: Corrected register addresses for Quotient and Remainder based on empirical simulator probing.
- **`realloc` memory corruption**: Fixed a bug where simulated operations clobbered scratch registers used by the memory allocator.
- **DMA Buffer Hazards**: Implemented explicit BSS reservation for FILL and MOVE buffers in the assembler.
- **Relocation Signedness**: Improved linker support for signed offsets on external symbols.

## 2026-05-17 (released in v1.0)

### Added
- **Compiler (cc45)**:
    - **Zero Page Preservation**: Automatic preservation of Zero Page state ($08-$FF) at program entry/exit. This ensures that compiled C programs do not corrupt the system's BASIC/KERNAL ZP state when they return to the OS. Controlled by the new `saveZP` flag in `ir::Module`.
    - **`#pragma no_zp_save`**: Allows developers to explicitly disable ZP preservation when not needed (e.g., in standalone firmware).
    - **Unused Variable Warnings**: The compiler now warns about unused local variables and function parameters, including filename and line number info. Integrated with `ConstantFolder` to prevent false positives for folded expressions.
- **Assembler (ca45)**:
    - **8-bit Operand Overflow Warnings**: Emits a warning when a 16-bit value is used for an 8-bit addressing mode (like `#immediate` or base-page), preventing silent truncation bugs.
    - **Procedure Scoping Validation**: Enhanced validation of `proc`/`endproc` blocks. Detects and reports errors for nested procedures, `endproc` without a matching `proc`, and unclosed procedures at the end of the file.
- **Linker (ln45)**:
    - **Unused Global Symbol Warnings**: The linker now warns about exported global symbols that are not referenced by any other module, helping identify dead code at the link stage.

### Fixed
- **Compiler (cc45)**:
    - **IR Pipeline Stabilization**: Unified type propagation in `IRBuilder`, fixed 32-bit arithmetic operations, array indexing, and pointer dereference logic. Corrected `IntegerLiteral` handling to use 64-bit values to prevent early truncation.
    - **VReg Allocation Accuracy**: Fixed `VRegAllocator` to properly track all local variables, preventing memory corruption from overlapping ZP or frame slot assignments.
    - **32-bit Memory Operations**: Fixed clobbering of registers during 32-bit indirect loads and stores by ensuring correct usage of scratch ZP registers.
- **Assembler (ca45)**:
    - **M65Emitter Scratch ZP Fix**: Corrected a bug where scratch ZP registers used by simulated operations were hardcoded to $02-$06. They are now correctly initialized relative to the user-specified `zeroPageStart` (e.g., $08). This prevents simulated ops from clobbering BASIC/KERNAL memory.
    - **Improved Error Reporting**: Refactored error handling to ensure each diagnostic is printed only once and correctly results in a non-zero exit code.
- **Linker (ln45)**:
    - **Symbol Resolution Robustness**: Fixed edge cases in symbol resolution and improved internal state management during the multi-pass linking process.

## [v1.0-rc2] - 2026-05-11

### Fixed
- **Assembler (ca45)**:
    - **O45Emitter symbol segment misassignment (Issue #45-2)**: Symbols defined after a `.data` or `.bss` directive could be incorrectly tagged as TEXT segment in the `.o45` output. Root cause: the O45Emitter inferred segment membership from address ranges (`findSegmentForAddress()`), which failed at segment boundaries where the code segment's PC was adjacent to the data segment's start. Fix: use the authoritative `sym->segment` field set at parse time instead of address-range inference. Also fixed missing segment fields on `.array`, `proc`, `__fill_dma_buf`, and `__move_dma_buf` symbol initializers. The `findSegmentForAddress()` function has been removed.
    - **Segment `startAddress` going stale across pass2 iterations (Issue #45)**: When assembling `.o45` files with both `.code` and `.data` sections, forward-reference resolution caused pass2 to run multiple iterations. On the first iteration, unresolved instructions were oversized, inflating the code section. The data segment's `startAddress` was set on this first iteration and never recalculated, creating a gap between TEXT and DATA segments. This caused `findSegmentForAddress()` to fail for data symbols, which then defaulted to `SEG_TEXT` with wrong offsets. After linking, data symbols overlapped with code symbols at the same addresses. Fix: reset segment `startAddress` at the start of each pass2 iteration.
- **Linker (ln45)**:
    - **Cross-segment address collision detection**: The linker now tracks the segment ID of each exported symbol and emits a warning when two symbols from different segments are placed at the same address. This catches assembler segment bugs early instead of producing silently-corrupt binaries.

### Added
- **Testing**:
    - **Segment emission test suite** (`make test-segment-emission`): 55 new tests covering end-to-end segment assignment (data/bss/boundary/multi-segment/proc labels), multi-object linking (no overlap, BSS placement, unique addresses, cross-object relocations), and regression tests for Issue #45-2.

### Changed
- **Assembler (ca45)**:
    - **Bare `.text` no longer switches segments**: Previously, `.text` without arguments was an alias for `.code` (segment switch). This created ambiguity with the `.text "string"` PETSCII data directive. Bare `.text` is no longer recognized as a segment switch. Use `.code` instead. The `.segment "text"` form and `.text "string"` data directive are unaffected.

### Known Limitations
- **Custom segments in `.o45` mode**: User-defined segments (`.segment "myname"`) are mapped to `SEG_TEXT` in `.o45` output. The `.o45` format supports four segment IDs: TEXT, DATA, BSS, and ZP. Custom segment names are preserved via `OPT_SEGATTR` option records, enabling linker-side ordering (e.g., `"init"` before `"code"`). Custom segments work correctly in flat binary mode; in relocatable builds they share the TEXT segment body but retain their name metadata.

## 2026-05-09 (released in v1.0-rc2)

### Added
- **Linker (ln45) & Object Format (`.o45`)**:
    - **Calling convention enforcement**: Added `FUNC_FLAG_ZP_CONV` bit (0x04) to `O45FuncAttr.flags` to track calling convention per-function. The linker now enforces that ZP-convention callers (compiled with `-fzpcall`) do not call stack-convention callees, catching a class of silent wrong-answer bugs. Enforcement is one-directional (ZP→stack only) to permit intentional `__fastcall__` interop where stack-convention code generates ZP param setup before calling. Hard linker error on mismatch.
    - **`FUNC_FLAG_REENTRANT` semantic clarification**: Renamed the previously-unused `INT_SAFE` flag to `FUNC_FLAG_REENTRANT` (bit 0x02) to capture the more general property: a function that is re-entrant safe (no global mutable state, stack-only locals). This is the superset property of which interrupt-safety is one consequence.
- **Assembler (ca45)**:
    - **`.func_flags` directive**: New directive for hand-written assembly to annotate function calling convention and properties. Syntax: `.func_flags zp_call [, stack_call] [, leaf] [, reentrant]`. Parsed within `proc`/`endproc` blocks. Integrates seamlessly with automatic metadata emission from the compiler.
- **Compiler (cc45)**:
    - **Automatic calling convention metadata emission**: Both ZP and stack code paths now emit `.func_flags zp_call` / `.func_flags stack_call` directives automatically for every function, with `leaf` annotation when no calls are present. Enables linker enforcement without requiring manual annotation in C source.
- **Tools**:
    - **nm45 symbol display**: Updated `nm45 -f` to display calling convention and function flags in symbol listings. Example: `[zp_call leaf uses:- clobbers:- ...]`.
    - **objdump45 symbol table**: Added function attribute display to symbol table output, showing convention and flags for each exported function.
- **Documentation**:
    - **`doc/architecture/lib45.md` Section 4.4**: Complete specification of function attribute records: marker byte `$FA`, flags byte (LEAF, REENTRANT, ZP_CONV), register/flag clobber masks, ZP usage/clobber bitmasks. Documents linker enforcement rule (ZP→stack errors, stack→ZP permitted).

## 2026-05-08 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **`_Alignas` support for local variables and struct members (Phase 1)** (d1debd3): Alignment computation and storage reservation implemented. Local variables and struct members can now be declared with `_Alignas(N)` specifiers. The compiler computes required padding between fields to meet alignment constraints and reserves additional frame space as needed. Struct member layout respects alignment boundaries.
    - **Symbolic `.fp` references for local variables (Phase 2)** (6ab142e): Frame-pointer-relative variable references now use symbolic names (e.g., `.fp var_name`) in addition to numeric offsets. The assembler's symbol table supports frame-relative symbol lookup, enabling more readable and maintainable assembly output.
- **Assembler (ca45)**:
    - **Dead code elimination after infinite loops (Issue #26)** (7724cfa): The assembler now detects and removes unreachable code that follows infinite loops (e.g., code after `while(1)` constructs). Instructions after `BRA` loops are recognized as dead code and eliminated, reducing binary size and improving code clarity.
    - **Fix BinaryExpr reentrancy bug in assembler expression evaluator (Issue #35)** (8bb0764): Fixed a critical bug where recursive evaluation of binary expressions in the assembler's expression evaluator could cause incorrect operand values or hangs. The fix ensures that complex nested expressions are evaluated correctly even when the evaluator processes sub-expressions recursively.
    - **3-operand MOVE/FILL test coverage**: Added comprehensive test cases for the 3-operand syntax (`MOVE src, dest, len` and `FILL dest, len`) that was previously undocumented. The syntax allows explicit specification of source, destination, and length operands without requiring preloaded register pairs. Tests include: immediate operands, register pair operands, symbol operands, stack-relative operands, and mixed operand types. All 9 new C++ tests pass; assembly examples in `test_fill_advanced.s45` demonstrate practical usage. Parser support for 3-operand syntax was already implemented in `AssemblerSimulatedOps::emitMoveCode()` — tests validate and document this capability.
- **Documentation**: Updated `doc/architecture/opcodes.md` with complete syntax documentation for 2-operand and 3-operand forms of `MOVE` and `FILL`, including usage examples.

## 2026-05-05 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **`#pragma once`**: Replaces the non-standard `#pragma include_once` with the widely-supported `#pragma once` for header guard optimization. The old directive has been removed.
    - **Type qualifier ordering**: All orderings of type qualifiers are now accepted across all declaration contexts (globals, locals, parameters, return types, typedefs). For example, `volatile signed int`, `int volatile`, `signed volatile int`, and `unsigned const char` all parse correctly. Previously, qualifiers were required to appear before signedness specifiers.
- **Assembler (ca45)**:
    - **`defined(<symbol>)` in expressions**: Test whether a symbol exists at assembly time (post-pass-1). Returns 1 if the symbol is defined, 0 otherwise. Works in any expression context (e.g., `.if defined(MY_FLAG)`). Accepts both IDENTIFIER and INSTRUCTION tokens as symbol names.
- **Standard Library (stdlib45.lib)**:
    - **`stdio.h`**: `getchar()` — Input a single character via KERNAL `GETIN` ($FFE4). Busy-waits until a key is pressed.
    - **`ctype.h`**: Added 6 PETSCII-aware character classification functions: `isupper` ($C1-$DA), `islower` ($41-$5A), `isxdigit` (digits + hex letters in both PETSCII cases), `ispunct` (printable non-alnum non-space), `isblank` (space $20 or tab $09), `iscntrl` ($00-$1F and $7F-$9F). All implemented in hand-written 45GS02 assembly for both stack and ZP calling conventions.
    - **`string.h`**: Added 6 string functions: `strncat` (concatenate with length limit, assembly), `strstr` (substring search, C), `strpbrk` (find first char from set, C), `strspn` (count leading chars in set, C), `strcspn` (count leading chars not in set, C), `strtok` (tokenize string, C with static state). All implemented for both calling conventions.
    - **`stdlib.h`**: `strtol` (string to signed long) and `strtoul` (string to unsigned long). Support base 0 (auto-detect), 8, 10, 16 with optional `0x`/`0X` prefix. Handle PETSCII letter ranges for hex digits. `strtoul` is the core implementation; `strtol` wraps it with sign handling.

### Fixed
- **Assembler (ca45)**:
    - **O45 relocation for equate-based ZP operands**: Fixed corrupt relocations when assembling instructions with equate-defined zero-page operands (e.g., `ptr = $20; lda ptr`). The O45 emitter was using the stale `stmt->instr.mode` (ABSOLUTE, the parser's default for unresolvable identifiers) instead of the resolved mode (BASE_PAGE, determined by `calculateInstructionSize` in pass 2). This caused 16-bit `R_WORD` relocations to be emitted for 1-byte ZP operands, corrupting both the operand byte and the adjacent opcode during linking. Fixed by re-resolving the addressing mode in the O45 emitter before generating relocations.
- **Compiler (cc45)**:

### Changed
- **Preprocessor (cp45)**:
    - Removed `#pragma include_once` directive. Use `#pragma once` instead (the standard form supported by GCC, Clang, and MSVC).

## 2026-05-04 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **Fine-grained clobber tracking (Phase 1)**: The compiler now tracks which CPU registers (A, X, Y, Z) and processor flags (C, N, Z, V) each function actually modifies during code generation. Per-function `FuncClobberInfo` records are built incrementally as code is emitted. Accurate `.reg_clobbers` and `.flag_clobbers` directives are emitted for both ZP and stack calling conventions (previously only a blanket `A, X, Y, Z` was emitted for zpcall functions, nothing for stack convention). Leaf fastcall functions like `int identity(int x) { return x; }` now correctly report `.reg_clobbers A, X` instead of all four registers. Added `invalidateFromClobbers(regMask, flagMask)` for future Phase 2 selective invalidation at call sites.

### Fixed
- **Assembler (ca45)**:
    - **Assembler simulated op size drift**: Fixed a major source of address drift where simulated opcodes produced different code lengths between pass 1 and pass 2, especially when operands involved forward references. This was addressed by implementing a "conservative sizing" strategy: in pass 1, if an operand's type or value is uncertain, the assembler assumes the largest possible code path (e.g., stack-relative for `ptrstack`). This prevents instructions from growing in size during pass 2, which ensures convergence. Also added `isPass1()` to `AssemblerParser` for this purpose, and refined `isStackRelativeOperand` and similar operand evaluation logic to handle forward references gracefully during pass 1.
- **Compiler (cc45)**:
    - **ConstantFolder type preservation**: Updated `ConstantFolder` to track and propagate C types along with folded values. When a `long` variable is replaced by a folded `IntegerLiteral`, the literal now preserves the original `"long"` type in its `castType` field. This ensures that variadic functions like `printf` correctly push 4 bytes for constant-folded long arguments instead of defaulting to 2-byte `int`.
    - **Branch-aware constant invalidation**: Implemented constant state merging in the `IfStatement` visitor. Constants are now independently tracked through `then` and `else` branches and merged via intersection. A variable is only considered constant after an `if` if it holds the same constant value in all possible paths. Reassignments within branches now correctly invalidate any pre-existing constant assumptions.
    - **CompoundStatement scope leakage**: Removed incorrect state restoration at block end that was causing constants assigned within nested scopes to be incorrectly discarded.
- **Standard Library (stdlib45.lib)**:
    - **ZP Safety & Relocation**: Relocated all standard library assembly functions (`atoi`, `itoa`, `ltoa`, `malloc`, `memcpy`, `strcmp`) to use the hardware stack for ZP preservation. All library functions now push clobbered ZP registers to the hardware stack at entry and restore them via `plz / stz $xx` at exit. This eliminates ZP conflicts between the library and the compiler's temporary register pool ($02-$0A).
    - **Hardware Math Stability**: Added busy-wait loops on `$D7FE` bit 7 in `itoa` and `ltoa` to ensure the MEGA65 hardware divider has finished calculation before results are read. Fixes race conditions that produced empty or corrupted string output in `sprintf` / `%ld`.
    - **Preservation of Return Values**: Refactored restoration logic to use the Z register as a temporary scratch, ensuring that 16-bit (`AX`), 24-bit (`AXY`), and 32-bit (`AXYZ`) return values are fully preserved without clobbering the Accumulator.
    - **Stack Addressing Fixes**: Updated library functions to use correct stack-relative syntax (`(offset, sp), y` and `, s`) after ZP-push shifts.

## 2026-05-02 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **`long` type**: Full support for 32-bit `long` and `unsigned long` integer types. Values use the Q register (AXYZ) (A=byte0, X=byte1, Y=byte2, Z=byte3). Supports global and local variable declarations, function parameters (4-byte push), function return values (hidden-pointer ABI, same as struct returns), arithmetic (`+`, `-`, `*`, `/`, `%`), bitwise (`&`, `|`, `^`, `~`), comparison (`==`, `!=`, `<`, `>`, `<=`, `>=`), shifts (`<<`, `>>`), unary negation (`-`), increment/decrement (`++`/`--` via native `incq`/`decq` for globals), and type casts (widening via `sxt.16`/zero-extend, narrowing by truncation). `sizeof(long)` returns 4. Integer literal suffixes `L`/`l`/`U`/`u` are accepted. Global data emitted via `.dword` directive. Leverages native 45GS02 Q register operations (`ldq`/`stq`, `adcq`/`sbcq`, `andq`/`oraq`/`eorq`, `cmpq`, `aslq`/`lsrq`/`rolq`/`rorq`, `incq`/`decq`) for efficient 32-bit code on absolute addresses.
    - **Compound literals**: Support for C99 compound literals — `(struct Point){1, 2}`, `(int){42}`, `(int[]){1,2,3}`. Creates anonymous temporary values inline. Struct and array compound literals allocate frame temporaries and return their address; scalar compound literals produce the value directly. Works as variable initializers (`struct Point p = (struct Point){10, 20}`), function arguments (`foo(&(struct Point){1, 2})`), and in general expression contexts. New `CompoundLiteral` AST node with full support across Parser, CodeGenerator, ConstantFolder, FrameScanner, and all internal AST visitors.
    - **Struct initializer lists**: `struct Point p = {1, 2}` now initializes struct members in declaration order (by offset). Previously, struct locals with initializer lists only worked for arrays. The frame-local VariableDeclaration handler now detects struct types and initializes each member individually at its correct offset.
    - **Bitfields**: Full support for C-standard bitfield declarations in structs and unions. Syntax: `unsigned char mode : 3;`, `unsigned int counter : 10;`. Storage units are automatically packed — consecutive bitfields of the same type share a byte (for `char`) or word (for `int`), with a new unit started when the type changes or the field won't fit. Layout is conformant with C99 §6.7.2.1 (never spans storage unit boundaries). Read, write, increment/decrement, and arrow-access all work. `&struct.bitfield` is correctly rejected as a compile error.
- **Assembler (ca45)**:
    - **Bitfield pseudo-ops**: Eight new simulated opcodes for bitfield extract and insert:
        - `bfext #bitoff, #width` — extract bitfield from A (8-bit storage unit). Shifts right and masks.
        - `bfext16 #bitoff, #width` — extract from AX (16-bit storage unit). Result in A (with X=0 if ≤8 bits).
        - `bfins addr, #bitoff, #width` — insert A into absolute/ZP storage byte. Uses TRB+TSB for atomic read-modify-write on ZP and absolute targets.
        - `bfins.sp addr, #bitoff, #width` — insert into stack-relative storage byte. Uses shift/mask/ORA sequence.
        - `bfins.ind $zp, #bitoff, #width` — insert via indirect ZP pointer.
        - `bfins16` / `bfins16.sp` / `bfins16.ind` — 16-bit storage unit variants of the above.
    - All `bfins` variants use the 45GS02's TRB (Test and Reset Bits) and TSB (Test and Set Bits) instructions where possible (ZP and absolute addressing modes), providing atomic read-modify-write with fewer instructions than the general shift/mask/ORA approach.
    - **32-bit simulated opcodes**: Sixteen new `.32` and `.s32` pseudo-ops for 32-bit operations on the Q register (AXYZ): `add.32`, `sub.32`, `and.32`, `ora.32`, `eor.32`, `cmp.32`, `cmp.s32`, `neg.32`, `not.32`, `abs.32`, `lsl.32`, `lsr.32`, `rol.32`, `ror.32`, `asr.32`, `sxt.16` (sign-extend AX to AXYZ). Plus signed variants (`add.s32`, `sub.s32`, `neg.s32`, `abs.s32`, `asr.s32`, `lsl.s32`, `lsr.s32`, `rol.s32`, `ror.s32`). All use deferred branch patching (`emitBranchPlaceholder`/`patchBranchTarget`) for correct offset resolution. These complement the native Q register operations for cases requiring register-only or simulated addressing modes.
    - **Q register instruction aliases**: Added `adcq`, `sbcq`, `andq`, `oraq`, `eorq`, `cmpq`, `incq`, `decq`, `aslq`, `lsrq`, `rolq`, `rorq`, `negq` as recognized instruction mnemonics. These are NOP-NOP-prefixed versions of their 8-bit counterparts, operating on the full 32-bit Q register (AXYZ).
    - **`D#` parameter size prefix**: The `proc` directive now accepts `D#` (dword, 4 bytes) in addition to `B#` (byte) and `W#` (word) for parameter size declarations, enabling 32-bit parameter passing.
- **Standard Library (stdlib45.lib)**:
    - **`ltoa(long value, char *str, int base)`**: 32-bit long-to-string conversion. Uses the MEGA65 hardware divider's full 32-bit capability. Supports bases 2–36, signed negation for base 10. Declared in `<stdlib.h>`.
    - **`printf` / `sprintf` long format specifiers**: Added `l` length modifier for 32-bit arguments: `%ld` (signed decimal), `%lu` (unsigned decimal), `%lx` (hexadecimal), `%lo` (octal), `%lb` (binary, sprintf only). When `l` is present, 4 bytes are read from the variadic argument list and converted via `ltoa`.
    - **`sscanf(char *str, char *fmt, ...)`**: Formatted string input parsing. Supports `%d`, `%u`, `%x`, `%o`, `%c`, `%s`, `%%`, and long variants `%ld`, `%lu`, `%lx`, `%lo`. Handles leading whitespace, optional sign for `%d`, hex prefixes (`$`, `0x`) for `%x`, and whitespace-delimited strings for `%s`. Returns the number of successfully matched and assigned items. Compiled as a separate object file (`sscanf.o45`) so it is only linked when referenced. Declared in `<stdio.h>`.

### Fixed
- **Assembler (ca45)**:
    - **`ldq`/`stq` missing Q prefix**: `ldq` and `stq` were being assembled without the NOP-NOP prefix required by the 45GS02 to operate on the Q register, causing them to behave as regular `lda`/`sta`. Both sizing (pass1) and emission (pass2) now correctly emit the 2-byte Q prefix for `ldq`/`stq`.
    - **Q-suffixed instructions in accumulator mode**: Instructions like `lsrq`, `aslq`, `rolq`, `rorq` with no operand were rejected because the parser set IMPLIED mode while the opcode database only had ACCUMULATOR entries. Added fallback from IMPLIED to ACCUMULATOR in opcode lookup.
- **Compiler (cc45)**:
    - **PETSCII/ASCII encoding mismatch**: Character literals (`'A'`, `'d'`, etc.) now apply the same PETSCII case-swap conversion as the assembler's `.text` directive. Lowercase `'a'`–`'z'` map to `$41`–`$5A`, uppercase `'A'`–`'Z'` map to `$61`–`$7A`, matching the bytes emitted for string literals. This fixes comparisons like `*str == 'd'` when `str` points into a PETSCII-encoded string. Previously, char literals used raw ASCII values, causing mismatches.
    - **`-O0` global pointer initializers**: Global variables with non-literal initializers (e.g., `volatile char *r = (char *)0x4000`) now emit correct `.word`/`.byte` values with `-O0`. Previously, `-O0` skipped constant folding, leaving the initializer as a `CastExpression` which `emitData()` couldn't handle, falling back to `.res` (uninitialized). Added `tryEvalConstInt()` — a recursive evaluator that handles `CastExpression`, unary `-`/`~`, and binary arithmetic on constants.

### Testing
- Added `test_compound_literal.c` — mmemu validation test for compound literals (7 sub-tests): struct compound literal as variable initializer, scalar int/char compound literals, struct compound literal passed as pointer argument to function, struct with expression values, zero-init struct. Verified at `$4000`: `1E 2A 07 2C 01 14 00`.
- Added `test_bitfield.c` — compiler test validating bitfield struct declarations, read, write, increment, and 16-bit bitfields compile and assemble.
- Added `test_bitfield_mmemu.c` — mmemu runtime validation test for bitfields. Tests 8-bit bitfield write/read/increment (`active:1`, `mode:3`, `priority:4`) and 16-bit bitfield write/read (`counter:10`, `channel:6`). Verified at `$4000`: `01 05 0C 06 F4 1E`.
- Added `test_long.c` — compiler test validating long type declarations, arithmetic, function params/returns, unary ops, casting, sizeof, and bitwise operations compile and assemble correctly.
- Added `test_long_mmemu.c` — mmemu runtime validation test for long type (12 sub-tests): sizeof(long)=4, function call with 32-bit args and hidden-pointer return, unsigned comparison, low-byte extraction via cast, int↔long casting, 32-bit overflow (incq wrapping), and global-to-global 32-bit addition with full 4-byte verification (100000+200000=300000). Verified at `$4000`: `04 C0 01 A0 2A A0 00 E0 93 04 00 AA`.
- Added `test_32bit_ops.s45` — assembler-level mmemu validation test for 32-bit operations: native Q register add (`adcq`), subtract (`sbcq`), bitwise OR (`oraq`), negation (`neg.32`), and sign extension (`sxt.16`). Verified at `$4000`: `E0 93 04 00 A0 86 01 00 E0 8F 03 00 60 79 FE FF` and at `$4010`: `FF FF FF FF`.

### Changed
- **Testing**:
    - Removed `while(1){}` infinite loops from test programs (`test_short.c`, `test_struct_return.c`, `test_inline_asm.c`, `test_mmemu_control.c`). Programs now return cleanly via RTS to the caller, matching standard CRT `exit_rts` behavior.

## 2026-05-01 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **Frame pre-allocation**: Local variables are now pre-scanned and allocated as a single frame in the function prologue, replacing the incremental push-per-declaration model. A new `FrameScanner` AST walker computes `maxFrameSize` and assigns fixed frame offsets to each local variable with scope-aware slot reuse — variables in non-overlapping scopes (e.g. separate `{ }` blocks, if/else branches) share frame slots, reducing stack usage. The entire frame is zeroed at function entry via `PHW #0` instructions. Local variable initialization now writes directly to pre-allocated frame slots using `sta.fp`/`stax.fp` pseudo-ops. Only `_fp` needs bumping when pushing function call arguments — not every local variable individually. Parameters use `.var` at `frameSize + 2 + paramOff` (past frame + return address). Resolves the "scoped variable lifetime" issue from the 1.0 roadmap.
- **Assembler (ca45)**:
    - **`ldxy` / `stxy` simulated ops**: Load/store 16-bit values into the X(lo)/Y(hi) register pair. Supports immediate (`ldxy #$1234`), absolute (`ldxy addr`), and stack-relative (`ldxy var, s`) operands with frame-relative symbol detection. Useful for KERNAL calls that take pointer arguments in X/Y.
    - **`.local` directive**: Declares frame-relative variables with fixed offsets. Syntax: `.local name = offset`. Creates symbols with `isFrameRelative=true` and `frameOffset=offset`. Re-evaluated in pass 2 like `.var`. Used by the compiler's frame pre-allocation to define locals at compile-time-constant frame offsets.
    - **Frame-pointer pseudo-ops**: Six new simulated ops for frame-relative variable access:
        - `lda.fp offset` — 8-bit load from frame slot into A (`TSX; LDA spBase+_fp+offset,X`)
        - `sta.fp offset` — 8-bit store from A to frame slot
        - `ldax.fp offset` — 16-bit load from frame slot into AX (hi→scratch, lo→A, scratch→X)
        - `stax.fp offset` — 16-bit store from AX to frame slot (X→scratch, A→stack, scratch→stack+1)
        - `leax.fp offset` — load effective address of frame slot into AX
        - `move.fp dest, src, len` — DMA block copy between frame-relative addresses
    - All frame ops use direct stack access (`TSX; LDA/STA base+offset,X`), not the `($nn,SP),Y` indirect mode.

- **Compiler (cc45)**:
    - **`short` type**: `short`, `unsigned short`, and `signed short` are now accepted as type specifiers in all contexts: variable declarations, function parameters, return types, cast expressions, `sizeof`, and `_Generic` associations. On this 16-bit target, `short` is an alias for `int` (2 bytes). Added `SHORT` token type, lexer keyword, and parser support across all type-parsing locations.
- **Standard Library (stdlib45.lib)**:
    - **`sprintf(buf, fmt, ...)`**: Variadic formatted string output. Supports `%d` (signed decimal), `%u` (unsigned decimal), `%x`/`%X` (hex), `%s` (string), `%c` (char), `%%` (literal percent), `%o` (octal), `%b` (binary), `%p` (pointer with `$` prefix). Written in C, compiled to .o45, selectively linked. Uses `itoa` for numeric conversions.
    - **`printf(fmt, ...)`**: Variadic formatted output to screen via `putchar`. Same format specifiers as `sprintf`. Does not append newline. Written in C.
- **Headers**:
    - **`stdio.h`**: Added `sprintf` and `printf` declarations.
    - **`cbm.h`**: New header providing inline C wrappers for the standard Commodore KERNAL jump table. 25 functions covering character I/O (`cbm_chrout`, `cbm_chrin`, `cbm_getin`), I/O status (`cbm_readst`), file operations (`cbm_setlfs`, `cbm_setnam`, `cbm_open`, `cbm_close`, `cbm_chkin`, `cbm_chkout`, `cbm_clrchn`, `cbm_clall`), keyboard (`cbm_stop`), screen control (`cbm_gotoxy`, `cbm_wherexy`, `cbm_screen`), system clock (`cbm_rdtim`), and serial bus/IEC (`cbm_listen`, `cbm_unlisten`, `cbm_talk`, `cbm_untalk`, `cbm_second`, `cbm_tksa`, `cbm_ciout`, `cbm_acptr`). All implemented as `static` functions with `__asm__` for zero call overhead. Also defines KERNAL address constants (`KERNAL_CHROUT`, etc.), PETSCII control codes (`CH_RETURN`, `CH_CLEAR`, colors), and device numbers (`DEV_DISK_8`, etc.). Compatible with C64, C128, and MEGA65 KERNAL.
    - **`stdlib.h`**: Added `atos(s)` and `stoa(value, str, base)` convenience macros for `short` string conversion. `atos` casts through `atoi`; `stoa` casts through `itoa`.
    - **Return struct by value**: Functions can now return structs by value (e.g. `struct Point make_point(int x, int y)`). Uses a hidden-pointer ABI: the caller passes the address of the destination as an implicit last parameter (`_p___ret_ptr`); the callee copies the return value through this pointer before returning. The caller computes the destination address via `leax.fp` before pushing regular arguments. Struct-returning function calls used as initializers (`struct Point p = make_point(1,2)`) write directly to the local's frame slot — no intermediate copy. `getExprType` now returns the struct type for calls to struct-returning functions. `FunctionDeclaration` AST node gains `returnPointerLevel` field. New tracking maps `functionReturnTypes` and `structReturningFunctions` in CodeGenerator.

### Fixed
- **Assembler (ca45)**:
    - **BSS architecture rework**: `__bss_start`/`__bss_end` are now linker-defined symbols (injected by `ln45` at the merged BSS segment boundaries), not emitted by individual compilation units. The compiler no longer emits these labels in relocatable mode — each `.o45` module only emits `.res` directives and `.global` exports for its BSS variables. A new `crt_bssinit.o45` CRT module provides `_init_bss` which references the linker-provided `__bss_start`/`__bss_end` via `.extern`. In flat binary mode, the compiler still emits inline `_init_bss` and BSS boundary labels. This eliminates duplicate symbol conflicts when linking C-compiled library modules.
    - Fixed constant propagation not invalidated by address-of — when `&x` is applied to a non-const variable, the ConstantFolder now removes `x` from `knownConstants` and tracks it in `addressEscapedVars` to prevent re-propagation. Previously, `set_val(&x, 42); return x;` would return the pre-call value instead of 42. `const` variables are exempt since they can't be modified through pointers.
    - Fixed O45 reader `$FF` escape byte handling in relocation tables — `parseRelocTable` treated every byte as a `delta, typeSeg` pair, but `$FF` is a skip-254 escape with no type/seg byte following. Large C-compiled modules with relocations >254 bytes apart produced `$FF` escapes that desynchronized the reader, causing "truncated import name" errors and preventing linking. Fixed by skipping the type/seg read when delta is `$FF`.
    - Fixed string literal address loading — `ldax #<STR0` only loaded the low byte (hi byte hardcoded to 0). Changed to `ldax #STR0` for full 16-bit immediate. Any program with string literals in the `.data` segment above page 0 was affected.
    - Fixed expression parser greedily consuming `, s` stack-relative suffix after numeric literals inside binary expressions. `_l_p+0, s` was parsed as `_l_p + (stack_var_0)` instead of `(_l_p+0), s`, causing `stax`/`ldax` to emit absolute stores to address $0000 instead of stack-relative stores. Fix: only consume `, s` after a numeric literal when it is the first token in the expression (not an operand of a binary operator).
    - Fixed `lda_frame`/`sta_frame` in M65Emitter — previously used `($nn,SP),Y` indirect addressing (reads a pointer from the stack then dereferences it), which is wrong for direct stack variable access. Now uses `TSX; LDA/STA spBase+offset,X` (direct stack-relative).
    - Fixed 16-bit frame-relative stores (`stax.fp`, STW frame path) — `TSX` clobbers X before the hi byte can be stored. Now saves X to scratch ZP first, matching the pattern used by non-frame 16-bit stores.
    - Fixed `ptrstack` for frame-relative symbols — previously tried to read a pointer from the stack (indirect). Now computes `SP + spBase + fpOff + yOff` directly (same pattern as stack-relative `ptrstack`).
    - Fixed all `resolveFrameAccess`-based code paths in `emitLDWCode`, `emitSTWCode`, `emitPHWStackCode`, `emitStackIncDecCode`, `emitNegNot16Code`, `emitABS16Code`, and `AssemblerExpression.cpp` to use direct stack access instead of `($nn,SP),Y` indirect.

- **Compiler (cc45)**:
    - **Variadic functions**: Full support for variadic function declarations and calls using `...` syntax. Includes `<stdarg.h>` with `va_list`, `va_start`, `va_arg`, and `va_end`. Variadic calls use right-to-left argument pushing so named parameters have fixed stack offsets regardless of how many variadic arguments are passed. All variadic arguments are promoted to 16-bit (default argument promotions per C standard). `va_start` computes the actual stack memory address of the first variadic argument; `va_arg` reads via ZP-indirect `(ZP),Y` addressing and advances the pointer by 2 bytes. `va_end` is a no-op. New AST nodes `BuiltinVaStart` and `BuiltinVaArg` handle the `__builtin_va_start` and `__builtin_va_arg` intrinsics. Parser accepts `...` after the last named parameter in function declarations and prototypes.
- **Headers**:
    - **`stdarg.h`**: Added `va_list` typedef (`unsigned int`) and macros `va_start`, `va_arg`, `va_end` wrapping compiler builtins.

### Testing
- Added `test_short.c` — mmemu validation test for `short` type (7 sub-tests): arithmetic, signed, sizeof, function params/returns, pointers, arrays. Verified at `$4000`: `1E 05 02 0C 0A C8 AA`.
- Added `test_struct_return.c` — mmemu validation test for struct return by value (6 sub-tests): basic struct return with member access, multiple struct returns, and using returned struct values. Verified via memory dump at `$4000`: `01 02 03 04 0A 14 AA`.
- Added `test_variadic.c` — mmemu validation test for variadic functions (10 sub-tests): sum of 3/1/0/5 values, max finding, multiple named params before `...`, zero variadic args consumed, large values (>255), and result in expressions. Verified via mmemu (A=$00).

## 2026-04-30 (released in v1.0-rc2)

### Added
- **Compiler (cc45)**:
    - **Array initializer lists**: Support braced initializer lists for array declarations: `int arr[5] = {1, 2, 3};`. Works for both global and local arrays, `char` and `int` element types. Partial initialization zero-fills remaining elements. Empty initializer `= {}` zero-fills the entire array. Trailing commas are allowed. Nested initializer lists are parsed (for future multi-dimensional support). Global arrays emit `.byte`/`.word` directives per element; local arrays push elements onto the stack. Validated via mmemu emulator with global/local char/int arrays, partial initialization, and zero-fill.
    - **`register` storage class**: Support for the `register` keyword on local variable declarations. Register variables are allocated in zero page instead of on the stack, providing faster access (shorter instructions, fewer CPU cycles). The compiler uses the existing zero-page register pool (`allocateZP`), dynamically growing it as needed up to the ZP limit ($FF). When no ZP space is available, the compiler silently falls back to normal stack allocation (per the C standard, `register` is a hint). Register variables bypass the stack frame entirely — they don't consume stack space, don't participate in `.var` offset bumping, and don't require cleanup on function return. Supported in regular declarations and `for` loop initializers (`for (register int i = 0; ...)`). Arrays and structs are excluded. Optimizations like `inc`/`dec`/`inw`/`dew` work naturally with ZP addresses.
    - **`inline` keyword (no-op)**: The `inline`, `__inline`, and `__inline__` function specifiers are now parsed and accepted. Currently treated as a no-op — functions are emitted normally. Actual inlining is planned for a future release.
- **Assembler (ca45)**:
    - **`.array` directive**: Declares multi-dimensional arrays with automatic storage reservation and metadata. Syntax: `.array name, element_size, dim0 [, dim1 [, dim2 ...]]`. Reserves `element_size × product(dims)` bytes and defines compile-time constants for each dimension: `name.__elsize`, `name.__dims`, `name.__dimN`, `name.__strideN`. Strides are computed in row-major order (stride[i] = product of subsequent dimensions × element size). Supports arbitrary dimensions and element sizes (1=byte, 2=word, etc.).
    - **Array indexing in `expr`**: The expression evaluator now supports `name[index]` and `name[i][j][...]` syntax for arrays declared with `.array`. Constant indices are resolved at assembly time to direct `LDA addr` instructions. Runtime indices generate optimized code: bare `.X` register with stride=1 emits a single `LDA base,X`; power-of-2 strides use ASL shifts; arbitrary strides use the MEGA65 hardware multiplier ($D770). Multi-dimensional runtime indexing accumulates partial offsets on the hardware stack with no scratch memory conflicts. Mixed constant/runtime indices are supported (constant dimensions are folded into the base address).
- **Compiler (cc45)**:
    - **`static` keyword**: Full support for the `static` storage class specifier:
        - **Static global variables**: File-scope internal linkage. Storage is allocated normally but the symbol is not exported (no `.global` in relocatable mode).
        - **Static functions**: File-scope internal linkage. Function body is emitted but not exported.
        - **Static local variables**: Persistent storage across function calls. Allocated in the `.data`/`.bss` segment (not on the stack) with mangled names (`_funcname__varname`) to avoid collisions. Initializers are applied once at program load, not on each function entry.
    - **Multi-dimensional array declarations**: Support `int a[3][4]` row-major layout. The parser accepts multiple `[N]` suffixes on variable and struct member declarations. The type system stores dimension vectors (`arrayDims`) and computes correct strides at each indexing level. `sizeof` returns the full array size. `getExprType` adds array dimensions to pointer level for correct type propagation through chained `a[i][j]` access. `emitAddress` walks the `ArrayAccess` chain to determine the dimension depth and computes the appropriate stride (product of remaining dimensions × element size). Validated via mmemu with 1D and 2D array store/read tests.
    - **Struct arrays**: Support `struct point pts[10]` with subscript indexing and member access (`pts[i].x`). Constant and runtime-indexed stores/reads, loop-based initialization, and `sizeof` all work correctly. Validated via mmemu.
    - **CRT `_init_bss` placement**: Moved `_init_bss` (with BSS zeroing code) into the CRT stub area before function code, using a pre-scan of global declarations to determine if BSS zeroing is needed.
    - **`#pragma crt heap`**: Opt-in pragma that links the heap CRT module (`crt_heap.o45`) and calls `_init_heap_crt` during startup (before `_init_features`). Enables `malloc`/`free`/`calloc`/`realloc` from `stdlib.h`.
    - **`#pragma crt stdio`**: Pragma recognized by preprocessor and CodeGenerator (sets `crtStdio` flag). Module not yet implemented.
    - **Unified CRT startup**: The CRT inline stub is now emitted for both relocatable (`-c`) and flat binary modes. In relocatable mode, `__init`, `__sp_base`, `_init_features`, `__bss_start`, and `__bss_end` are exported via `.global`. The startup sequence now supports optional `_init_heap_crt` and `_init_stdio_crt` calls controlled by pragmas.
    - **`M65Emitter::emitDirective` / `emitRaw`**: New methods for emitting assembler directives and raw text lines in TEXT mode.
- **Standard Library (stdlib45.lib)**:
    - **`malloc(size_t size)`**: First-fit allocator with sorted free list and block splitting. Block header is 4 bytes (2-byte size with allocated bit, 2-byte next pointer). Minimum allocation 4 bytes, 2-byte aligned. Auto-initializes heap on first call if `_heap_init` hasn't run.
    - **`free(void *ptr)`**: Returns block to sorted free list with forward and backward coalescing of adjacent free blocks.
    - **`calloc(size_t nmemb, size_t size)`**: Allocates via `malloc(nmemb * size)` then zeros with `memset`.
    - **`realloc(void *ptr, size_t size)`**: Allocates new block, copies min(old, new) bytes via `memcpy`, frees old block. `realloc(NULL, n)` = `malloc(n)`, `realloc(p, 0)` = `free(p)`.
    - **`_heap_init`**: Internal initializer. Uses weak `__heap_start`/`__heap_end` symbols (defaults to `__bss_end`..`$D000`). Creates single free block spanning the heap.
    - **`abs(int value)`**: Returns 16-bit absolute value via complement-and-add.
    - **`rand(void)`**: Returns pseudo-random int 0-32767 using MEGA65 hardware RNG at `$D7EF`. Busy-waits on `$D7FE` bit 7 for RNG stabilization before each byte read.
    - **`srand(unsigned int seed)`**: No-op stub for C standard compatibility (hardware RNG cannot be seeded).
    - **`atoi` / `itoa`**: Already implemented (previously unlisted in changelog).
- **CRT Archive (crt45.lib)**:
    - New `crt45.lib` archive built from CRT modules (`crt0.o45`, `crt0_mega65.o45`, `crt_heap.o45`). The `crt_heap.o45` module exports `_init_heap_crt` which calls `_heap_init` from `malloc.o45`.
- **Headers**:
    - **`stddef.h`**: Added `size_t` typedef (`unsigned int`).
    - **`stdlib.h`**: Added `malloc`, `free`, `calloc`, `realloc` declarations. Added `abs`, `rand`, `srand` declarations. Now includes `stddef.h` for `size_t`.
- **mmemu (emulator)**:
    - Added MEGA65 hardware RNG registers to the math accelerator device: `$D7EF` (random byte, advances LFSR on read) and `$D7FE` (bit 7 = not-ready, always 0 in emulator). Uses a 32-bit Galois LFSR for deterministic pseudo-random output.

### Fixed
- **Assembler (ca45)**:
    - Fixed infinite hang when assembling files with duplicate `@` local labels across different routines (e.g., `@loop:` in two functions without `proc` scoping). The labels were stored unscoped in the symbol table, causing the second definition to overwrite the first. Pass2's convergence loop then oscillated the symbol value between two addresses indefinitely. Fix: `@` labels are now automatically scoped under the nearest preceding non-`@` label (e.g., `_myfunc:@loop`). The scope is stored per-statement so it is correctly restored during both pass2 address recalculation and code generation (which iterates by segment, not source order). Duplicate `@` labels within the same scope are now detected and reported as an error. Additionally, pass2's convergence loop is now capped at 100 iterations to prevent hangs from any remaining edge cases.
- **Compiler (cc45)**:
    - Fixed `register` variables being passed to functions via `phw.sp` (stack-relative push), which referenced an undefined `.var` symbol. Register variables are now loaded from their ZP address into A:X and pushed via `push .ax`.
    - Fixed `ConstantFolder` not copying the `isRegister` flag when rebuilding `VariableDeclaration` nodes, causing register variables to silently fall back to stack allocation after constant folding.
- **Assembler (ca45)**:
    - Fixed `.var` non-positional evaluation — `.var` ASSIGN directives were not re-evaluated during pass 2, causing all references to see the final pass-1 value regardless of source position. Temporary stack offset bumps (`.var x = x + 1` around a `pha`, then `.var x = x - 1` after `pla`) produced incorrect offsets for references between the bumps. Fix: re-evaluate `.var` ASSIGN expressions in source order during pass 2. The existing variable reset (resetting to `initialValue` before pass 2) prevents the double-evaluation bug that originally motivated removing pass-2 re-evaluation.
    - Fixed `inw`/`dew` increment optimization emitting base-page-only opcodes for global (absolute address) variables. The 45GS02 `INW` instruction only supports base page addressing; for 16-bit globals, the compiler now emits `INC addr; BNE *+5; INC addr+1` (and the inverse for decrement). 8-bit globals correctly use `INC`/`DEC` which support absolute addressing natively.
    - Fixed `sizeof` for struct/pointer arrays — `sizeof(pts)` on a `struct Point pts[4]` returned `pointer_size * count` (8) instead of `struct_size * count` (16). The array-decayed `pointerLevel` was used instead of the raw type's pointer level.
- **Assembler (ca45)**:
    - Fixed `ptrstack` for global variables — now detects global/absolute symbols and emits `LDA #lo; LDX #hi` (4 bytes) instead of the stack-relative `TSX; TXA; CLC; ADC...` sequence (9 bytes). Stack variables (`.var`-defined) continue to use the SP-relative path. This fixes incorrect address computation when `ptrstack` was used on global array/pointer labels.
    - Fixed `ptrstack` missing from pass 1 and pass 2 sizing chains — `PTRSTACK` was omitted from both the initial size calculation and the pass 2 re-sizing loops, causing it to have size 0 in pass 1. This produced cumulative address drift for all labels following any `ptrstack` instruction, leading to BRK crashes in programs with global arrays.
    - Fixed `mul.16`/`div.16` result-reading loop clobbering the low byte when loading the high byte into register destinations (`.AX`, `.AXY`, `.Q`). Any multiply/divide result > 255 had its low byte zeroed. Fixed by reading high bytes first, then low byte last.
    - Fixed `mul.16`/`div.16`/signed variants treating bare addresses as immediates — `mul.16 .ax, $04` was "multiply by 4" instead of "multiply by contents of $04". Added `isImmediate` check requiring `#` prefix, consistent with `add.16`/`sub.16`.
- **Compiler (cc45)**:
    - Fixed `_init_bss` address resolution — moved BSS init routine into the CRT stub area so its address is computed before any function code, avoiding assembler simulated opcode size drift.
    - Fixed `emitAddress` stride multiplication — now uses `mul.16 .ax, #stride` (immediate) instead of storing the index to ZP and passing the ZP address, which was misinterpreted as a literal constant by the assembler's expression parser.
    - Fixed assignment RHS save using `push .ax` which shifted SP, breaking stack-relative index reads inside `emitAddress`. Now saves RHS to an `allocateZP`-managed ZP slot instead, keeping SP unchanged.
    - Fixed `inc a; bne(0x02); inx` carry propagation — branch offset was 1 byte too large, jumping into the middle of the next instruction. Changed to `bne(0x01)` to correctly skip the 1-byte INX.
    - Fixed global integer initializer hex formatting — `int a = 3` emitted `.word $3000` instead of `.word $0003` due to `std::left` stream alignment leaking from a previous output statement. Added explicit `std::right`.

### Testing
- Added `test_multidim_array.c` — mmemu validation test for multi-dimensional arrays. Tests 1D array read (`scores[2]`), 2D constant-index store and read (`grid[1][2]`, `grid[2][3]`, `grid[0][0]`), and `sizeof` for 2D arrays. Verified via memory dump at `$4000`: `03 0C 17 00 18 AA`.
- Added `test_array_loop.c` — mmemu validation test for runtime-indexed global array stores via loops. Tests 1D loop fill (`scores[i] = i+1`), 2D nested loop fill (`grid[i][j] = i*10+j`), and reads of both. Verified via memory dump at `$4000`: `01 05 00 0C 17 AA`.
- Added `test_array.s45` — assembler test for `.array` directive and `expr` array indexing (constant and runtime indices, multi-dimensional, stride metadata constants).
- Added `test_pragma_heap.c` — compiler test validating `#pragma crt heap` with `malloc`/`free` usage compiles and assembles.
- Added `test_malloc.c` — compiler test validating `stdlib.h` heap function declarations (`malloc`, `free`, `calloc`, `realloc`) compile and assemble.
- Verified `malloc.s45` assembles in relocatable mode (`ca45 -c`) with correct symbol exports (`_malloc`, `_free`, `_calloc`, `_realloc`, `_heap_init`).
- Verified `crt_heap.s45` assembles in relocatable mode with `_init_heap_crt` export.
- Verified `lib/Makefile` builds both `crt45.lib` (3 members) and `stdlib45.lib` (28 members) successfully.
- Added `test_register.c` — mmemu validation test for `register` keyword (16 sub-tests): int/char initializers, assignment, loop accumulation, mixed register/stack variables, function argument passing, function return values, large literals, increment/decrement, nested scopes, `for`-loop init, and self-assignment.
- Added `test_register.sh` — 16 assembly-output pattern tests validating ZP allocation comments, `.var` absence, direct ZP store/load patterns, `inw`/`inc` optimizations, stack cleanup reduction, distinct ZP addresses, array/struct fallback, and full pipeline assembly.

## 2026-04-29

### Added
- **Compiler (cc45)**:
    - **`const` type qualifier**: Full support for the `const` keyword on local variables, global variables, function parameters, and struct members. Distinguishes between `const int *p` (pointer to const — prevents `*p = x`), `int *const p` (const pointer — prevents `p = &b`), and `const int *const p` (both). Assignment to `const`-qualified lvalues produces a compile error (`"Assignment to read-only location"`). Increment/decrement (`++`/`--`) of `const` variables and members is also rejected. Casting away const (`(int *)&const_var`) is allowed per C standard. Enforcement occurs in both the ConstantFolder (catches violations before optimization removes them) and the CodeGenerator (catches violations on non-folded paths). The `const` qualifier propagates through `getExprType()` for variable references, member access, array access, pointer dereference, and address-of.
    - **Const-correctness warnings**: Passing a pointer to a `const` variable to a function parameter that lacks `const` (`void f(int *p)` called with `f(&const_var)`) emits a warning: `"discards 'const' qualifier from pointer target type"`. Function parameter types are tracked via `functionParamTypes` for cross-function const checking.
- **Assembler (ca45)**:
    - **`.const` directive**: Defines an immutable named constant (`.const NAME = expr`). Redefinition of a `.const` symbol (via `.const`, equate, or `.var`) is an error. Constant symbols are marked `isConstant` in the symbol table to distinguish them from mutable `.var` symbols and equates.
- **Testing**:
    - Added `test_const_compiler.sh` — 15 compiler tests: assignment to const local/global/struct member/parameter, increment of const, write through const pointer, casting away const, const parameter read-only enforcement, reading through const pointer, const-to-non-const pointer warning, `const int *p` allows pointer reassignment, `int *const p` prevents reassignment, `int *const p` allows write-through, `const int *const p` prevents both, and valid const usage.
    - Added `test_const_assembler.sh` — 4 assembler tests: basic `.const` usage with binary verification, redefinition of `.const`, redefinition via equate, and redefinition via `.var`.
- **Compiler (cc45)**:
    - **Relocatable stack base (`__sp_base`)**: Replaced all hardcoded `$0101` references in `M65Emitter` and `AssemblerSimulatedOps` with the configurable `__sp_base` symbol (default `$0101`). Predefined in both `ca45` and `cc45`; overridable via `-D__sp_base=$NNNN`. In relocatable mode (`-c`), `__sp_base` can be declared `.extern` for linker resolution, with `R_WORD` relocations generated at all stack-access sites. Also fixed a pre-existing bug in `ptrstack` where the high byte was hardcoded to 0 instead of the stack page.
    - **`#pragma crt no_0100_stack`**: Emits `.extern __sp_base` in relocatable mode so the linker can resolve the stack base address for non-page-$01 stacks.
    - **`#pragma crt exit_rts|exit_halt|exit_brk`**: Select program exit behavior after `main` returns. `exit_rts` (default): saves/restores the caller's full 16-bit SP using self-modifying code (SP values stored in the immediate operands of the restore instructions — zero extra bytes). Provides `__exit` label for `exit()`. `exit_halt`: infinite `bra` loop. `exit_brk`: single BRK instruction. Setting one unsets the others.
    - **`#pragma crt no_bssinit`**: Controls BSS zeroing at startup. Default behavior emits `_init_bss` which zeros the BSS segment via a 16-bit pointer loop (`__bss_start` to `__bss_end`). Pragma suppresses the zeroing, emitting only an `rts` stub. Init sequence: `_init_bss` → `_init_features` → `_main`.
    - **Frame pointer removal**: Eliminated the 5-byte `proc` prologue (`TSX; LDA #page; PHA; PHX`) and 2-byte `endproc` epilogue (`PLA; PLA`). Parameters now use direct stack-relative addressing (`TSX; LDA __sp_base+offset,X`) — same as locals — instead of indirect `($nn,SP),Y` via a saved frame pointer. Params are added to `currentVars` and bumped by `.var` alongside locals. `_fp` starts at 0 (was 1). Saves 7 bytes code + 2 bytes stack per function call.
- **Standard Library (stdlib45.lib)**:
    - **`stdlib.h` / `exit()`**: `_Noreturn void exit(int status)` — loads status into `.AX` and jumps to `__exit` (CRT-provided). Works with all exit modes.
    - **`string.h`** — 12 hand-written 45GS02 assembly functions: `strlen`, `strcpy`, `strncpy`, `strcmp`, `strncmp`, `strcat`, `strchr`, `strrchr`, `memcpy`, `memmove`, `memset`, `memcmp`. All use the frame-pointer-free convention (`.var _fp = 0`).
    - **`ctype.h`** — 7 PETSCII-aware character functions in hand-written 45GS02 assembly: `isdigit`, `isalpha`, `isalnum`, `isspace`, `isprint`, `toupper`, `tolower`. All use inline range checks (no lookup table). `toupper`/`tolower` convert between PETSCII lowercase (`$41`–`$5A`) and uppercase (`$C1`–`$DA`) via bit manipulation.
    - Updated existing stdlib modules (`putchar`, `puts`, `strlen`, `memset`) to the new frame-pointer-free convention.
- **Testing**:
    - Added `test_bssinit.c` — mmemu validation test for BSS zeroing. Pre-fills RAM with `$DE` garbage, verifies uninitialized globals start at zero and assigned values are correct.
    - Added `test_strlen.c` — validates `strlen` with 4 cases (empty, 1-char, 5-char, 10-char).
    - Added `test_strcmp.c` — validates `strcmp` with 6 cases (equal, empty, less-than, greater-than, prefix).
    - Added `test_strcpy.c` — validates `strcpy` with `strcmp`/`strlen` verification.
    - Added `test_memcpy.c` — validates `memset`, `memcpy`, `memcmp` with 6 cases.
    - Added `test_strchr.c` — validates `strchr`/`strrchr` with 5 cases (first, last, not-found).

### Optimized
- **Compiler (cc45)**:
    - **Granular Store Optimization**: The compiler now individually tracks the `A` and `X` registers during 16-bit assignments. If either register already contains the correct byte for the target variable, the corresponding `sta` or `stx` instruction is omitted. Standalone 8-bit stores are similarly optimized.
    - **Self-Assignment Elimination**: Standalone `x = x;` statements for non-volatile variables are now completely optimized out.
    - **Improved Register Reuse**: Removed aggressive register tracker invalidation after local variable declarations, allowing registers initialized during variable setup to be reused by subsequent statements.

### Fixed
- **Compiler (cc45)**:
    - **Volatile Correctness**: Fixed a bug where `volatile` variable loads were being optimized away by the register tracker. Volatile variables now strictly result in explicit memory reads and writes as required by the C standard.
    - **Stack-relative LDX/LDA suffix**: Ensured that granular 16-bit loads for local variables correctly use the `, s` stack-relative suffix.

### Changed
- **Assembler (ca45)**:
    - `proc` now emits 0 bytes (was 5). No prologue — it only establishes scope and creates parameter symbols.
    - `endproc` emits only `RTS`/`RTS #n` (was `PLA; PLA; RTS`/`RTS #n`). Size: 1-2 bytes (was 3-4).
    - Parameter symbols created by `proc` are no longer `isFrameRelative`. Offsets start at 2 (past return address) instead of frame-relative Y offset 3.
    - `__sp_base` added as a predefined symbol (`$0101`) in both `ca45` and `cc45`.
    - All simulated stack ops (`lda.sp`, `sta.sp`, `inw.sp`, `dew.sp`, `phw.sp`, `ptrstack`, `neg.16`/`not.16`/`abs.16` on stack, DMA `fill.sp`/`move.sp`) use `M65Emitter::spBase()` instead of hardcoded `$0101`.

## [0.99.dev] - 2026-04-28

### Added
- **Suite-wide**:
    - **`-V` / `--version` flag** on all tools (`cc45`, `ca45`, `ln45`, `ar45`, `nm45`, `objdump45`). Prints `toolname v0.99.dev (githash)` where the git hash is embedded at compile time.
    - `include/Version.hpp` centralizes the version string; Makefile passes `-DGIT_HASH` automatically.
- **Linker (ln45)**:
    - **`-M <file>` — Linker map file**: Writes a detailed map file after linking, showing merged segment layout (address ranges and sizes), per-object segment contributions (which file contributes which address range), and all resolved symbols sorted by address with source file and weak/strong annotations.
- **Utilities**:
    - **`objdump45` — Object File Inspector & Disassembler**: Displays file headers (`-f`), section headers (`-h`), symbol tables (`-t`), relocation entries (`-r`), hex dumps (`-s`), and full 45GS02 disassembly (`-d`) from `.o45` and `.o65` object files. Also supports `.prg` files (auto-detects 2-byte load address) and raw `.bin` files (with `-b ADDR` for base address). Disassembly features symbolic labels at export addresses, branch/call target annotations with symbol names, and support for all 45GS02 addressing modes including `($nn,SP),Y`, `[zp],Z`, 16-bit branches, `PHW #imm16`, and `RTS #n`. Flags can be combined (`-fdt`); `-a` shows all. Built from a reverse lookup of the assembler's opcode database.
- **Testing**:
    - Added `test_objdump45.sh` — 113 assertions validating all `objdump45` display modes: version/help output, error handling (missing files, bad format, no flags), file header fields, section headers, symbol table (imports, exports, weak symbols, type letters), relocation entries, hex dump contents, disassembly (mnemonics, operand formatting, all addressing modes), branch target annotations, symbol labels, combined flags, multi-file output, PRG disassembly (auto-detected load address, `-b` override, hex dump), raw `.bin` disassembly (with `-b` base address, default base), and BASIC upstart PRG handling. Integrated into `make test` and available standalone via `make test-objdump45`.
- **Assembler (ca45)**:
    - **`mul.s16` / `div.s16`** — Signed 16-bit multiply and divide. Wraps the MEGA65 hardware math unit ($D770+/$D760+) with automatic sign correction: saves sign XOR, takes absolute values, performs unsigned operation, negates result if needed. Uses $D76E as sign scratch byte.
    - **`mod.16`** — Unsigned 16-bit modulo. Performs `div.16` then reads the hardware remainder registers ($D770/$D771).
    - **`mod.s16`** — Signed 16-bit modulo. Sign of result follows the dividend (C99 semantics).
- **Testing**:
    - Promoted 19 tests to the mmemu execution-validation suite: `test_ptr_arith`, `test_ptr_ptr`, `test_complex_math`, `test_struct`, `test_opt_struct`, `test_large_struct`, `test_anon_struct`, `test_union`, `test_global_vars`, `test_global_res`, `test_switch_continue`, `test_goto_sizeof`, `test_signed_cc`, `test_sub`, `test_struct_param`, `test_typedef`, `test_generic`, `test_strength_reduction`, `test_volatile`. Total mmemu-validated tests: 47 (up from 28).
    - Added `test_ptr_precedence.c` — validates pointer operator precedence and indirect increment/decrement: `(*p)++`, `++*p`, `(*p)--`, `--*p`, `*p++`, `arr[i]++`, and `char*` variants (14 test cases, mmemu-validated).

### Fixed
- **Compiler (cc45)**:
    - **Indirect increment/decrement**: `++`/`--` on dereferenced pointers (`(*p)++`, `++*p`), array elements (`arr[i]++`), and arrow-accessed members (`p->field++`) now correctly emit load-modify-store sequences through the pointer. Previously, the CodeGenerator's fallback path for non-variable lvalue operands evaluated the expression but discarded the increment/decrement, producing no side effect.
    - **Signed right-shift**: `>>` on signed types now emits `asr.16` (arithmetic shift right, preserving sign bit) instead of `lsr.16` (logical shift right). Affects four code paths: constant-count shifts, dynamic-count shifts in `emitOperation()`, and dynamic-count shifts in `BinaryOperation` visitor.
    - **Signed multiply/divide/modulo**: The compiler now emits `mul.s16`, `div.s16`, `mod.s16` for signed operands and `mod.16` for unsigned modulo (replacing direct `$D770`/`$D771` hardware register reads). Applies in `emitOperation()`, constant-literal paths, and general `BinaryOperation` visitor.
    - **Power-of-2 division optimization**: The shift-right optimization (`/ 4` → `lsr.16` × 2) is now skipped for signed types, which require proper truncation-toward-zero semantics. Signed divisions fall through to `div.s16`.

---

## 2026-04-27 (released in 0.99.dev)

### Added
- **Compiler (cc45)**:
    - **Relocatable object mode (`-c`)**: `cc45 -c input.c -o output.o45` compiles C to a `.o45` relocatable object file. The CodeGenerator auto-emits `.global` for defined functions and global variables, `.extern` for called-but-not-defined functions. Skips the `.org $2000` and startup stub in reloc mode. The `-o` flag controls the final `.o45` name; intermediate `.s45` file is generated automatically.
    - **`#pragma weak`**: Marks the next function or global variable as a weak export. The preprocessor converts `#pragma weak` to an internal `.weak_next` marker; the CodeGenerator emits `.weak` instead of `.global`. Weak symbols can be overridden by strong definitions at link time.
    - **Frame-pointer-relative parameter access**: Function parameters are now accessed via a saved frame pointer using the 45GS02's native `($nn,SP),Y` addressing mode (opcodes $E2/$82). The `proc` prologue saves SP as a 16-bit LE pointer on the stack (`TSX; LDA #$01; PHA; PHX`). Parameters get fixed Y offsets that never change as locals are pushed, eliminating the need for `.var` offset bumping on parameters.
    - Added `_fp` assembler variable that tracks the frame pointer's stack position, automatically adjusted by `.var` as locals are declared.
    - Added `test_many_params_locals.c` — validates functions with >2 parameters (up to 5) and >2 local variables (up to 6), including mixed char/int params, nested multi-param calls, and computed expression arguments (10 test cases).
    - Added `test_16bit_stack.s45` — validates 16-bit stack pointer relocation via `TYS`/`TSY` with push/pull verification on page $40.
- **Assembler (ca45)**:
    - Added `BASE_PAGE_INDIRECT_SP_Y` to `emitInstruction` (text and binary modes) and `calculateInstructionSize` — the `($nn,SP),Y` addressing mode was previously missing from the instruction encoder.
    - Added `lda_frame`/`sta_frame` methods to `M65Emitter` for frame-pointer-relative memory access.
    - Added `FrameAccessInfo` / `resolveFrameAccess()` helper to `AssemblerParser` for detecting frame-relative symbols.
    - **Relocatable object mode (`-c`)**: New `-c` flag produces `.o45` relocatable object files instead of flat binaries. Extracts per-segment bodies, generates `R_WORD` relocation entries for external and cross-segment references, builds import/export symbol tables from `.global`/`.extern` directives. Default output filename is `out.o45`.
    - **`.global` directive**: Marks symbols for export in `.o45` output.
    - **`.extern` directive**: Declares imported symbols (resolved by linker). Creates placeholder symbols with value 0 and assigns zero-based import indices for relocation entries.
    - **`.weak` directive**: Marks symbols as weak exports. Weak symbols use the high bit of the export segment byte (`O45_EXPORT_WEAK = 0x80`). The linker resolves strong-over-weak: two strong = error, strong+weak = strong wins, weak+weak = first wins.
- **Linker infrastructure (`.o45` format)**:
    - `O45Types.hpp` — format constants, enums (`O45Segment`, `O45RelocType`), mode bits, CPU IDs, and helper functions.
    - `O45Writer` — produces complete `.o45` files (header, options, segment bodies, relocation tables, symbol tables).
    - `O45RelocEncoder` — encodes high-level relocation entries into `.o65`/`.o45` delta-offset byte streams.
    - `O45SymbolTable` — manages imports/exports with deduplication, validation, and `applyTo(writer)`.
    - `O45Emitter` — bridge between the assembler and `.o45` format: extracts segments, scans for relocations, packages output.
    - `O45Reader` — parses `.o45` and `.o65` files back into structured data (header, options, segments, relocations, symbol tables). Supports both 16-bit and 32-bit formats.
    - `O45Linker` — links multiple `.o45` objects: segment merging, symbol resolution (with duplicate/undefined detection), relocation decoding and patching (all types: WORD, LOW, HIGH, LINEAR24, LINEAR32, SEGADR), flat binary or PRG output.
    - `O45RelocDecoder` — decodes delta-offset relocation byte streams back into high-level `O45Reloc` entries (inverse of `O45RelocEncoder`).
- **Utilities**:
    - **`ln45` — Linker**: Links multiple `.o45` relocatable objects into a flat binary or PRG. Merges text/data/bss/zp segments, resolves imports against exports, applies relocations. Supports library archives (`.lib`) with selective linking — only members needed to resolve undefined symbols are pulled in, with iterative chain resolution. Flags: `-t`/`-d`/`-b`/`-z` (segment base addresses), `-prg` (PRG output with load header), `-basic` (PRG with BASIC `SYS` stub at `$0801` for auto-run on MEGA65/C64), `-l` (link against library), `-m` (print symbol map).
    - **`ar45` — Archiver**: Creates and manages `.lib` archive files containing `.o45` object members. Commands: `c` (create), `t` (list), `x` (extract), `s` (symbol index), `a` (add members), `d` (delete members). Automatically builds a global symbol index by scanning each member's exports.
    - **`nm45` — Symbol Lister**: Lists exported/imported symbols in `.o45` and `.o65` object files. Traditional `nm` output format: `offset type name` (U=undefined, T=text, D=data, B=bss, Z=zp). Flags: `-u` (undefined only), `-g` (exported only), `-n` (sort by address), `-r` (reverse sort), `-p` (no sort), `-A`/`-o` (prepend filename for grep-friendly output). Multi-file listing.
- **Testing**:
    - Added `test_many_params_locals` to both `test_compiler.sh` and `test_mmemu.sh` validation suites.
    - Added 16-bit stack pointer test to `test_mmemu.sh` — verifies TYS/TSY and push/pull on a relocated stack page.
    - Added `test_global_extern.s45` to assembler test suite — validates `.global`/`.extern` directive parsing.
    - Added `test_o45` unit test binary (217 assertions) — validates `.o45` header, segment bodies, relocation encoding, symbol tables, option headers, and segment mapping.

### Changed
- **Compiler (cc45)**:
    - **Symbol naming convention (C linkage)**: Global variables changed from `_g_` prefix to `_` (single underscore). Functions changed from bare names to `_` prefix (e.g., `main` -> `_main`). This follows the traditional C linkage convention for cross-toolchain compatibility (cc65, etc.). Parameters (`_p_`) and locals (`_l_`) are unchanged. The `isGlobal` detection now uses `globalVariableTypes.count(rName)` instead of prefix matching.
    - Parameters (`_p_` variables) are no longer added to `currentVars` and no longer receive `.var` offset bumps when locals are declared.
    - Return cleanup now pops 2 additional bytes for the saved frame pointer.
- **Assembler (ca45)**:
    - `proc` now emits 5 bytes of frame pointer save code (previously 0).
    - `endproc` emits 2 PLA instructions for frame pointer cleanup before RTS.
    - Size adjustment pass updated to use new `proc` (5 bytes) and `endproc` (3-4 bytes) sizes.
    - All simulated stack-access opcodes (`lda.sp`, `sta.sp`, `ldax`, `stax`, `phw.sp`, `ptrstack`, stack inc/dec, `neg.16`/`not.16`/`abs.16` on stack) now check for frame-relative symbols and use `($nn,SP),Y` addressing when appropriate.
    - `VariableNode::emit` in expression evaluator updated for frame-relative variables.
    - `pass2()` now updates segment `pc` fields at the end of each iteration, making segment sizes available to the `.o45` emitter after assembly.

### Fixed
- **Compiler (cc45)**:
    - **Explicit cast expressions**: Support for C-style cast syntax `(type)expr` including `int`, `char`, `void`, `struct`, `union`, `enum`, `signed`/`unsigned`, typedef aliases, and pointer casts. Casts are parsed in `parseUnary()` at the correct precedence level, with constant folding support (e.g., `(char)0x1FF` folds to `0xFF` at compile time).
    - **Implicit narrowing warnings**: The compiler now emits warnings to stderr when implicit conversions lose data — e.g., assigning an `int` to a `char` variable, or a pointer to a `char`. Explicit casts suppress the warning. Warnings also detect constant overflow (e.g., assigning `500` to a `char`).
    - Added `test_struct_param.c` — validates struct pointer parameters with the arrow operator (`p->member`), including nested structs.
    - Added `test_inline_asm.c` — validates inline assembly (`__asm__()`) accessing parameters (`_p_`), locals (`_l_`), and globals (`_`) with mmemu emulator validation.
- **Testing**:
    - Added `test_cast.c` — validates explicit cast expressions: int-to-char narrowing, char-to-int widening, literal casts, nested casts, pointer-to-int casts, and casts in arithmetic expressions (10 test cases).
    - Added `test_narrowing_warn.c` — validates implicit narrowing warning output: 3 expected warnings (int-to-char declaration, int-to-char assignment, pointer-to-char) and 4 expected non-warnings (explicit cast, widening, same-size).
    - Added `test_inline_asm` to `test_mmemu.sh` — validates inline asm variable access (int params, char params, global stores, local read/write) via memory inspection at `$4000`.

### Fixed
- **Compiler (cc45)**:
    - **Arrow operator on struct pointer parameters**: `getExprType()` now checks `_p_` (parameter) prefix before `_l_` (local) in `variableTypes`, matching `resolveVarName()` lookup order. Previously, struct pointer parameters resolved to `int` instead of their declared struct type.
    - **`proc` instruction missing parameter declarations**: Merged parameter declarations (`W#`/`B#`) onto the `proc` instruction line so the assembler creates parameter symbols with correct stack offsets. Previously, parameters were only listed on the no-op `.proc` directive, leaving symbols undefined (offset 0) for functions without local variables.
- **Assembler (ca45)**:
    - **`lda.sp` / `sta.sp` pass-2 code generation**: Added missing `LDA_STACK` and `STA_STACK` dispatch entries in `AssemblerGenerator.cpp`. These simulated opcodes were correctly sized in pass 1 but emitted zero bytes (BRK) during code generation.
    - **`.var` assignment double-evaluation**: Removed the `.var` ASSIGN re-evaluation from the pass-2 generator. Self-referencing expressions like `.var _p_val = _p_val + 2` were evaluated both during parsing and generation, applying the adjustment twice. The parse-time value is now final.

---

## 2026-04-26 (released in 0.99.dev)

### Added
- **Compiler (cc45)**:
    - Added `-O0` flag to disable all optimizations (constant folding, propagation, dead variable elimination).
    - Added startup code generation: `jsr main; _halt: bra _halt` when a `main` function is present.
    - Added callee local variable cleanup before function return.
    - Added caller argument cleanup after function calls.
    - Added dead store elimination to ConstantFolder — consecutive constant stores to the same variable are collapsed to the final value.
- **Assembler (ca45)**:
    - Added `RTN` to the instruction lexer (previously silently skipped).
    - Added error reporting for unknown instructions during assembly, with output suppression on errors.
    - Added try/catch around instruction parsing to convert parse failures into error messages.
    - Added `*` (current PC) support in expressions (e.g., `bra *+4`, `lda *-2`).
    - Added `TSY` and `TYS` methods to M65Emitter.
    - Added `lda.sp` / `sta.sp` simulated opcodes for 8-bit stack-relative access (expands to `TSX; LDA/STA $0101+offset,X`).
    - Added `phw.sp` simulated opcode for pushing a 16-bit stack-relative variable onto the stack.
    - Added width-suffixed `mul.8`/`.16`/`.24`/`.32` and `div.8`/`.16`/`.24`/`.32` to the instruction lexer.
- **Testing**:
    - Added comprehensive control flow test (`test_mmemu_control.c`) covering if/else, while, do-while, for with break/continue, switch with fallthrough, and ternary operators.
    - Added simple compiler test (`mmemu_compiler_simple.c`).
    - Added `src/test/test_mmemu.sh` and `src/test-resources/test_mmemu_hello.s45` for automated validation using `mmemu-cli`.

### Fixed
- **Assembler (ca45)**:
    - **Opcode database**: Corrected `STA` ($82) and `LDA` ($E2) stack-relative entries from `STACK_RELATIVE` (direct) to `BASE_PAGE_INDIRECT_SP_Y` (indirect, matching actual 45GS02 hardware). Removed duplicate `STACK_RELATIVE` entries that shadowed `BASE_PAGE_INDIRECT_Z` opcodes.
    - **Stack access synthesis**: Rewrote `lda_stack`/`sta_stack`/`stz_stack` to use `TSX` + absolute,X indexed addressing (e.g., `TSX; STA $0103,X`) since the 45GS02 has no native direct stack-relative mode. Previous opcodes ($82/$E2) are indirect and were treated as NOPs by the emulator.
    - **Simulated op immediate detection**: Fixed `add.16`, `cmp.16`, `cmp.s16`, `and.16`/`ora.16`/`eor.16`, and `ldw` to correctly distinguish `#immediate` operands from memory address operands. Previously, bare numeric operands like `$02` were incorrectly treated as immediates via `isConstant()`.
    - **CMP16/CMP_S16 expression parsing**: Fixed `#` token not being skipped before expression parsing, causing null AST and zero-length instruction emission.
    - **BRA text output**: Fixed relative branch offset in TEXT mode — the emitter now correctly converts branch offsets to target addresses (adding instruction size) for `*+N` syntax.
    - **Branch target evaluation**: Changed branch target resolution in the generator from `resolveSymbol` (string lookup) to `evaluateExpressionAt` (full expression evaluation), enabling `*+N` and computed targets.
    - **Segment PC tracking**: Fixed pass2 segment PC initialization to use sentinel values, preventing data segment labels from resolving to address $0000.
    - **STAX/LDAX stack simulated ops**: Replaced `PHA`/`PLA` sequences (which shift SP and corrupt TSX-based offsets) with ZP $00 temp storage for preserving register values during multi-byte stack access.
- **Compiler (cc45)**:
    - **ZP temp clobber across function calls**: Reordered evaluation in simple and compound assignment paths to evaluate the RHS first and push to the hardware stack before computing the destination address into ZP. Prevents callee functions from clobbering ZP temporaries.
    - **Dead variable elimination removing live variables**: Fixed `VariableUseChecker` to count assignment targets as uses, preventing variable declarations from being eliminated while dead stores still reference them.
    - **Global struct member access with `, s` suffix**: Fixed MemberAccess visitor that unconditionally appended stack-relative suffix to global variable member loads.
    - **8-bit local variable access**: Changed CodeGenerator to emit `lda.sp`/`sta.sp` simulated opcodes for char-sized local variable access instead of bare `lda`/`sta` with `, s` (which the 45GS02 doesn't support as a native addressing mode).
    - **Function argument passing**: Changed CodeGenerator to emit `phw.sp` instead of `phw.s` for pushing stack-relative variables as function arguments.
    - **ConstantFolder switch cases**: Clear `knownConstants` at each `case`/`default` label to prevent cross-case constant propagation (e.g., `result=20` from case 2 leaking into case 3's `result+5`).
    - **ConstantFolder switch exit**: Clear `knownConstants` after switch body to prevent stale pre-switch values from propagating.
    - **Register cache after stw**: Invalidate register cache after `stw` to global variables (the simulated op clobbers A with the high byte).
    - **emitAddress resultNeeded**: Set `resultNeeded=true` before visiting array base expression in `emitAddress`, preventing stale register values from being used for pointer-indexed accesses.
    - **Local variable stack offset**: Changed `.var` offset for new local variables from `size` to `0` (correct for `$0101+offset` convention where SP+1 = top of stack).

## 2026-04-23 (released in 0.99.dev)

### Added
- **Compiler (cc45)**:
    - Added support for **Compound Assignment Operators**: `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=`.
    - Added support for the **Modulo Operator** (`%`) for integer remainder.
    - Added support for **`for` loop declarations**: variables can now be declared in the initializer clause (e.g., `for (int i = 0; ...)`).
    - Implemented the **`typedef` keyword** for creating type aliases, including support for pointer and struct/union typedefs.
    - Added support for **`enum` types** and enumerator constants.
- **Assembler (ca45)**:
    - Added support for generating **`.prg` files**: If the output filename ends in `.prg`, a 2-byte load address header (inferred from the first `.org`) is prepended to the binary.
    - Improved **`.basicUpstart` directive**:
        - Automatically defaults to `.org $2001` if no start address is specified.
        - Fixed size at 12 bytes across all passes for more reliable label resolution.

### Fixed
- **Compiler (cc45)**:
    - Fixed a critical bug in `BinaryOperation` where operands were being reversed for non-commutative operators (subtraction, division, shifts).
    - Improved constant folding to be more robust across control flow (clearing constants when entering loops).
- **Assembler (ca45)**:
    - Standardized `.basicUpstart` size to 12 bytes to match the emitted code.

## 2026-04-18 (released in 0.99.dev)

### Added
- **Compiler (cc45)**:
    - Added support for the `volatile` keyword for variable declarations and function parameters. `volatile` variables are now explicitly prevented from being optimized away by dead store elimination.
    - Added `-E` flag to run only the preprocessor and output to `stdout` or a file specified by `-o`.
    - Improved multi-call support: if the binary is invoked as `cp45`, it automatically runs in preprocessing-only mode.
- **Preprocessor (cp45)**:
    - Added `bin/cp45` as a new build target (symlink to `cc45`).
    - Defaults to `stdout` output when running in standalone mode.
    - Added support for function-like and **variadic macros** (`__VA_ARGS__`).
    - Implemented **comma removal extension** (`##__VA_ARGS__`) for empty variadic arguments.
    - Added support for the **`_Pragma` operator**.
    - Implemented macro operators: `#` (stringification) and `##` (token pasting).
    - Added macro expansion support within `#include` directives.
    - Implemented header guard optimization via `#pragma once`.
    - Added support for `#if` and `#elif` expression evaluation, including `defined()`, arithmetic, and logical operators.
    - Added support for line continuation using the backslash (`\`) character.
    - Added support for standard predefined macros: `__STDC__`, `__STDC_VERSION__`, and `__STDC_HOSTED__`.
    - Added support for `#undef`, `#line`, `#error`, `#warning`, and `#pragma` directives.
    - Implemented expansion of standard predefined macros: `__FILE__`, `__LINE__`, `__DATE__`, and `__TIME__`.
- **Documentation**:
    - Renamed preprocessor documentation to `doc/bin/cp45.md` to align with toolchain naming conventions.
- **Assembler (ca45)**:
    - Implemented a suite of high-level simulated opcodes:
        - `ldax / lday / ldaz`: 16-bit word loads with support for immediate (`#`), stack-relative (`offset, s`), zero page, and absolute addressing.
        - `stax / stay / staz`: 16-bit word stores with support for stack-relative, zero page, and absolute addressing.
        - `phw`: 16-bit word push, now supports stack-relative `offset, s` using an optimized `tsx` sequence.
        - `add.16 / sub.16`: 16-bit addition/subtraction on the `.ax` register pair.
        - `and.16 / ora.16 / eor.16`: 16-bit bitwise logic on the `.ax` register pair.
        - `neg.16 / not.16`: 16-bit negation and bitwise NOT, now supports `.ax`, stack-relative, and memory operands.
        - `cpw`: 16-bit word comparison on the `.ax` register pair.
        - `branch.16`: High-level 16-bit zero-check branching (`beq`, `bne`).
        - `chkzero.8 / .16`: Truthiness check returning a boolean in `.a`.
        - `ptrstack`: Efficiently calculates and loads a stack variable address into `.ax`.
        - `ptrderef`: De-references a 16-bit pointer stored in Zero Page.
        - `ldw.f / stw.f / inc.f / dec.f`: Linear 28-bit memory access (using hardware `eom` prefixes).
        - `swap / zero`: Multi-register manipulation helpers.
    - Added `@` prefix for "don't care" labels to define local optimization windows.

### Changed
- **Compiler (cc45)**:
    - Updated all code generation to utilize the new simulated opcodes, resulting in significantly more compact assembly.
    - Implemented **Parameter Prefixing**: All function parameters are now prefixed with `_p_` to avoid collisions with CPU registers or flags.
    - Implemented **Local Variable Prefixing**: All local variables are now prefixed with `_l_`.
    - *Note*: Global variables were initially prefixed with `_g_`; later changed to `_` (single underscore, traditional C linkage convention).
    - Integrated `ldax #value` for more efficient 16-bit constant and string address loading.
    - Changed default `cc45.zeroPageAvail` to `9`.
- **Assembler (ca45)**:
    - Renamed legacy `ldw .ax` syntax to preferred `ldax` mnemonic.

### Optimized
- **Compiler (cc45)**:
    - **Strength Reduction**: Converts multiplication by a power of 2 into equivalent bit shifts (`ASL`, `LSR`), and modulus by a power of 2 into bitwise AND (`AND`).
    - **Constant Propagation**: Substitutes variables with known constant literal values into expressions, enabling further compile-time folding.
    - **Dead Variable Elimination**: Removes stack allocation and initialization for non-volatile local variables that are initialized with constants and not subsequently used.
    - **Constant Initialization**: Uses native `phw #value` for declaring local variables with constant initializers, saving 3 instructions and 3 bytes per declaration.
    - **Constant Assignment**: Optimized 16-bit constant assignments to stack variables to use a "lda twice" sequence, avoiding clobbering the `x` register and reducing code size.
    - **Zero Optimization**: Integrated `zero a, x` simulated opcode for more efficient handling of zero literals.
    - **Surgical Loading**: Improved `VariableReference` loading to surgically update only the required registers if part of the word is already in the correct state.
- **Assembler (ca45)**:
    - **Stack-relative Logic**: Extended `stz`, `stx`, and `sty` with `tsx` absolute indexed addressing simulations where native stack-relative variants are missing.
    - **Word Load Tracking**: Enhanced the optimizer to track register states across high-level word load/store operations.

## 2026-04-18 (released in 0.99.dev)

### Added
- **Compiler (cc45)**:
    - Added support for pointers to pointers (multiple levels of indirection).
    - Implemented dereference (`*`) and address-of (`&`) unary operators.
    - Updated assignment logic to support arbitrary targets (e.g., `*ptr = value`).
- **Assembler (ca45)**:
    - Added support for `FLAT_INDIRECT_Z` (`[zp],Z`) addressing mode for `ADC`, `AND`, `CMP`, `EOR`, `LDA`, `ORA`, `SBC`, and `STA`.
    - Added support for `IDENTIFIER = expression` equates in `pass1`.
    - Improved `ACCUMULATOR` mode detection to correctly distinguish between registers and labels.

### Fixed
- **Assembler (ca45)**:
    - Fixed branch instruction emission order (opcode now correctly precedes the relative offset).
    - Fixed `SEE` instruction opcode (corrected to `0x03`).
    - Fixed `BSR` 16-bit relative offset calculation.
    - Fixed `pass1` re-evaluation loop to correctly handle `org` and `* =` directives, ensuring accurate address calculation for subsequent labels.
    - Fixed object file mismatch issues by ensuring clean builds.
- **Compiler (cc45)**:
    - Fixed 16-bit pointer arithmetic scaling for `char` and `int` pointer types.
    - Improved hex formatting for ZP scratchpad addresses in generated assembly.

## 2026-04-14 (released in 0.99.dev)
...
### Added
- **Compiler (cc45)**:
    - Added support for `do-while` loops.
    - Added support for inline assembly using `asm("...")` or `__asm__("...")`.
    - Added support for `if` and `else` statements.
    - Added support for `while` and `for` loops.
    - Added support for the `char` (8-bit unsigned) type.
    - Implemented full set of comparison operators: `==`, `!=`, `<`, `>`, `<=`, `>=`.
    - Added automated regression testing suite in `src/test/`.
- **Assembler (ca45)**:
    - Added support for `.cpu _45gs02` directive.
    - Added support for `* = $addr` ORG syntax (KickAssembler compatibility).
    - Added support for `//` and `/* ... */` style comments.
    - Added tiered branch strategy: automatically selects between 8-bit and 16-bit relative branches.
    - Implemented dead code removal: strips instructions following `RTS`, `RTN`, or `RTI` within a procedure.
    - Added optimization for `RTN #0` to `RTS` (`0x60`).
    - Added support for 16-bit relative branch opcodes (LBEQ, LBNE, etc. on 45GS02).

### Changed
- **Assembler (ca45)**: Hex literals ($) and binary literals (%) now retain their prefixes in token values for improved parsing.
- **Types**: All basic types (`int`, `char`) are now treated as unsigned by default.
- **Arithmetic**: Improved 16-bit unsigned arithmetic (addition and subtraction) using carry flag sequences.
- **Code Generation**: Variable references and assignments now correctly handle 16-bit stack-relative offsets.
- **Project Structure**: 
    - Moved `test_compiler.sh` to `src/test/`.
    - Renamed `src/test/resources` to `src/test-resources`.
- **Build System**: Updated `Makefile` with improved `test` and `clean` targets.

### Optimized
- `+1` and `-1` operations now use `INC A`, `DEC A`, `INX`, `DEX` when appropriate.
- Function returns with no parameters now use a single-byte `RTS` instead of `RTN #0`.
