# cc45 Optimization Guide

This page describes what the toolchain actually optimizes today, which options
control it, and which documented-looking options have no effect. Everything
here was checked against the sources (`src/main/cc45_main.cpp`,
`CompilationPipeline`, `OptimizeStage`, `CodegenStage`, `IRBuilder`,
`IRCodeGen`, `AssemblerOptimizer`, `ca45_main.cpp`) and by compiling test files
with `./bin/cc45` (see [Checking it yourself](#checking-it-yourself)).

## Summary

- A C file goes through four places where code is improved:
  1. **cc45 front end / IR builder**: AST constant folding, function inlining,
     removal of unused `static` functions, devirtualization, SAC.
  2. **cc45 IR passes** (`src/main/IROptimizer.cpp`, run by `CodegenStage::optimizeIR`):
     purity inference, constant arguments, parameter narrowing, strength reduction, algebraic
     simplification, type narrowing, branch folding, CSE, loop-invariant code
     motion, loop strength reduction, copy propagation, address fusion,
     post-increment sinking, block reordering, then loop rotation in code
     generation. On from `-O1`; a second set (loop pointer bound, loop index
     fold, static inlining, scalar promotion, known bits, exit peeling, small
     loop unrolling, cold loop arms, …) from `-O2`, most of it off at `-Os`;
     full loop unrolling (and the AST's loop interchange) from `-O4`.
  3. **cc45 code generator** (`IRCodeGen`): instruction selection with built-in
     fusions/suppressions. Always on.
  4. **ca45 peephole optimizer** (`AssemblerOptimizer`): runs on the generated
     assembly when cc45 builds a `.o45` or `.prg`, at ca45's default level
     (`-Os` with cc45's `-Os`).
- Every optimization of the catalog (`src/main/OptimizationCatalog.cpp`) has a
  `-f<name>` / `-fno-<name>` switch, and the IR passes can be switched per
  function with `#pragma cc45 optimize(...)`. Names that are not implemented
  are accepted and ignored; `--future` warns about them
  (see [Optimization switches](#optimization-switches)).

## Where optimization happens

| Stage | What it does | Controlled by |
|---|---|---|
| Float scaling by a power of two (code generation, #1011) | `x * 2^k`, `x / 2^k` and `2^k * x` with a constant power of two (`\|k\| <= 127`) adjust `x`'s exponent: `lda #k` / `jsr __f32scale` (`lib/stdlib_asm/f32scale.s45`) instead of the ROM's multiply or divide, a few cycles instead of hundreds. Exact: zero stays zero, underflow is 0 and overflow the largest float with the sign kept, as `__float_mul` / `__float_div` give; the ROM's divide gives the same bytes, its multiply can be a unit high in the last byte (`3.14159 * 0.5`) | Always on |
| AST constant folding (`ConstantFolder`) | Folds constant sub-expressions (`2 * 4` → `8`), float ones too (#1002): `+ - * /` and the comparisons of two constants one of which is a float (an integer one converted), a cast of a float constant to a float type or to an integer one (truncated), a negated float constant: `(real)(1.0 / 4096.0)` is one constant, computed as a double, then the 5-byte float (as the ROM computes it at run time the last bit may differ). Variables are never replaced by their initial values | Always on, at every `-O` level (`constant-folding`) |
| Inlining (`IRBuilder`) | Expands calls to inline candidates at the call site | `-O2`+, `-finline-functions`, `-f[no-]inline-small-functions`, `inline`, attributes, size limit (below) |
| printf format strings (`IRBuilder::noteFormatNeeds`) | The formatter's integer digit hooks are linked only as the literal formats of `printf`-family calls need them (`%d` → 16-bit, `%ld` → 32-bit, a non-literal format → 32-bit, which serves both), through `.ref` from the calling function; see stdlib.md | Always on |
| `printf` of plain text (`IRBuilder::simplifyPrintfCall`) | A `printf("text")` statement without `%` becomes `puts("text")` (text ending in `\n`) or `putstr("text")`, so the formatter is not linked | Always on, when `<stdio.h>` declares the replacement and the unit does not define `printf` |
| `&&` / `\|\|` as a value (`IRBuilder::visit(BinaryOperation&)`) | The chain branches as an `if` condition does, and only its ends set the 0/1 result; a last operand that is a `_Bool` already (a variable, an element or member, a function or function pointer returning `_Bool`) is copied into the result on the path that reaches it instead of branched on to `1` / `0` (#932: `x && flag` 2 bytes smaller, `x && is_set(y)` 6). A comparison or a `!` last is still branched on (making its value is a branch anyway) | Always on |
| Unused static function removal (`IRBuilder::generate`) | Removes `static` functions that nothing in the file calls or takes the address of (repeats until stable, so chains go too). Non-static functions are always kept | Always on |
| Devirtualization (`IRBuilder::generate`) | A virtual call through a vtable slot that has only one implementation **among the vtables of this file** becomes a direct `CALL`; reports `note: devirtualized N virtual call(s)`. A subclass defined in another file that overrides the method is not seen, so its override is bypassed: use `-fno-devirtualization` in a file whose classes are extended elsewhere | On at every level; `-fno-devirtualization` |
| String builtins (`IRBuilder::foldStringCall`, #78) | `strlen`, `strcmp`, `strncmp` of string literals are constants (`strlen("hello")` is 5; `strcmp` the library's -1 / 0 / 1 of the bytes as stored, the encoding applied); `strcmp(x, "lit") == 0` / `!= 0` / `!strcmp(...)` / a condition, and `strncmp(x, "lit", n)` so used, are byte compares when `x` is a simple expression and at most 1 byte is compared (`strcmp(s, "") == 0` is `s[0] == 0`: each byte compared is 8 to 12 bytes of code, more for an array in a stack frame, the call about 20), at `-O3` and above at most 8 (for speed); at `-O3` and above, and at `-O2` (not `-Os`) for the MEGA65, `strcpy(d, "lit")` is `memcpy(d, "lit", length + 1)` (no test for the end, 8 bytes more a call; the MEGA65's DMA copy is about 4 times as fast for 31 bytes, and a program whose `strcpy` calls all go is smaller: dhrystone by 2 bytes, 8% faster; not at `-O2` for `--target=c64`, whose `memcpy` loop is no faster than `strcpy`'s, #1370). `stridx(s, "a", "b", ...)` (#79) with literal candidates is `__stridx_table(s, table)` (one data block, no variadic call), with a literal `s` the index; at `-O3` a trie of up to 6 nodes is inline compares (more: about 45 bytes a node, larger than the table). A literal reached through `const char s[] = "..."`, `const char *const p = "..."` or a local `const char *p = "..."` the function never changes counts. Not in a file that defines a function of that name | On at every level; `-fno-builtin` |
| IR passes (`IROptimizer.cpp`) | See [IR passes](#ir-passes) | `-O1`+; `-f[no-]<pass>`; `#pragma cc45 optimize(...)` |
| Parameter narrowing advisory | For `static` functions: `note: parameter N of 'f' could be 'unsigned char' (all call sites pass 0-255)` (or `unsigned int`). The note changes nothing; the `param-narrowing` IR pass narrows the parameters for which it pays ([IR passes](#ir-passes)) | Always on |
| Vector-extension unrolling | Element-wise vector operations are unrolled when the size estimate fits the limit, otherwise a loop is emitted | `-fmax-unroll-bytes=N` / `#pragma cc45 max_unroll_bytes(N)` |
| Loop unrolling (`IROptimizer.cpp`) | Counted `for` loops fully unrolled ([Loop unrolling](#loop-unrolling)) | `-O4`+, `-f[no-]loop-unrolling`, the same size limit; loops of at most 4 passes from `-O2` (`-floop-unroll-small`, not at `-Os`) |
| `repeat(N) { ... }` | Body is emitted N times | Always unrolled (language construct) |
| Static Allocation Convention (SAC) | Locals/params of functions on no call cycle (and most that only call themselves, #1013) in static BSS records instead of a stack frame | `-fstaticalloc` (default) / `-fno-staticalloc`; see `calling-conventions.md` |
| ZP calling convention | Parameters in ZP `$10-$2F` | `-fzpcall` (default) / `-fno-zpcall` |
| Code generation (`IRCodeGen`) | Add/sub straight into the destination when the operands and the result are in memory (ZP, static-allocation storage) or constants (`lda a; clc; adc b; sta d; …`, or `clc; ldq a; adcq b; stq d` for 32 bits), static-allocation variables used directly as operands (not copied to scratch first), loads through a pointer without stack shuffling (high byte first; `ldz #0; ldq (p),z` for a 32-bit load at offset 0), 32-bit stores of a value in memory through a pointer byte by byte, `p->f += v` / `p->f++` / `*p -= v` (a load, an add/sub of a constant or a variable in memory, and a store to the same address) done in place (`ldy #o; clc; lda (p),y; adc #c; sta (p),y; iny; …`, `inc a` for a byte), a load of a value right after it was stored is dropped (the registers still hold it; `ora #0`/`inx`+`dex` restores the flags before a branch that needs them; `CC45_NO_STORECACHE=1` turns it off), single-bit `AND` + branch → `BBS`/`BBR`, fused compare-and-branch, CONST suppression (also a constant used only as values stored through pointers or to globals: loaded as an immediate by the store), constant-address direct stores and loads (`*(volatile char *)0xD012` is `lda $D012`; four hex digits keep an address below `$100` absolute, not the program's base page), a value put together from bytes of others (`a | b << 8 | (long)c << 16`, with `ZEXT`/`SHL`/`SHR` by multiples of 8, byte masks and truncations in between) built byte by byte from where each byte lives (`ldx b; lda a`; the sources are kept live up to the `OR`; not when two sources' bytes overlap), a pointer `+ c` or copy used only as load/store addresses folded into them (`ldy #c; lda (p),y`), a byte cut from a variable (`*p = c` with `int c`, `g = (char)l`) stored from the variable's low byte, a byte variable or parameter (or a temporary in ZP with only `NOP`s up to the use) zero-extended for one 16-bit `ADD`/`SUB`/`AND`/`XOR` or comparison read where it lives, with 0 for its high byte (`lda x; clc; adc c; bcc *+3; inx`, `cpx #0; bne +; cmp c`, no 16-bit temporary), a value loaded from a global of the program (a byte, 16 or 32 bits; not on the base page, not a parameter's storage) whose one use follows with only register code between (an add/sub, a compare, a store of it, or for a byte a widening) read by that use where it is (`lda g` there, no temporary), `x = x ± 1` on a 16-bit or pointer variable in ZP as `inw`/`dew`, a 16-bit add/sub whose result goes to ZP or static storage computed into it (`clc; adc m; sta d; txa; adc m+1; sta d+1`, not ca45's `add.16` with `pha`/`pla`), an element of a global array read or written as `name+off,y` with no address built (`ldy i; lda name,y`; also `x[i]--`, `x[i] += c` and several accesses at one address): a byte element at a byte index of any array (the index in the base page; a byte widened only for the index is read as the byte), or elements of 1, 2 or 4 bytes of an array of at most 256 bytes (Y = index * size), a 16-bit element or pointer written from a constant or a value in the base page too (`lda v; sta name,y; lda v+1; sta name+1,y`), in the block of the element's address and in others when no write of the index reaches a use without computing the address again (`if (++pos[i] >= 80) pos[i] = -3; sum += pos[i];` has no pointer; #568), a byte through a pointer in the base page at a byte index likewise as `(p),y` (`ldy i; lda (p),y`: the pointer and the index unchanged up to the access; fused into the load or store, or not), an element address with a runtime index otherwise built straight into its destination (`clc; adc #<base; sta d; txa; adc #>base; sta d+1`), large stack frames pushed in a loop and dropped by setting SP, division and remainder as calls of the library's `__divs16` … `__modu32` (`lib/stdlib_asm/divmod.s45`: divisor in `__zp_scratch2`, dividend in A/X(/Y/Z); inline only without a library, `-S`), a signed multiply as the unsigned one (the low bits of a product do not depend on the signs), a signed `x < 0` / `x >= 0` as a test of the sign bit (`lda hi; eor #$80; asl a`, not `cmp.s16`), other signed 16-bit `<` / `>=` by subtraction (`cmp lo; txa; sbc hi; bvs *+4; eor #$80; asl a`: C = not less, 10 bytes instead of 13–19; `<=` / `>` against a constant as `<` / `>=` with the next one), multiplications outside loops as calls of `__mul16` / `__mul32` (an element address's index times its size too; inside loops inline; `-fmul-call` / `-Os` every one, `-fno-mul-call` none; a constant factor an immediate, not a register; a byte constant factor `ldy #c; jsr __mul16y`, 5 bytes), 5-byte floats read and written in place (a float constant's only definition as 5 bytes of data its uses read; a load of a global used once by the next float operation or store read there; a float result stored once right after it written there (also when used again further on in the block with no store or call between: read from there, a FOR's `NEXT`); a float result (also an int converted, `ITOF`) used once by the next float operation left in `__float_a` (its first operand, `FNEG`'s, or the value of a store through a pointer: stored from there) or copied straight into `__float_b` (its second), a runtime routine's result in `__float_a` stored or used as a first operand from there, a float read through a pointer and used once by the next float operation or store read straight into `__float_a` / `__float_b` / the variable, a float read or written through a pointer as one loop (`ldy #4; lda (p),y; sta d,y; dey; bpl`, 10 bytes; not five `ldy`/`lda`/`sta`, 25), and a 5-byte copy into a place that holds the value already left out, also into a block only the one before reaches, #485 (`CC45_NO_F32EQ=1` keeps them): `planF32Aliases`, `emitF32CopyAbs`; a float comparison whose value (not a branch) is the next comparison with a constant, A = 0/1 from one call, `jsr __float_eq` … `__float_ge` (`__ffast_*`), when the file has two or more of that kind: `findFcmpBools`), per-function `.reg_clobbers`/`.flag_clobbers`/`leaf` metadata, and stores to vreg pool registers (`$30`–`$7F`) that nothing in the function reads are left out (a temporary stored although every use took it from A/X, or stored again further on before a read, a call between; a copy loop's `$30,x` reaches the bytes its `.bpindex` names; not in functions with inline asm, that index a pool register otherwise or take its address (`lda $30,x`, `#$30`: a float copied byte by byte), or in files with nested functions; `CC45_NO_POOL_PRUNE=1` keeps them) | Always on, not tied to `-O` |
| Assembler peephole (`ca45`) | Branch inversion, JMP→BRA, redundant loads, tail calls, … (table below) | ca45 `-O`/`-P` options; from cc45, six of them through `-f[no-]<name>` |

From `-O4`, counted `for` loops are unrolled and suitable nests interchanged
(from `-O2`, those of at most 4 passes);
LICM hoists invariant computations out of loops from `-O1`. The "loop optimization",
"inlining" and "dead code" steps in `OptimizeStage` and `CodegenStage`
(`performLoopOptimizations`, `applyInlining`, `eliminateDeadCode`) only count
functions and print messages with `-vv`; they change nothing. The
"cross-module optimization" steps (`performCrossModuleOptimization`,
`applyIPOSpecialization`) are no longer called: their code is in
`lib45-phases.a` ([cross-module-optimization.md](cross-module-optimization.md)).

## IR passes

`CodegenStage::optimizeIR` runs these after IR generation, in this order, on
every function for which the pass is on (`-O1` and up, unless switched off).
`-Roptir` reports each change on stderr as `[tag] function (file:line): …`.

| Pass (`-f` name) | Tag | What it does |
|---|---|---|
| `ipa-pure-const` | `purity` | Runs first: a function of the module that reads only its parameters and own variables, writes only its own variables, has no loops or recursion and calls only `const` / `__pure` functions (declared, or inferred: a fixed point) is `const` (pure when it calls pure ones), as if declared so; the passes below then merge, drop and hoist its calls. It never reads memory itself (the IR does not mark `volatile` loads) |
| `loop-unrolling` (from `-O4`) | `unroll` | See [Loop unrolling](#loop-unrolling). Runs first, so the other passes fold its constants |
| `const-args` | `constarg` | (#823) A parameter of a `static` function that is called only directly in its file (its address never taken), never assigned and never has its address taken, and that every call passes the same constant for (an integer, or a global's address: Dhrystone's `Proc_8(Arr_1_Glob, Arr_2_Glob, …)`) is that constant in the function's body: a `const` / `addr_global` at its entry, which the passes below fold (`addr_elem` of a global and a constant index, the arithmetic on it). The calls still pass the argument. Runs before `param-narrowing` |
| `param-narrowing` | `param` | An `int` parameter of a `static` function that is called only directly in its file, never assigned and never has its address taken, and that every call passes a value of 0-255 (a constant, an `unsigned char`, `x & 0xFF`, `x % 256`), becomes a byte: each call passes the byte, each use in the function reads the parameter zero-extended. Only when every use costs nothing that way: a byte use (a truncation to 8 bits), or a 16-bit `ADD`/`SUB`/`AND`/`XOR` or comparison (not signed `<=` / `>`), which the code generator computes from the byte where it lives; a parameter that is multiplied, divided, shifted, stored, returned or passed on keeps its type. Repeats while narrowing a function makes more arguments fit (up to 8 rounds) |
| `assume-facts` | `assume` | `__assume(e)`'s facts (#768): where a variable's interval is in force (from the `assume` instruction until the variable is next written; at a join, the widest of the ways in; none after inline assembly or for a variable whose address is taken), a value defined once that copies or extends it gets the interval's top bits known 0 (`Function::assumedZero`, which `KnownBits` starts from), and a 16-bit (32-bit) variable whose values fit a byte (16 bits) is read as `zext(trunc v)` in arithmetic, comparisons and `ADDR_ELEM` indexes (a byte variable as an index: `zext v`, which carries the bits); runs before strength reduction and type narrowing. The code generator uses the bits: an element indexed with Y when the index times the element size stays within 256 bytes, a shift or add whose result fits a byte done in one, a comparison of two values whose high bytes are 0 on the low bytes. `markLoopBounds` counts a loop whose bound or start has a fact (at each end of the interval, the most; not exact), at every level. `runPasses` removes the `assume` instructions at its end |
| `strength-reduction` | `strength` | `x * 2^n` → shift, unsigned `x / 2^n` → shift, unsigned `x % 2^n` → `AND`, `x * 1` → copy; signed `x / 2^n` → `(x + b) >>a n` and `x % 2^n` → `x - ((x + b) & -2^n)` with the bias `b = (x >>a (w-1)) & (2^n - 1)` (C rounds toward zero); it runs again after the other passes (a promoted `char` divisor is a constant only then) |
| `algebraic-simplify` | `algebraic` | `x + 0`, `x - 0`, `x * 1`, `x | 0`, `x ^ 0`, `x << 0`, `x & -1` → `x`; `x * 0`, `x & 0` → 0; `x - x` → 0; an element address with a constant index on a global or pointer base → base + constant; an operation on two constants (also a variable assigned a constant once: `c + 1` with `c = (char *)0x110C`) → the constant, for a vreg with one definition; and (#823, before `cse`) such a variable -- assigned one constant in the entry block before any read, not `volatile`, its address not taken, no inline asm -- is that constant wherever it is read (each read a constant temp) and is no longer stored: `l = v + 5` with `v` a constant argument (`CC45_NO_CONST_VARS=1` turns it off) A long built from bytes, `t = zext(b3) << 24 \| … \| zext(b0)` (a byte left out: 0), stored in a local and read back in its block as `(u8)t` / `(u8)(t >> 8k)`: each read is the byte itself (tag `longbytes`), and the store, the ORs and the shifts go when the local is read nowhere else (the harness's `t_stop`: 128 → 102 bytes). A byte value computed early and stored once later in its block (`~al`) is computed just before the store, where nothing between writes what it reads: `lda al / eor #$FF / sta`, no temporary. |
| `type-narrowing` | `narrow` | An `ADD`/`SUB`/`NEG`/`MUL`/`AND`/`OR`/`XOR`/`SHL`/`NOT` whose result is only used through a truncation to 8 bits, or by 8-bit operations whose low byte depends only on their operands' (`ADD`/`SUB`/`MUL`/`AND`/`OR`/`XOR`/`NOT`/`NEG`/`SHL`, a copy), is computed in 8 bits, and so is `x >> n` of a zero-extended byte (#342: `(char)(v << 4 \| v >> 4)`); repeated until nothing more narrows; a vreg of several definitions (a `?:` result) is narrowed as a whole when each definition can be, a copy of a constant among them (#567: `x > 100 ? 100 : (unsigned char)x` returned as a byte) (a result used wider, such as a char difference compared as an int, keeps 16 bits). **Demanded bits** (#547): the bits of each temporary its uses need are followed backwards (a byte use: the low byte; `& m`: m's; `x >> k`: k higher; `x << k`: k lower; `+ - *`: every bit up to the highest needed; `\| ^ ~`: the same bits; anything else: all), so `x >> k` whose needed bits lie in x's low byte is a byte shift and what feeds it narrows too: `(char)(((tick + (x >> 2) * 13 + (y >> 1) * 7) >> 3) & 1)` is all 8-bit, 79 → 44 bytes. It runs again after copy propagation; its operands zero- or sign-extended from a byte in the same block read the byte itself, when nothing in between can change it, so the extensions go. Forward: a `ZEXT`, `SEXT` or `TRUNC` of a constant becomes a constant of the new width (so a constant argument, `f('d', 'l', n)`, is an immediate stored straight into the parameter block); `AND`/`OR`/`XOR` and comparisons of zero-extended bytes (or a byte and a constant that fits) are done in 8 bits; a branch on a zero-extended byte tests the byte; a single-definition constant vreg becomes an immediate operand of `ADD`/`SUB`/`AND`/`OR`/`XOR`/shifts/comparisons. Unsigned comparisons with 0 or 1 become tests for zero (`x > 0`, `0 < x`, `x >= 1` → `x != 0`; `x <= 0`, `x < 1` → `x == 0`; `x >= 0` → 1, `x < 0` → 0), which codegen does with `lda`/`ora` and the Z flag. Ends by reducing the immediate operands of 8-bit `ADD`/`SUB`/`MUL`/`AND`/`OR`/`XOR` to their low byte (`p & ~0x80` is `and #127`, not `and #-129`) |
| `branch-folding` | `branch` | Removes instructions after a block's terminator, folds a comparison of two constants (a constant vreg defined once, or an immediate; at the first operand's width, signed or unsigned as the comparison) to a constant 0 / 1, folds branches on constants, threads jumps to blocks that only jump, removes unreachable blocks. A test whose outcome is known where it runs becomes a plain branch: an edge of `br_cond %v` to a block that only tests `%v` again goes straight to that test's target, and a forward dataflow carries `%v != 0` / `%v == 0` from the edges of a test of `%v` until `%v` is assigned (variables whose address is taken, and anything after inline asm, are never known): `if (!block && !len) … else if (!block \|\| …)` tests `block` once on each path |
| `cse` | `cse` | Within a block, a repeated pure expression reuses the earlier result (a constant operand compares by its value); a costly one (a multiply, a division, an element address, a call of a `__pure` / `const` function) computed in a block that dominates another is reused there too, when nothing on the paths between (nor the block, in a loop) changes its operands or, for a load or a pure call, writes memory. Cheap ones are not carried between blocks (measured on vim2 and the library, their longer life costs more than it saves), except into the right-hand side of `&&` / `||` and the block it guards (#551: `px + t >= 0 && px + t < 80` adds once; 62 → 46 bytes) and into an arm of `?:` entered only from its condition's block (#567: `col->goods[g] > 100 ? 100 : col->goods[g]` computes the address and loads the word once, 130 → 98 bytes; the arms of an `if` do not, the library measured 170 bytes larger with them); an operand compares by its value (#361) when it is a temp computed by cheap arithmetic (extensions, `+ - & | ^`, shifts) of values that never change in the function (constants, globals' addresses, variables never assigned whose address is not taken, parameters only read), so `&mons[m - 1]` in two blocks, each with its own `zext` and subtract of `m`, is one element address (the issue's function 69 → 48 bytes; the examples 290 bytes smaller with #356; test `test_cse_value_xemu.c`); an element address of a global array by a variable (`&units[u]`) that two or more blocks compute, none dominating another (the cases of a `switch`, the arms of an `if` / `else`), is computed once at the end of the block that dominates them all, before the compare its branch tests, when no write of the index reaches an arm from there (#566: a key dispatch whose three cases each start with `units[u]`, 184 → 137 bytes; not in functions with inline asm, a computed goto, `setjmp` or nested functions; test `test_hoist_addr_xemu.c`); copy propagation of temporaries. Forgets an expression when an operand is reassigned; on stores through pointers, calls and inline asm, those that read a variable whose address is taken (`&x`, an array or struct used through its address, `volatile`) -- every variable in a function with inline asm, `setjmp` or a computed goto, and in a file with nested functions (the static chain reaches the parent's variables); a variable whose address is never taken cannot change behind the code's back (library 3,890 bytes smaller in both conventions, the single-file examples 1,396; test `test_cse_slots_xemu.c`); a call of a `__pure` / `const` function with the arguments of an earlier one reuses its result (a pure one's only while nothing writes memory in between), and does not make the pass forget what it knows. Loads of globals (#320): a load from a global not declared `volatile` (its address `@g`, `addr_global @g`, an element of `@g`, or a pointer added to one of those, through temporaries defined once and pointer variables assigned once whose address is not taken, `col = &cols[c]`: #567) is reused by a later load of the same address until something may write that global: a store into the same global, a store through a pointer of unknown target, a call (not of a pure function), inline asm, or any instruction that is not known to leave memory alone; a store into another global or into a local leaves it; a load whose address the block stores to later (a read-modify-write: `x--`, `x += k`) loads afresh, so the update stays in place (`dec`). Across blocks too, from a dominating block, when nothing on the paths between writes that global or unknown memory (`?:` diamonds). Distinct objects do not overlap in C; a load through a pointer that is not known to point into a global, such as `*(volatile char *)0xD012`, is never reused. A struct with a `volatile` member (nested structs too, and a member of a `volatile` typedef's type) is taken as `volatile` as a whole (#825; before, the parser did not record a member's `volatile`, nor a typedef's); a member that is a pointer to `volatile` (`volatile char *reg`) leaves it plain, a `volatile` pointer (`char *volatile reg`) does not (#840; a pointer a typedef made counts as `volatile` when the typedef's type has `volatile` anywhere). pfest: 958 bytes smaller, vim2's code 446; test `test_load_reuse_xemu.c`. **`restrict` parameters** (#77): a `restrict` pointer parameter the function never assigns and whose address it never takes points to an object of its own: a load through it (or a pointer made from it: `p + k`, `&p[i]`) is reused until a store through it, through an unknown pointer, a call or asm, not across stores into globals or through other `restrict` pointers (and a load of a global survives a store through a `restrict` pointer); the parameter itself counts as unchanged by stores through pointers. Test `test_restrict_xemu.c` A load of a member of a local struct or array (through `&L + c`) is reused as one of a global is (#659), until a store into that local, a store through a pointer, a call or asm (which may write it once its address is known elsewhere), not for a `volatile` local (`CC45_NO_LOCAL_LOADS=1` turns it off). A block after an `if` starts with what the block before the `if` computed when no path through the `if` changes it; its own later stores and calls count only when it is in a loop (#659: every join was taken for a loop, so a call later in the block undid it; `CC45_OLD_JOIN_CARRY=1` restores that). Test `test_local_loads_xemu.c`. **Store to load** (#825): within a block, a load through a pointer of the address a store just wrote (the same address vreg, or the pointer variable a `deref` of it read) takes the stored value when nothing between may write memory (another store through a pointer, a call, asm; an assignment to a variable in no memory does not count), with the same type and width, and the value is still the one stored (a temp, or a variable not assigned since): `a[l + 1] = a[l]` right after `a[l] = w` stores `w`. Only through an address into an object that is not `volatile`: a pointer parameter or local declared `T *p` (`T` not `volatile`, nor a struct with a `volatile` member: `Function::plainPtrVregs`), a global or local not `volatile`, element addresses and pointer arithmetic on one; never through a cast constant, a pointer loaded from memory or a call's result (`*(volatile char *)0xD020` is read each time). `CC45_NO_STORE_FORWARD=1` turns it off. Test `test_store_forward_ptr_xemu.c`. **Element addresses a constant apart** (#824): within a block, `&B[x + c]` (a 16-bit index `x ± c`) with `&B[x + c']` computed, `B` not a global (a global's take the constant as their offset already, `foldElemIndexOffset`), is that address plus `(c - c') * size`, and a base that is a pointer made from another plus a constant counts as that one (`&b[l + 20][l]` is `&b[l][l] + 2000`, one multiply for the rows); each from the element computed in full, so every one is a constant from it, which its load or store takes as the `y` of `(p),y`. The issue's `p8`: 298 → 186 bytes (`CC45_NO_ELEM_OFFSETS=1` turns it off). An element address's size is part of its key (`p[i]` of a `char` and `((int *)p)[i]` were taken for one address). Test `test_elem_offset_ptr_xemu.c`. **Stores at global addresses** (#841, `forwardGlobalStores`, after `foldGlobalOffsetAccess`): within a block, a load of `g+o` (a global not `volatile`) of the width and type a store there wrote takes its value (the constant itself when it is one), across stores into other globals and other bytes of the same one, which at their folded addresses provably do not overlap; a store into overlapping bytes, through a pointer, a call, asm or anything not known to leave memory alone forgets them, as does the value's vreg defined again. The issue's `p8`: `b[l + 20][l] = a[l]` stores `#7` after the stores to `a[l + 30]` and `b[l][l]` (`CC45_NO_GLOBAL_FORWARD=1` turns it off). Test `test_store_forward_global_xemu.c`. A `__striped` array's element read again (same array, offset and index) is the earlier read when no store to the array, call, asm or write of the index lies between, in one block or along blocks of one predecessor each (`reuseStripedLoads`, #1272; `test_striped_xemu.c` case 12). |
| `loop-invariant-code-motion` | `licm` | Moves pure computations whose operands don't change in the loop to a pre-header. A variable whose address is taken counts as changed when the loop calls a function, stores through a pointer or contains asm; constants, global addresses (`&g + c`) and the zero extension of a variable or parameter stay where they are used, and so does an element address of a static array by a byte index that `name+off,y` reaches (a byte stride, or an array of at most 256 bytes, an `extern` one of a declared size too: #549) (they cost nothing there; hoisted, a 16-bit copy would be live across the loop); a call of a `const` function (or of a `__pure` one in a loop that writes no memory) with invariant arguments, from the loop's header only (it runs whenever the loop is entered); a load through a `restrict` parameter (#77) at an invariant address when the loop writes that parameter's object neither through it (or a pointer made from it) nor through an unknown pointer, and has no call or asm (stores into globals and through other `restrict` pointers do not count): `out[i] = in[i] * *k` loads `*k` once. Loads of globals are not hoisted. Under `-fstrict-aliasing` (#1345) a typed load (a non-volatile scalar of a class: short, int, long, a pointer, …) at an invariant address is hoisted from a loop whose every store through an address writes another class (stores carry the class of what they write, as loads do) and that has no call, inline asm, byte store or other write of memory: puff2's `h->count` in its decode loop. LICM and LSR run again after StaticInline, an inlined callee's call gone from the loop. **Scalar promotion** (#1128, after the hoisting, `optimizeLoopGlobals`, tag `licm`): a global that a loop both reads and writes, only by whole loads and stores of it (a 1-, 2- or 4-byte scalar, not volatile, `__far`, `__bank` or in a section), is kept in a temporary for the loop: loaded in the block before it, stored at the start of each block the loop leaves to. For a loop with no call, inline asm, return, or load or store through a near pointer, entered from one block that goes only to its header, whose exits are reached from the loop alone; stores through far pointers are taken not to reach the global (a far pointer at a variable's own bytes in bank 0). The issue's `span_ptr[0] = v; span_ptr[1] = v; span_ptr += 8` reads the far pointer from the base page instead of copying it in for each access. Test `test_loop_globals_xemu.c` A preheader (LICM's or LSR's) reading a local that the one block before it has just set to a constant reads the constant (tag `slotconst`): an inner loop's start `&B[k][j]` after `k = 0` is `&B[0][j]`, no multiply. |
| `loop-fill` | `loop-fill` | Before LSR (#1244): a `for` loop whose variable (8 or 16 bits, a local in no memory) runs over a known range of 16 values or more, stepped by 1, and whose body only stores one constant into `g[i]` of a global byte array of more than 256 bytes (not `volatile`; a smaller one is filled by `sta g,x`, which a `__budget` counts), is `memset(&g[first], c, count)` (the library's DMA fill) and the variable set to the value the loop leaves. Off at `-Os` (memset and the DMA job linked in), unless `-floop-fill`. Unlike `loop-idioms` (#323, off at every level), it takes the single byte array. Test `test_loop_fill_xemu.c` |
| `loop-pointer-bound` | `loop-pointer-bound` | Before LSR, from `-O2`, not at `-Os` (#1244): a loop of three blocks (test, body, step) whose 16-bit variable `k` (a local in no memory, not volatile, its address not taken) is read only as the index of one global array in the body (`g[k]`; 16-bit and wider elements too, #1272, in an array of more than 256 bytes, with a constant step), by its step `k += s` (`s` a constant or a value the loop does not set; `t = k; k = t + s` too) and by its test `k <= K` / `k < K` (`&g[K]` within `g`; `k < K` as `k <= K - 1` when `&g[K]` is its end), and after the loop only set before it is read (the next loop's variable too), steps a pointer `p = &g[k]` and tests `p <= &g[K]` at the bottom: no address made from `k` each pass, no `k` kept. On the way in, `k`'s own test (past `K`: no trips, so `&g + k` cannot wrap), then `p = &g[k]`, then `&g[K] + s` carrying past `$FFFF` (one add, its carry: code generation's `a + b < a`) runs the loop as written, which stays. The compare against `&g[K]` is `#>(g+K)` / `#<(g+K)` immediates, high bytes first. A counted loop (#1272: `k` set to a constant just before it, the only way in, a constant step, its trips known) needs none of that: `p` starts at `&g[first]` and is tested `!= &g[after the last]`, exact as the pointer wraps, and the loop as written goes; its `.loopbound` moves to the body. `-Roptir`: `[loop-pointer-bound]`. sieve's marking loop: 317,934 → 300,638 CIA ticks at -O2 (Oscar64 341,458); sort's fill loop (#1272). Tests `test_loop_ptr_bound_xemu.c`, `test_loop_ptr_wide_xemu.c` |
| `loop-strength-reduction` | `lsr` | After LICM: an element address `g[i]` whose element size is 1 or 2 (#1244, #1272: a 16-bit `i` into a global of more than 256 bytes, read through a pointer stepped by `inw`, twice for 2; a temporary base the loop does not change -- a pointer LICM hoisted, puff2's `h->count[len]` -- likewise, #1345; a smaller array is read as `g,x` / `g,y`; 2 only where the loop reaches the array by `i` alone: `a[j - 1]` beside `a[j]` shares one address computed each pass, `a[j]` at `+2`) or not a power of 2 (a row of a 2D array: `grid[r]`, 80 bytes) or a product `i * K` (K not a power of 2) in a loop where `i` changes only by `i = i ± c` becomes a new variable: set before the loop (the multiply there once, a constant when `i` was just set to one), stepped by `c * size` right after `i`'s update, read where the multiply was. `i` is a 16-bit variable whose address is never taken, or an `unsigned char` stepped by 1 whose loop is entered at its header only while `i < N` (it never wraps there); the base a global or a temporary the loop does not change (not a local variable: as an element address's base that can be the local array itself); not in functions with inline asm or nested functions. A byte `i` as an element's index itself counts as its extension (#548: `units[u].x` over an array of 24-byte structs). Where no path from the step reaches a use without passing the read, the uses read the variable itself (as a value: `p + 4`; a load through it keeps the read, which IRCodeGen folds into `(p),y`), and the step adds a byte constant in place (`adc; sta; bcc; inc`): the issue's loop 81 → 64 bytes, 11 a pass for the address. Tests `test_lsr_xemu.c`, `test_lsr_struct_xemu.c` |
| `loop-index-fold` | `loop-index-fold` | After LSR, from `-O2`, not at `-Os` (#1272): a pointer variable (a local in no memory, not volatile, its address not taken) that a loop changes only by `p = p + c` and reads only as `p[j]`, one `j` for every read (a local the loop does not set), and that is read nowhere else (set outside the loop only): `j`'s offset is added to `p` on each way into the loop and the reads are `p` itself. LSR's `&b[k][0]` read as `b[k][j]` in the `k` loop is `&b[0][j]` before it: no `j * 2` on every pass. Where `p` was just set to a global's element (`&b[0][0]`), the start is that element of `j`, the first store gone. When an enclosing loop runs only while `j < N` (its header's unsigned test against a constant) and nothing sets `j` on a path from that test to the loop's way in, and `(N - 1) * size` fits in a byte, the offset is a byte's shift (`lda j / asl`), with no carry into a high byte. `-Roptir`: `[loop-index-fold]`. matmul at -O2: 23,334 → 22,422 CIA ticks, 779 → 782 bytes. Tests `test_loop_index_fold_xemu.c`, `test_optimizations.sh` |
| `loop-count-down` | `loop-count-down` | After LSR and copy propagation (#1251): a `for` loop whose variable (8 or 16 bits, a local in no memory, not volatile) runs a known number of times, 2 or more (255 at most for a byte), and is read nowhere but its own test and step (not in the body, not after the loop) counts down to 0 and tests at the bottom: the start is the trip count, the test block keeps no test (it falls into the body), the step is `v = v - 1; v != 0` branching back to the body. `for (b = 0; b < 8; b++)` is `lda #8 / sta b` ... `dec b / bne`: no `lda b / cmp #8 / bcc`, no branch into the test, none back to it. The loop's `.loopbound` moves to the body with the trip count (the body is the header). `-Roptir`: `[loop-count-down]`. crc32's bit loop: with ca45's bit test then shift (below) 13,805 → 11,163 CIA ticks (Oscar64 12,045) |
| `copy-propagation` | `copy` | Replaces uses of a copy of a temporary by the original and removes the dead copies (temporaries defined once only; never variables). Backward: `%t = op …; %d = copy %t`, the copy right after and `%t` used only there, computes into `%d` (the arms of `x ? a - b : c` into the result, not into temporaries copied to it; not for extensions, which the code generator reads as their source byte) |
| `addr-elem-fusion` | `fusion` | An array element address used once, by the next 1/2-byte (or 4-byte load) access of an integer or pointer, is computed inside that load/store (no pointer temporary). After the passes, a load or store through `@g + c` is one at the absolute address `g+c` (`globaloff`); also (#823) through a temp holding a global's address (`addr_global @g`, a constant argument) and pointers made from it by adding constants (`&a[l] + 2` with `a` = `@A1`, `l` constant: `sta _A1+18`; `CC45_NO_GLOBAL_CHAIN=1` turns it off) |
| `post-increment-sink` | `postinc` | `*p++` / `*p--` on a pointer variable: the IR copies the old pointer to a temporary, updates `p`, then accesses through the copy. When nothing between the update and the last use of the copy reads or writes `p` (or calls, or is asm), the update moves after that use and the copy becomes `p + 0`, which the code generator folds into the access: `lda ($p),y` with `p` in ZP, then `inw $p` / `dew $p` for a step of 1. Runs after the other passes and after the leaf-function pointer allocation ([Pointers in zero page](#pointers-and-variables-in-zero-page-leaf-functions)). The same pass (tag `incdec`) updates other variables in place: `n--` (`%t = deref n; %u = sub %t, 1; store %u, n`) subtracts from `n` itself, and after `--n` (`%u = sub n, 1; store %u, n`) the uses of `%u` read `n` (until it is written again); the code generator then emits `inc`/`dec` (a byte), `inw`/`dew` (ZP), `inc`/`bne`/`inc` (static storage) or ca45's `inc.16f`/`dec.16f` (stack frame). Likewise a call's result stored into a variable of its type (`c = getc()`): its later uses read the variable, and the code generator stores it from A/X without a temporary. A counter tested before its update (#1128): `while (n--)` (`%t = deref n; %u = sub %t, 1; store %u, n; br_cond %t`, `%t` read by nothing else) branches on `n`, and the update moves to the start of the body and of the block after the loop (there only when something after the loop may read `n`; each reached from the test alone): `lda n` / `bne` and `dec n`, not the 11 bytes that kept the old value apart from the new one |
| `rotate-loops` | `rotate` | Loop rotation (#138): a `for` / `while` loop's test (one block, branching to the body after it and out of the loop: past the loop's last block, or to a block before the loop, an outer loop's test, #1251) moves after the loop's last block, which then falls into it; the block before the loop branches to the test once. The same code (the branch back becomes the entry's), one branch less an iteration. When the first test is known to pass (#1272: the variable it compares with a constant set to a constant on the way in, `for (i = 0; i < 4; i++)`), the block before falls into the body instead: no entry branch, the test run once less (its `.loopbound` moves to the body, one less; `forCounterMax` takes that entry for the `(p),y` fold). Not tried at `-O2` for a loop whose last block adds a constant of 2–255 to a 16-bit value in place (a pointer stepped by a row): unrotated, that add's `bcc` is the way round, one branch a pass; rotated, two (matmul: 944 CIA ticks more for 2 bytes) -- except in a function with a cycle budget (or a budget block), which counts the longest path: the carry's, a `bra` more a pass unrotated; ca45 starts the body with the registers the test left (see `RedundantLoad`). Runs in code generation, after `reorder-blocks`, and is kept only where it does not cost bytes: cc45 assembles the file both ways (two ca45 runs at once), keeps a function's rotation when its code is no larger, and the result when the file's code is no larger as a whole (its object is the output: a third run only when some functions keep it and others not). `-Roptir` reports `[rotate] f: kept (a -> b bytes)` / `undone`. `-frotate-loops` (or `#pragma cc45 optimize(rotate-loops)`) rotates without the check; `-Os` (and `-fno-rotate-loops`) not at all. Examples: kept in 136 functions, undone in 36; every example the same size or smaller (315 bytes over all), `run_bench.sh` 1.6% faster (772 → 760 ms), loops 3–7% |
| `reorder-blocks` | `reorder` | The blocks of the branch that `__unlikely` / `__likely` (or `__builtin_expect` with a constant) says is not expected to run (an `if`'s then branch, or its else after `__likely`) move after all the others, in their order; a block that fell into the next one first gets a branch to it. The code generator emits the epilogue (`@__return`, the frame cleanup, `rts`) between the expected blocks and the cold ones, so the expected path falls through into it. Runs last |

The full order (`ir::runPasses`; a pass that runs more than once is listed
each time): purity inference, loop unrolling, const-args, param-narrowing,
assume-facts, strength reduction, algebraic simplify, type narrowing, branch
folding, constant variables, CSE, divide/modulo sharing, LICM,
`AddrElemSplit`, CSE, scalar promotion of globals (`optimizeLoopGlobals`),
loop-fill, loop-pointer-bound, LSR, loop-index-fold, `StaticInline`, LICM,
LSR, `ScalarPromotion`, copy propagation, type narrowing, `KnownBits`, copy
propagation, loop-count-down, address fusion, `ExitPeel`, copy propagation,
strength reduction, algebraic simplify, `IncrementSink`. Then dead
temporaries, the leaf functions' pointers in ZP, post-increment sinking, the
global-offset folds, `LoadOpSink`, `ColdLoopArms`, block reordering; loop
rotation in code generation. The passes not in the table are described in the
list below it.

After the passes, pure instructions whose temporary result nothing uses are
removed (`removeDeadTemps`; part of dead-code elimination, always on), and
calls of `__pure` / `const` functions whose result is unused.

The code generator reads an element of a row reached through a pointer,
`p[k]` (`addr_elem p, k, size` used only by its loads and stores, size 1, 2
or 4), with Y = `k * size` (+ its constant offset): `lda k / asl / tay /
lda (p),y`, not the address added up in 16 bits. `k` is a byte `for`
counter whose test (`k < K` / `k <= K`, unsigned, `K` a constant) has
just passed (`ir::forCounterMax`: the body does not write `k` and nothing
enters it but the test; the increment reads `k`), so that the access's
last byte stays within `(p),255`; a pointer kept elsewhere is copied to
`__zp_scratch` first. matmul: 998 → 854 bytes, 37,013 → 28,365 CIA ticks
(with the passes above). Test `test_matmul_size_xemu.c`.

Two more forms of it (#1338):
- **A 2D element through a pointer**, `(*p)[j][i]` (`addr_elem (addr_elem p,
  j, row), i, size`, `row` a power of 2 that `size` divides): when both are
  byte `for` counters whose bounds keep the access within `(p),255`, each
  access sets `Y = (j * row/size + i) * size` in a byte (`lda j / asl / asl /
  clc / adc i / tay`) and the row's address is not computed.
- **A temporary base**: a row address that LICM hoisted before the inner
  loop (`addr_elem p, i, 4` in the preheader, `addr_elem row, j, 1` in the
  body) is used as `(row),y` when the allocator's live range for it covers
  every access. A temporary used in a loop keeps its place over the whole
  loop (`extendLiveRangesAcrossLoops`).

- **A counter times a power of two, a byte** (#1345): where a byte `for`
  counter's test keeps `k * 2^n` below 256 (`forCounterMax`), an
  `addr_elem base, k, 2^n` scales by `asl` only (`emitArrayElemAddr`), and
  AddrElemFusion's `narrowCounterShifts` makes `shl i16 (zext k), n` a byte
  `shl i8 k, n` zero-extended after, the byte itself a stride-1 element's
  index. AES's row `i * 4` and RoundKey index: aes256 22.59 → 20.96 s.
- **A byte load read in the op** (#1345, IRCodeGen's `planLoadOp`): a
  byte load whose one use is the xor / and / or / add right after it (NOPs
  between) is skipped, and the op emits `lda other / ldy #k / eor (p),y`.
  Only where the load would read `(p),y` with p in zero page and Y set
  without A (`loadOpAddr`): a pointer in zero page, a folded pointer + k, or
  one with a byte index in zero page (scale 1, no offset) -- not a constant
  address (`lda $D012`), an element of a global by Y, an `-finline-vars`
  site, or a local's address read directly (`localDirect_`); the pointer
  computed at run time (`ptrComputed`: a parameter, a variable, an add, an
  element address, a load, a call, a phi). The other operand a computed
  value: with a variable or a constant nothing is saved, and an
  `__inline_var` belongs in the op's immediate.
- **AES's xtime** (#1345, IRCodeGen's `planXtime`): `shl x, 1`, `asr x, 7`,
  `and _, K` (a copy of it allowed) and their `xor`, next to each other in
  a block with each value used once, are emitted at the xor as `lda x /
  asl / bcc / eor #K`; the other three are skipped (x is read where the xor
  is: nothing between writes it).

AES's SubBytes and AddRoundKey (c-bench-64's aes256) use these. On the MEGA65
at 1 MHz: 40.7 → 35.3 s and 7,516 → 7,469 bytes. On the C64: 46.6 → 40.2 s and
8,028 → 7,971 bytes. Test `test_yindex_2d_xemu.c`.

A byte's top bit times a constant (#1338: AES's `xtime`, `(x << 1) ^ (((x >>
7) & 1) * 0x1b)`): strength reduction makes `((x >> 7) & 1) * K` (or `(x >>
7) * K`) on a byte `(x >>a 7) & K`, since `x >> 7` is 0 or 1 and `x >>a 7` 0
or $FF; done in place when each step's result has that one use. The code
generator emits a signed byte's `>>a 7` as its sign mask (`cmp #$80 / lda #0
/ adc #$FF / eor #$FF`) instead of 7 `asr`s, so xtime is `asl` and the mask
`and #$1b`, `eor`: no multiply. With it as well, aes256: 32.0 s and 6,404
bytes on the MEGA65, 36.4 s and 6,906 bytes on the C64. Test `test_xtime_xemu.c`.

An element whose index is an invariant plus a variable (#1338: AES's
AddRoundKey, `RoundKey[round*16 + i*4 + j]`): `AddrElemSplit`, after LICM,
makes `addr_elem b, (x + j), s` in a loop where `b` and `x` do not change
and `j` does `addr_elem (addr_elem b, x, s), j, s`, the inner address put at
the end of the loop's preheader (exact: addresses wrap at 16 bits either
way). Innermost loops first, so the new address in an inner loop's preheader
is split again by the loop around it (`round*16` leaves both loops). A `j`
zero-extended from a byte (in the same block, not written between) is the
index itself, so the access is `(p),y` with `Y = j`. aes256: 36.4 → 30.9 s
on the C64, 32.0 → 26.9 s on the MEGA65, 13 bytes smaller. Test
`test_addr_split_xemu.c`.

c-bench-64 against Oscar64 (#1345):

- **ConstArgClone** (start of ConstArgs, `-fconst-arg-clone`, `-O2`, off at
  `-Os`): a function other files may call (so not specialized by ConstArgs),
  called in this file always with the same constant for a parameter, gets a
  static copy `f__<file>` (as a static of the file would be named) that the calls go to; ConstArgs then puts the constant
  in the copy. Only when the constant bounds a loop over a global byte array
  (the parameter, or a variable stored once from it, compared with what
  indexes the array): the copy is what LoopFill and LoopPointerBound need.
  The original stays (another file may call it). sieve: `sieve(SIZE)`.
- **LoopPointerBound** takes a bound that is a constant in a vreg as well as
  an immediate, and a while loop whose body ends in its step (`k += s`, no
  separate increment block) is given one, its tail split off. sieve on the
  MEGA65: 16.1 → 10.7 s (+379 bytes, the copy included).
- **Nested 4 x 4 loops unrolled** (`optimizeLoopUnroll`, #1345): an inner loop is found by a branch back, not by a `for_cond` label (unrolled, its `for_cond` is a plain branch), so the outer loop holding its copies is unrolled too; the size estimate counts each instruction's likely bytes, nothing for the counter's own arithmetic or an invariant address plus its constant, and -O2 gives loops of at most 4 passes four times the budget. `optimizeAddrElemConstIndex` takes an `x + c` shared by several elements, in rounds and again after LICM; ca45's SeqExtract keeps code under `..._u<k>` labels inline. AES's AddRoundKey and SubBytes: 16 accesses at `(p),y`, Y a constant.
- **A promoted field stored back inside a large inner loop**: scalar promotion's store-back for an inner loop that may read the field through another pointer goes before that read when the inner loop is large (cost ≥ 32, a long's operation 4, a shift by a variable 16 more), not at the inner loop's way in: a compare a pass and one store, nothing when the loop does not run (puff2's bit-buffer refill, #1345).
- **A long shifted left in place** (`findPoolTargets`, #1345): a leaf's
  `long` local in the register pool, `x <<= k` with `k` 1..3, is computed on
  its own bytes (`aslq x`, `emitQShiftInPlace`), as a right shift already was.
  crc32 on the MEGA65 4.73 → 3.67 s. Test `test_qshift_inplace_xemu.c`.
- **Ints shifted / stepped on their own bytes** (`findPoolTargets`, #1345):
  a leaf's `int` local, `x <<= k` with `k` 1..4, is shifted in the local's
  bytes (`asl x; rol x+1` per bit, `emitWShiftInPlace`); `x -= 1` / `x +=
  1..2` on a value kept in its base-page home is `dew` / `inw` there -- not
  when the next instruction stores the result into another variable (that
  store is made by the add itself), nor when the operand is not really there
  (a global read directly: `directByte`). Signed `x < 1` / `x >= 1` on an
  int kept in memory: `lda hi; clc; bmi; ora lo; cmp #1` (the sign and a
  test for 0), not a subtraction. puff2 on the MEGA65 12.79 → 11.54 s. Test
  `test_inplace16_xemu.c`.
- **One byte's bit test** (IRCodeGen, `byteTests_`): `(x & C) == 0` / `!= 0`
  with all of `C`'s bits in byte `k` of a 16/32-bit `x` in the base page or
  the frame, the AND used only by the compare right after it, is not computed:
  the compare loads byte `k` of `x` and `and #c` (CRC32's `crc & 0x80000000`,
  #1345; crc32 on mmemu's C64 14.77 → 10.66 s). Test `test_byte_test_xemu.c`.
- **LoopUnrollSmall** (`-floop-unroll-small`, `-O2`, off at `-Os`): the
  unroller's rule for counted loops of at most 4 passes without calls (AES's 4 x 4 state),
  in twice `-fmax-unroll-bytes`; `-floop-unrolling` (from `-O4`) takes every
  loop that fits. aes256 on the MEGA65: 26.9 → 23.6 s, +124 bytes.
  The estimate counts arithmetic that does not depend on the counter once, not
  in every copy (CSE shares it and LICM hoists it): AES's AddRoundKey,
  `rk[round * 16 + i * 4 + j]`, unrolls over `j` (#1345). Its copies' `&b[x + c]`
  become `&b[x] + c` (`optimizeAddrElemConstIndex`, before CSE), and CSE carries
  cheap values from one unrolled copy into the next (a block `..._uN` entered
  only from the copy before it): the copies share `&b[x]`, each access an
  `ldy #c`. CSE also runs again after `AddrElemSplit` (before `CopyPropagation`, which
  merges a `?:` result's definitions into one vreg: CSE takes vregs as
  defined once).
  Test `test_unroll_cse_xemu.c`.
- **Inlining** (IRBuilder): a leaf without a loop, called once or twice in
  its file (not at `-Os`), is a candidate up to twice `-fmax-inline-ir-size` (its call,
  arguments and return cost about its body; two copies bound the growth).
  sieve_bit's check_flag and clear_flag: 24.3 → 20.0 s, +124 bytes.
  Test `test_const_clone_xemu.c`.
- puff2's `bits()`: LICM leaves a pointer parameter + a byte constant used
  only as addresses in the loop (`(p),y` costs nothing; hoisted, six
  pointers were made on every call); BranchFolding makes a `br_cond` with
  both ways to one block a `br`; dead-temp removal drops an unused load
  through a pointer parameter to nothing volatile (`plainPtrVregs`, or it + a
  constant); a long at offset k through a pointer is `ldz #k / ldq (p),z`.
  24.3 → 21.5 s, 261 bytes smaller. Test `test_long_member_xemu.c`.
- BranchFolding merges an inlined call's join block (`inline_end…`) reached
  only by falling through into the block before it. CSE carries cheap
  results (shifts, XORs) only within a block, so before this, each inlined
  `xtime(a)` of AES's `Multiply(a, k)` made its shift again: aes256's
  InvMixColumns 1,809 → 491 bytes, aes256 6,511 → 5,156 bytes.
- ConstArgClone also copies a function (static or not) whose parameter is
  a shift's count (directly or through a conversion or copy), passed a
  constant by some calls but not all with one value: the calls with the
  most frequent constant go to the copy, ConstArgs puts it in, the shift
  by a variable count (a loop) is then one by a constant. One copy a
  function. puff2's `bits(s, 1)`: 21.5 → 17.0 s, +262 bytes.
- **StaticInline** (after LoopIndexFold): a static function called once in
  its file, or a ConstArgClone copy called at most twice, up to 200
  instructions, no asm in the file, its address never taken, no computed
  goto / `va_start` / trampoline / self-call: `IRInline::inlineCalls` (ln45's
  inliner across files) splices it into the callers and it is removed.
  After the loop passes: inlined first, a callee's constant loop bound is a
  store into its parameter and LoopFill / LoopPointerBound no longer see it
  (sieve 10.7 → 16.7 s). A leaf with a loop is not inlined into a caller
  that calls anything else: a leaf's locals are zero-page registers. A
  nested function's parent, or a function that calls or names a nested
  function, is not inlined (its frame is the static link), nor inlined into.
- **ScalarPromotion** (#1351, after StaticInline, so a callee's accesses
  through its pointer parameter are the caller's): an object `*(p + c)`, p a
  parameter nothing assigns or a pointer with one definition outside the
  loop, every load of it in the loop a non-volatile typed one
  (`Inst::aliasClass` != 0), not partly overlapped by another access through
  p, is kept in a temp for the loop (outer loops first): loaded in the
  preheader, its loads and stores copies of the temp, stored back at each
  exit (exits reached only from the loop; one preheader, no exit starting
  with a phi). Every store back -- at an exit or in the loop -- is a test
  and a store: made only when the temp differs from a second temp holding
  what memory holds (set at that load and after each store back and load
  again), which means the program stored the object; the block is split
  there (the test, a block with the store, the rest of the block under a
  label of its own). A loop that runs no times or does not store the object
  writes nothing. The preheader load is made even then (on the
  MEGA65 a load cannot fault; only an I/O register with a read side effect,
  $DC0D, $D610, would notice, through a non-volatile pointer). Something in
  the loop that may read the object -- a load through another pointer, a
  global or an exposed variable, whose class may alias the object's (any
  class under -fno-strict-aliasing; 0 and 8, a byte, alias every class) --
  (a load through a variable's slot -- `*p` -- is a load through the
  pointer in it) gets the temp stored before it, at an inner loop's preheader when that
  loop neither stores the object nor writes memory; something that may write
  it (any store through another pointer, a call, `CPU_REG_WRITE`) gets it
  stored before and loaded after. Done when the accesses removed outweigh
  those added, each loop level counting 8. Loops with a phi or a return in
  them, functions with asm, computed gotos or a static link are left alone.
  The classes: IRBuilder tags the load an access expression (`*p`, `a[i]`,
  `s.m`, `p->m`, `++`/`--`, `op=`) makes with its C type (`aliasClassOf`;
  `short` from the spelling the parser keeps beside "int",
  `accessShort`); a union's member, a member of an anonymous member, a
  bit-field, a volatile and anything not recognised are 0.
- **KnownBits** (#1352, `WidthNarrowing.cpp`, after the second
  TypeNarrowing, tag `known-bits`; `-fknown-bits`, from `-O2`): two facts
  per temporary (a vreg defined once, not a variable): the bits that can be
  nonzero (`computeKnownBits`, KnownBits.cpp, #350: constants, zero
  extensions, masks, constant shifts, sums and products that cannot carry
  out) and the bits its uses read (worked out backwards: `(int)x` reads 16
  bits, `x & 0xFF` a byte, `x + y` every bit up to the highest one read, a
  carry going up only; `x << k` / `x >> k` by a constant move them, a
  variable `>>` reads all). An operation whose low w bits come from its
  operands' low w bits alone (`+ - * & | ^ ~`, negation, `<<` by any count:
  cc45's shift loops run n times, so a count of w or more gives 0, as the
  wide result's low bits are; `>>` by a constant when the bits read come
  from below w, or by a variable count of a value that fits w bits) is done
  at w = 8 or 16 when no bit above w is both read and possibly nonzero:
  its operands are their low bits (a constant masked, an extended value's
  own vreg, else a `trunc`), its result zero-extended back, and a `trunc`
  of it reads the narrow value. Only where it pays: one whose result a use
  still reads at the full width (a store, a call, a 32-bit comparison)
  keeps its extension, so it is narrowed only if costly at its width (a
  multiplication, a shift by a variable count). Comparisons of values whose
  high bytes are known 0 are made on the low bytes (signed ones only when
  both are known non-negative at the narrow width); `x & m` is `x` when m
  keeps every bit x can have. Functions with a phi are left alone. puff2's
  `(int)(val & ((1L << need) - 1))` -- a 32-bit shift loop, decrement and
  and -- is a 16-bit one: 24.4 → 21.6 s on mmemu's C64; sieve_bit's `flags[k / 8] &= ~bitv[k & 7]` indexes by a byte. A shift's count is never replaced by a narrowed value (the code generator reads a count at the shift's width). Tests
  `test_width_narrowing_xemu.c` (carries, borrows, shift counts 0/15/16/31,
  signed values, masks; -O0/-O2/-Os/-fsigned-default/-fno-zpcall) and
  `test_optimizations.sh`. TypeNarrowing's own demanded bits (#547) took a
  `trunc`, `zext` or `sext` to read only a byte of its source whatever the
  widths; they read the real widths now (no wrong code came of it: only
  byte narrowing reads those facts).
- **Decode's per-bit code** (#1345, IRCodeGen.cpp):
  - `emitWShiftInPlace` also shifts in place when the result's next use is a store back into the local the
    operand is kept in (`viaStore`), and skips the store.
  - In the add/sub-into-memory path, a 16-bit result whose only reader is the next `CMP_LT/GE(U)` against a
    variable is made in A:X. It is stored too (`storeVreg`, which marks it just stored), so the compare reads
    A:X. ca45 then drops the dead store.
  - Also in that path, when the next instruction (past the store and NOPs) is a `SHL` by 1 or 2 of the sum in
    the same base-page home, the high byte is shifted in A before its store.
  - `AND x, #1` followed, within 3 plain instructions that don't touch `x`'s bytes, by `ASR/SHR x, 1` that
    `emitWShiftInPlace` accepts: the shift is emitted first, then `lda #0 / rol a`. The shift (and the store
    or copy it made unneeded) is skipped through `carryShiftSkip_`.
- **Pointer walk in Y** (#1407, IRCodeGen `emitPtrWalkLoop`): a block that
  loops to itself, or a body that falls (or branches) into a step block
  reached from nothing else, of the form `t = p; store c, (t); p = p + s;
  c = p <= E (or <); br c, body, X`. Here `p` is a base-page local (the
  function's base-page block or the ZP pool), `c` a constant, `E` a
  constant address, `s` a constant or a variable the loop doesn't write,
  and the temporaries are read nowhere else. This is sieve's mark loop as
  LoopPointerBound leaves it. The loop keeps `p`'s low byte in Y, with
  `p`'s own low byte 0 (`ldy p / lda #0 / sta p` on the way in, `sty p`
  on the way out), so `sta (p),y` adds it in the hardware. The step is
  `tya / clc / adc s / tay / lda p+1 / adc s+1 / sta p+1` and the test
  `cmp #>E / bcc / bne out / cpy #<E / bcc (/ beq)`: 31 cycles a pass on
  the 6502, not 36. A `.loopbound` in the body goes on the loop's own
  label. It needs the pointer on the base page, which LTO's code
  generation knows (ln45), so a `-S` listing without LTO keeps the plain
  loop.
- **x + x** (#1407, IRCodeGen's add into memory): a 16-bit add of a
  variable to itself is `asl / rol` in place, or `lda / asl a / sta /
  lda / rol a / sta`.
- **ColdLoopArms** (#1407, `markColdLoopArms`, `-fcold-loop-arms`, from
  `-O2`, not at `-Os`; just before `optimizeBlockReorder`): a conditional
  branch inside a loop (the innermost back edge around it, from the block
  order), one of whose arms is a set of blocks reached from the test short
  of the other arm and the loop's header, all inside the loop, not holding
  the latch, entered only from the test, and holding a loop of its own.
  Those blocks are marked `cold`, and block reordering moves them after the
  expected code. The arm costs a loop's passes when it runs, beside which a
  jump there and back is little; the path that skips it, taken most
  passes, falls through. sieve's outer loop was `lda (p),y / bne +3 / jmp`
  over the prime's arm (out of branch range), then `bcs +3 / jmp` back to
  the top; it is now `lda (p),y / bne arm` and a `bcc` to the top. An
  if / else whose arms rejoin before the latch is left (both arms
  expected). Not in a function with computed gotos or a switch.
- **LoadOpSink** (#1345, `optimizeLoadOpSink`, `-fsink-load-ops`, from
  `-O1`; the last IR pass, after `orderCommutativeOperands`): for
  `y = (load p) op m` on bytes (`and`/`or`/`xor`/`add`), where `m` is a
  temporary defined and read once, `m`'s computation moves down to just
  before the load. That is `m`'s definition plus, back from it, the
  definitions of the temporaries it alone reads, all in the block. Then
  IRCodeGen's `planLoadOp` has `m` in A at the op and reads the byte in
  place (`and (p),y`), with no temporary. Nothing moves past an instruction
  that writes a value it reads, and no load moves past anything but pure
  ops and loads (no store, call or asm). Volatile loads stay put.
  `loadOpAddr` also accepts a pointer that is a global's element address
  made once in its base-page register (`globalElemInZp`). sieve_bit's
  `flags[k / 8] &= ~bitv[k & 7]` becomes
  `lda bitv,x / eor #$ff / and (p),y / sta (p),y`.
- **CountDownByte** (#1345, inside LoopCountDown, `-fcount-down-byte`, from
  `-O1`, not with `-g`): an `int` counter counted down over at most 255
  trips, a local (not a parameter) read nowhere but its start, step and
  test, becomes a byte (its slot's type and the start's store): `dec / bne`.
  The trace adds "(a byte)".
- **LoopCountDown, any body** (#1345): LoopCountDown's match
  (`matchForLoop(..., anyBody)`) accepts an increment block that also steps
  values other than the counter (add/sub/store/copy not touching it); they
  are kept, ahead of the new decrement. The start value's store may be
  blocks before the test: the search walks back through at most two blocks
  that do not touch the counter, each entered only by falling or branching
  from the one before (puff2's decode: `len = 1` in the entry block, an empty
  preheader between).
- **Byte tables through X; p[k] read and written** (#1345, IRCodeGen.cpp):
  a byte LOAD of a global table of at most 256 bytes (`arrayYOk`) at a byte
  index kept in the base page is `ldx k / lda tbl,x / ldx #0` when a later
  access of the block goes through a base-page pointer (`yAccessLater`: a
  folded address, a fused element with a wide index, a computed pointer),
  leaving Y to its `(p),y`; elsewhere Y (an `__inline_var` loop's index is
  in X). The `p[k]` fold (Y = k, `lda (p),y`) takes an
  address used by several accesses of its block when the base is a register
  variable: only when the access is in a natural loop that writes the base
  nowhere and calls nothing, so the base's slot is live all round the loop
  (before, one access right after the ADDR_ELEM only).
- **In-place int shifts and or/xor** (#1345, IRCodeGen.cpp): `emitWShiftInPlace`
  takes right shifts too (asr/lsr high, ror low per bit) and, when the
  result's one use is the next instruction copying it into a variable kept
  where the operand is, shifts there and skips the copy. `x = x | t` / `x ^
  t` with `t`'s high byte known 0 and the next instruction storing the result
  back into `x`'s base-page home: `lda t; ora x; sta x`, the store skipped.
- **ExitPeel** (#1345, IROptimizer.cpp, after AddrElemFusion, tag
  `exit-peel`; `-fpeel-loop-exits`, from `-O2`, not at `-Os` nor with `-g` -- the
  debugger would show the variable unset before the loop): a while loop whose header
  only tests (copies, constants, a compare, the branch), entered from a
  block that stores a value into a local slot (not address-taken) that the
  exit block reads before writing it, and read nowhere but the loop, the
  exit and that block. The way past the loop (not entered) gets its own copy
  of the test and of the exit block (at most 48 instructions; its
  temporaries renamed), where the local's reads are the stored value; the
  store (and a sext / zext / copy / trunc that made the value, read by it
  alone) moves to a block on the way into the loop. AlgebraicSimplify then
  folds a value widened and narrowed back: `trunc (sext x)` is `x`, `trunc
  (asr (sext x), k)` is `asr x, k`, `trunc (shr (zext x), k)` is `shr x, k`.
  puff2's `bits(s, 1)`, inlined in decode: `val = bitbuf; while (bitcnt <
  need) ...; bitbuf = val >> need; return val & 1` -- the refill runs one
  bit in 8; the others shift `bitbuf` itself, no long made and stored.
  puff2 on the MEGA65 11.54 → 11.07 s (+103 bytes). Test
  `test_exit_peel_xemu.c`.
- **IncrementSink** (#1353, IROptimizer.cpp, the last pass, tag
  `increment-sink`; `-fsink-increments`, from `-O1`): `t = copy x` followed
  by `x = t + c` (or `- c`), whose `t` is read again later in the block --
  a post-increment whose old value is used after it, as puff2's
  `s->in[s->incnt++]` once ScalarPromotion keeps the count in a temporary --
  has the update moved to just after `t`'s last use, when nothing between
  mentions `x`, every use of `t` is in the block, the last one is not the
  block's branch, and `x` is not in memory, volatile or address-taken. `t`
  and `x` then never live together and the register allocator gives them
  one location (below). Test `test_coalesce_xemu.c`, `test_optimizations.sh`.

### Pointers and variables in zero page (leaf functions)

A pointer dereference needs the pointer in zero page (`lda ($zp),y`); a
pointer kept in static or stack storage is copied to scratch first on every
access. In a **leaf function** (no `CALL`/`CALL_VOID`/`CALL_INDIRECT`, no
inline asm), so nothing can clobber the register pool between uses:

- `IRCodeGen` allocates named pointer, `char` and `int` locals, and far
  pointers used as far addresses (#348: `[$30],z` on the local itself) (not arrays,
  not structs or variables whose address is used (`addr_local`), not
  `__cpu` registers) in the ZP register pool like `register` variables: a
  dereference uses the pointer in place and a loop counter is a ZP access
  (`inw $30`, `lda $30`) instead of an absolute one.
- `leafPointerParamsToZp` (`IROptimizer.cpp`, after the passes and
  `removeDeadTemps`; tag `zp`) gives a pointer parameter used twice or more
  a new register local, stored from the parameter at the start of the entry
  block, and points every other use at it. Both entries of a SAC function
  (`_f` and `_f__sac`) reach that store. A function with a branch to its entry
  block is skipped (the copy must run once), as are address-taken and
  `register` parameters and `__naked` functions.

It is not a `-f` switch: `CC45_NO_ZP_POINTERS=1` turns both parts off (for
comparing code). Validation: `test_zp_pointers_xemu.c`.

After a function's code is generated, two cleanups run on its text: an
`ldx` just before a ZP-convention call that clobbers X anyway (an 8-bit
value's `ldx #0`; the arguments are in `$10`-`$2F`) is removed
(`pruneDeadLdx`, #296), and the `ora #0` / `inx / dex` that restores the
N/Z flags of a dropped load on the fall-through into a label is removed
when the code there sets N/Z before reading them (`pruneDeadFlagRestores`,
#297).

Other code generation for loops: an element address with a stride of 2, 4
or 8 shifts the index (`asl; pha; txa; rol; tax; pla` per doubling, 6 bytes)
instead of using the hardware multiplier (22 bytes); a store of a constant or
of a value in ZP to an element (`a[i] = 0`) computes the address first and
loads the value after it (no `pha`/`pla`); and `removeDeadTemps` runs again
after `post-increment-sink`, which drops the unused old value of `x++` as a
statement (`for (...; i++)`: only `inw $30` remains). Speed is measured with
`src/test/bench/run_bench.sh` (eight benchmarks on xemu, timed by CIA2;
not part of `make test`): 1344 ms at v1.0.6, 1041 ms after these (the first
six). `life` (a 2D grid with `int` counters) and `rows` (`y * 80 + x` with
`unsigned char` counters) were added with loop strength reduction: 102 → 94
and 109 → 103 ms for those loops against the code before it (October 2026).

A stack frame of 8 to 255 bytes is made by moving SP (`tsx; txa; sec; sbc #n;
tax; txs`, the low byte only, right with either stack) instead of pushing
zeros; when the low byte would wrap, the push loop runs instead (C locals
start undefined). ca45's redundant-load elimination keeps what the registers
hold across a local label nothing refers to (branch inversion leaves the loop
body's label so: `bcc @body; bra @end; @body:` becomes `bcs @end`), so a
loop body does not reload the counter the test just loaded (a label reached
only by one branch, not falling in, starts with the registers at that branch:
a forward branch's, or a backward one's from the previous sweep when a label
that resets everything lies between them, as in a rotated loop); `cmp.16` is known
to leave A and X alone. A byte constant stored to an element loads only A.
Benchmark: 987 ms.

`foldElemIndexOffset` (`IROptimizer.cpp`, after the passes and
`removeDeadTemps`; tag `elemoff`; `CC45_NO_ELEM_OFFSET=1` turns it off) turns
an element access `a[x + c]` (`a[x - c]`) of a global array into element `x`
of `a + c*stride` (`Inst::elemOffset`; the code generator writes the base as
`#<(_a+2)`), when `x + c` is a 16-bit add defined once in the same block
before the access and `x` is not written in between: the add disappears and
`a[j]` / `a[j + 1]` scale the same index. It runs last because CSE does not
compare offsets. Validation: `test_elem_offset_xemu.c`. Benchmark: 904 ms.
With a pointer `p` as the base (#1132): `p[k + i]` (`p[i + k]`) of bytes, `i`
a byte and `k` a positive constant, becomes element `i` of `add ptr p, k`
(put just before the access), when `i + k` is defined once in the block
from a `zext` of `i`, also once there, and `i` is unchanged up to the
access: `(p'),y` with `Y = i`, not `i + k` worked out in 16 bits and added
to `p` (27 bytes to 20). `i + k` may pass 255 (into `p`'s next page), so
`Y = i + k` alone would be wrong. Validation: `test_addr_fold_xemu.c`.
With a global base and `x` a byte zero-extended once in the block and
unchanged up to the access (#1417), the byte itself becomes the index, so
`a[280 + i]` is `sta _a+280,y` as `(a + 280)[i]` was, not the address added
up in `__zp_scratch`. A constant pointer's byte element at a byte index,
`((unsigned char *)0xC398)[i]` or `[i + k]`, is `$C398,y` in the code
generator (`ptrByteY`), not the pointer stored in the base page and
`(zp),y`. Validation: `test_const_index_xemu.c`.

The low and high byte of a symbol's address (#1132): a byte `trunc` of
`and @sym, 255` or `shr @sym, 8`, the `and` / `shr` used by it alone, is
`lda #<sym` / `lda #>sym` (`IRCodeGen::addrByte_`); the `and` / `shr` is not
emitted. `dmajob[12] = (unsigned)secbuf & 0xFF` is `lda #<_secbuf / sta`,
not the address in A:X, `ldx #0` and `and #$ff`. Validation:
`test_addr_fold_xemu.c`.

`foldFarOffset` (`IROptimizer.cpp`, after `foldGlobalOffsetAccess`; tag
`faroff`; under `addr-elem-fusion`'s switch; #348) gives a far load or store
whose address is `p + c` (a 32-bit add of a constant, or a copy of `p`,
earlier in the block with `p` unchanged since) the address `p` and the byte
offset `c` (`elemOffset`: Z starts there, `ldz #c`, then `inz`), so
`p[0]`, `p[1]` use one far pointer. For `c >= 256` the address is
`p + (c & $FF00)`, computed once for the accesses of a block (`p[128]`,
`p[129]`); an access whose bytes would carry Z past 255, and a 4-byte load
(`ldq [p],z` takes no Z offset), keep the whole offset in the address. With
it: a 32-bit add copies the low bytes where the constant has 0s and stores
the constant's own bytes where the source is a zero-extension's 0
(`base + index` for a base `$xxxx0000`), and an `int`'s `x + c` stored
through a far pointer next (its only use) is added byte by byte as it is
stored. A game's map accessors: 89 → 70 and 278 → 170 bytes
(`test_compiler.sh`; runtime `test_far_offsets_xemu.c`).

**Shared multiply shapes** (#552, `IRCodeGen::countMulShapes`;
`CC45_NO_MUL_SHAPES=1` turns it off): a byte times a byte constant K (not a
power of 2) as a 16-bit value, a multiply or an element address of an array
of K-byte structs, and `i * K + j` of bytes (`buf[y * W + x]`), counted per
file. A shape that pays for a routine of its own gets one, emitted weak
(`__mulc_K`: A/X = A * K, Y kept; `__rowcol_K`: A/X = Y * K + A) and called
from each site: `i * K + j` at two sites or more (about 20 bytes a site),
`i * K` at two sites in loops (where it is inline) or six. ln45 keeps one
definition for the program. The issue's four `buf[y * 80 + x]` functions:
206 → 179 bytes; rogue 238, invaders 200 bytes smaller.

**Widened shifts** (#550): `(unsigned long)x << k`, `x` a byte or an `int`
in the base page widened only for the shift, is built in the result's bytes:
the source's bytes at their byte offset, the rest 0, then the remaining
bits shifted on the bytes that can be nonzero (left for 1-3 bits, right from
a byte higher for 4-7), with no 32-bit shift nor the extension's
`stq`/`ldq`. `dma_copy_far(0x5E000UL + (unsigned long)slot * 64,
(unsigned long)ch * 64, 64)`: 110 → 84 bytes.

`foldNegOffset` (`IROptimizer.cpp`, after `foldFarOffset`; tag `negoff`;
under `addr-elem-fusion`'s switch; #545) gives a near load or store at
`p - k` (`k` 1..255, at least the access's size; the add right before it,
its only use) the address `(p - 256) + (256 - k)`: one `p - 256` per pointer
in a block while `p` is unchanged (`lda p; sta q; lda p+1; dec a; sta q+1`),
each access `ldy #256-k; lda (q),y`, not a 16-bit add per access. A folded
`(q),y` offset may be up to 255 less the access's size (was 250).

The code generator also: loads an `int` OR's high byte straight into X when
the other side's is known 0 (no `sta T; txa; tax; lda T`, #542); leaves out
the `cmp #0` of a byte's `= 0` / `<> 0` when the load set N/Z (#543); and
adds a symbol's address to a value as immediates, into the local it is
stored to (`map + offset`: no second temporary pair, #544).

**Known bits** (#350, `KnownBits.cpp`, computed per function by
`IRCodeGen`; `CC45_NO_KNOWN_BITS=1` turns it off): for each vreg defined
once, and each local assigned once (one store, its address not taken, not
a parameter: the stored value's bits; a read before the store reads an
undefined value), the bits known to be 0, from constants,
zero-extensions, shifts and `and`/`or`/`xor`, and the bounds of adds and
multiplications (`(unsigned)y << 9` has a zero low byte, `x << 2` of a char
fits 10 bits, `k * 4` has its low two bits clear). Code generation uses it
for a 16-bit `and`/`or`/`xor` with a byte known 0 on one side (the other
side's byte, or 0, built in A/X), for adds into memory (a byte where one
side is 0 and no carry can arrive is copied; bits that cannot overlap are
`ora`ed; `adc` only where a carry can come; #348's `+ $08300000` to a
zero-extended index is a case of it) and for `x + c` stored through a far
pointer (`ora #c` when `c` fits in `x`'s known-zero low bits). Test:
`test_known_bits_xemu.c`. Examples: 351 bytes (0.24 %); the map accessors of
#348: 70 → 63 and 170 → 163.

`orderCommutativeOperands` (`IROptimizer.cpp`, last of the late passes; tag
`commute`; under `algebraic-simplify`'s switch; #350): an `add`, `and`,
`or`, `xor` or `mul` whose second operand is the result of the instruction
just before (the first is not) takes it as its first, which code
generation loads into A/X: it is still there, so ca45 drops its store and
reload. Examples: 346 bytes more; the accessors 60 and 160 bytes.

**A result in its dying operand's bytes** (#350, `VRegAllocator`;
`CC45_NO_INPLACE=1` turns it off): `x + c` / `x - c` whose `x` (a temporary,
or a local kept in the register pool; not a parameter or a fixed slot) is
not used after it takes `x`'s base-page slot, which passes to it. The add
is then in place: bytes it does not change are left alone, and
`+ (1 << 8k)` is `inc` (with `bne` past the higher bytes): #348's `p + 256`
is `inc p+1; bne; inc p+2; bne; inc p+3`. Examples: 284 bytes more; the
accessors 59 and 147 bytes. (It showed a ca45 bug: the lexer names `inq` /
`deq` `incq` / `decq`, which the optimizer's register tracking did not
know, so a load after an in-place `inq $nn` was dropped as A's old value.)

**Copies sharing a location** (#1353, `VRegAllocator`;
`CC45_NO_COALESCE=1` turns it off): `d = copy s` puts `d` on `s`'s bytes when
every definition of `d` is a copy of `s` and nothing writes those bytes
while `d` is live (any vreg placed on them: a chain of copies is followed to
the bytes' owner; `s` may be written at `d`'s last use as `x +/- c` of `d`,
read before written, as above). The bytes stay taken until the later of the
two ends. `s` may be a temporary in the register pool or a parameter in the
base-page parameter block (`$10`-`$2F`; no call while `d` is live: a call
stages its arguments there). Not a variable in the frame: a function's
static block gives each its own label (`f__local_N`), so a temporary at a
variable's offset would still have storage of its own. The code generator
makes no code for a copy into its own bytes. puff2: 3754 → 3683
instructions with IncrementSink, 15555 → 15337 bytes, 21.06 → 20.28 s on
mmemu's C64. Test `test_coalesce_xemu.c` (a copy of a parameter across a
call, a local changed while its copy is live, a local changed through its
address, chains, post-increments of 16 and 32 bits).

**Base-page liveness** (ca45 Pass 1h, `AssemblerOptimizer.cpp`, under
`RedundantLoad`; `CA45_NO_SPILL_REG=1` turns it off; #350): in a cc45 proc
(and a proc's `.zar` block) the liveness of the 256 base-page bytes over its
code, backwards to a fixed point: a statement reads the bytes its operand
names (any statement it does not understand: all of them), a plain store
writes its own; branches and jumps go to their labels (one not in the proc,
a jump through a pointer, or a `jmp $0000` whose operand a computed goto
modifies: everything live); `rts`/`rti` and a tail call leave the proc (the
register pool and the block are dead there), except in a proc holding a
routine another proc calls (SeqExtract's shared `bsr __seqx_N`: its `rts`
returns into the caller) or with `bsr`s of its own (an `rts` a `bsr`'s
target reaches returns after any of them; one only the proc's own code
reaches is its exit); a call reads none of them. Then: a plain store to a
pool / block byte that is not live after it goes (`dead-store`), and
`sta zp ... lda zp` with A overwritten between becomes `tay ... tya` (or
`taz ... tza`) when the byte is dead after the load, Y (Z) is untouched
between and written before it is read after, nothing between is a label,
branch or call, and N / Z after the store are not read (`spill-reg`; 2 bytes
instead of 4). `mul.n` into the registers reads only its operand's n / 8
bytes (none for an immediate or a register), and `ldax` / `lday` / `ldaz`
only the two bytes of a plain address, none for `#label` of the file's code,
data or bss (#1272: matmul's `ldax #_A` made every byte of main's pool live).
And `mul.16 .AX, b` whose two bytes are stored by plain `sta` / `stx` before
it, and dead after it, has them stored into the multiplier's second argument
(`$D774`) instead, and does not copy them itself (`mul-arg`, #1272: 8 bytes
less). Between the stores and the multiply: no call or jump, nothing reading
the two bytes or writing the multiplier, branches only forward to a label in
that stretch (cc45's `asl` / `bcc` / `inx` of an index), no way into it from
elsewhere, and no branch over either store. matmul -O2: 797 → 779 bytes,
28,365 → 23,334 CIA ticks. Labels are kept as `proc:name` and named `name` by operands.
(Pass 1e now leaves a proc that holds such a shared routine alone: the
caller reads what the routine stores.) Examples: 3,387 bytes (2.3 %); the
accessors 57 and 145 bytes. Test: `test_assembler.sh` (shared routine,
merge label, computed goto kept; a byte in Y; a dead store on every path).

The register tracking also keeps, at a local label reached by falling in
and by one earlier branch, what both paths agree a register holds (the
same constant, or a base-page byte equal to it on both paths: stored from
it, or holding the same constant; a `?:` or `&&`/`||` result stored on both
paths needs no reload; the label is still a reset point for the snapshots
taken after it); a call to a C function (`jsr _name`) counts as not
reading N / Z (the runtime's `__helpers` still do); and a load of a byte
stored from a register holding a constant becomes a transfer from another
register holding the same constant (`ldx #0; stx $35 ... lda $35` is
`txa`). Examples: 933 bytes (#350).

**Byte division** (#352): an unsigned 16-bit `/` or `%` whose operands both
have a known-zero high byte (an `unsigned char` promoted: `k / 3`, `k % 3`)
calls `__divmodu8` (`stdlib_asm/divmod.s45`: 8 iterations, the quotient in
A, the remainder in X, Y untouched) instead of the 16-bit routine.
`optimizeShareDivMod` (after CSE; tag `divmod`; under `strength-reduction`'s
switch) computes `x / c` and `x % c` of the same `x` and constant `c` in a
block with one divide, before both, and the remainder as `x - (x / c) * c`
(C's truncating division: signed values too); a byte times a constant is
shifts and adds in A. The issue's `a = k % 3; b = k / 3;`: 55 → 41 bytes,
one call. Examples: 311 bytes. Test: `test_divmod8_xemu.c`.

**Constant chains** (`optimizeAlgebraic`, #351, #353): `(x + c1) + c2` and
the forms with subtracts are `x + (c1 + c2)`, the constant wrapped to the
type (modular arithmetic: the same result at every width). Only when the
inner operation is defined once and its own operand is a global, a constant
or a value defined once (a local's slot could change between them), or a
parameter nothing writes (no assignment, no store into it, its address not
taken; #1371: `p->v.b` is `p + 6`, so every member of `p->v` is `(p),y`
and no `p + 4` is built). `pl.items[7]` (`@_pl + 11 + 7`) is then `@_pl + 18`, which
`foldGlobalOffsetAccess` makes the load's address: `lda _pl+18` (22 bytes
→ 7); `x - 25 + 23` is `x - 2`. Likewise `(x & c1) & c2` is `x & (c1 &
c2)` (and `|`, `^`), and `(x << c1) << c2` is `x << (c1 + c2)` (and `>>`,
logical or arithmetic, the same operation both times) while the sum stays
below the width: `w >> 4 >> 4` is `w >> 8`, a byte move (#353).

**What a function's return carries** (#351): cc45 marks a function whose
caller may read the flags after it (`.var cc45.retnz = 1`: a `char` result,
tested by them) and one whose result has X (`.var cc45.retx = 1`: wider than
a byte), and any with inline asm, `__cpu` / `__flags` writes or an
interrupt's `rti` both ways. ca45 takes the `rts` of any other cc45 proc as
reading neither: a reload kept for its N / Z before a `void` / `int`
function's return goes, and so does a dead `ldx #0` (the dead-LDX pass; it
also drops a dead `lda` / `ldy` of an immediate or a base-page byte, and an
`inx; dex` / `iny; dey` whose flags nothing reads, #542: `dead-lda`,
`dead-ldy`, `dead-incdec`; and, #827, an `ldax #v` whose A, X and flags are
all dead, `dead-ldax`; a dead `txa` / `tya` / `tza`; a transfer undoing the one
before it, `tza; taz`; a `txa` with A not read whose N / Z an `inx` / `dex` /
`ldx` before it set, `dex; txa; bne`: `redundant-transfer`; #1272, a `pha` ... `pla` around a few statements that leave Y and the stack alone, Y not read after, as `tay` ... `tya`, the same size and 5 cycles less: the index's doubling `asl; pha; txa; rol; tax; pla`, `pha-to-tay`).
Examples: 737 bytes. An `inc b` ... `dec b` (`dec` ... `inc`) on a base-page
byte of a cc45 proc (`$10`-`$7F`: `++n; ...; n--;`) cancels when the straight
code between neither writes b nor reads the flags, and nothing reads them
after the second; a load of b between becomes the load and `inc a` / `inx` /
`iny` (`incdec-pair`, #1140; globals keep both: one may be volatile).

**A 16-bit value times a byte constant, 32 bits wide** (#585): `(uint32_t)l *
12` (a far struct array's element offset, `l` a 16-bit index) is `lda / ldx`
of `l`, `ldy #12`, `jsr __mul16y32` (`stdlib_asm/divmod.s45`: A/X times Y,
the 24-bit product in A/X/Y, Z 0) instead of `l` widened to four bytes and a
32-bit multiply by a four-byte 12. A widening whose one use is that multiply
right after it emits nothing (`zext32Mul_`: the multiply reads its source);
a value otherwise known to fit 16 bits is loaded as it is. In loops too;
not with `-fno-mul-call`. A constant added to the product next (the array's
base), the product's one use, is added in Q: `clc / adcq __q32_<value>` and
one `stq` (`addConstInQ`; the constant, four bytes in the data segment, is
shared by the file's sites), when two or more of its bytes are not 0: one
byte is cheaper added by itself. After `__mul32` too. `g = LINES[l].y`:
63 → 36 bytes. Test: `test_far_index_mul_xemu.c`.

**A and Y at a return, a repeated `ldy #0`** (#586): the same marks say what
the `rts` of a cc45 proc reads of the registers: A only with a result
(`cc45.retx`), Y only with a `long`'s (`.var cc45.rety = 1`: a result wider
than a pointer, or inline asm / `__cpu` writes / an interrupt), so a load of
either that only the return follows goes (`dead-lda`, `dead-ldy`). And ca45's
redundant-load pass drops an `ldy #0` when Y is known to be 0, as it does any
other constant load (it kept every one before): `*d ^= k` is `ldy #0 / lda
($10),y / eor $12 / sta ($10),y`, one `ldy #0`, not two. And a register
loaded only to be transferred is the other register's load, in the
transfer's place (`load-transfer`; cc45's procs only): `ldx $zp … txa` with X
not read after the `txa` is `lda $zp`, and so `ldy … tya`, `lda … tax`,
`lda … tay`; with a constant also `ldz # … tza` and `lda # … taz`. A
base-page byte keeps its addressing mode, so it follows the relocated base
page as before; `ldz` has no base-page form and is never made from a
base-page load. Between the two only loads and transfers of the other
registers, `clc` / `sec` and stores of other single base-page bytes may lie.
The same pass follows Z too (an operand indexed by Z reads it): a dead `ldz
#n` goes (`dead-ldz`). Tests: `test_redundant_ldy_xemu.c`,
`src/test/test_assembler.sh`.

`foldGlobalOffsetAccess` (`IROptimizer.cpp`, after `foldElemIndexOffset`;
tag `globaloff`; under `addr-elem-fusion`'s switch) gives a load or store
through `%p = add ptr @g, c` (`%p` defined once and used only as such
addresses) the address `@g+c` itself: a member of a global struct, an
element at a constant index (`g.y = 5` is `sta _g+2`, not the address
computed into a register pair and an indirect store). Globals in the
default address space: this file's and `extern` ones (#356: an extern's
address is a link-time constant too, `lda _pl+86`; codegen declares the
symbol part of a `sym+offset` operand `.extern`), not `__zp` (whose
base-page addressing an absolute operand would miss, defined here or
extern) nor `__far`; where a `__noescape`
object goes counts `@g+c` as a use of `g`. The same `@g+c` as the base of an
element (`g.s.rows[i]`: an `addr_elem`, or a load / store an `addr_elem` was
fused into) is `@g` with the member's offset added to the element's (#658):
`sta _area+100,y` for an array of at most 256 bytes, where the address
`_area + 100` was computed into a register pair on every pass of a loop
(the issue's fill loop 35 → 22 bytes; the library 285 bytes smaller;
`CC45_NO_ELEM_BASE=1` turns it off). Test `test_elem_base_xemu.c`. The examples: 3.9 %
less code with the changes below (150,159 → 144,291 bytes over 42
objects). Validation: `test_peephole_xemu.c`.

A local with a fixed address (a function with static allocation: its
storage `_f__local_N` or its base-page block) is addressed directly too
(#657, `IRCodeGen::findLocalDirect`): a load or store through `&L` or
`&L + c` (`%p` defined once, `&L` of a local whose storage is static) is one
of `_f__local_N+c`, where a pointer was built from `&L` first (a member of a
struct whose address was passed to a function was read through a register
pair, about 10 bytes more a read). The address is still computed where it is
also a value (passed on, stored). Not in a function with a stack frame, nor
under `#pragma cc45 optimize(off)`; `CC45_NO_LOCAL_DIRECT=1` turns it off.
The library: 1,947 bytes less (ZP), 1,916 (stack). Test
`test_local_direct_xemu.c` (both conventions, `-O0`, `-fno-staticalloc`).

The same address as a value -- `&g.member` or an array member passed to a
function or assigned to a pointer (`memset(area.r.rows, 0, 50)`) -- is loaded
as the constant it is, `ldax #_area+100`, where the global's address was
loaded and the offset added at run time (#660; `IRCodeGen`, an `add` / `sub`
of a global's address and a constant; `CC45_NO_CONST_ADDR=1` turns it off).
The issue's `memset` call 33 → 27 bytes; the library 192 bytes smaller.
Test `test_member_addr_xemu.c`.

The same changes in the code generator and ca45:

  Across blocks (#1345): a variable whose write (copy, add/sub, shift,
  and/or/xor; not a local's slot, address-taken, volatile or memory; its
  operands none of those either) comes before the read, in the same block,
  of a temporary copied from it in an earlier block (or of copies of that
  temporary) moves after the last such read when nothing between mentions
  the variable, redefines the write's operands or calls. The variable and
  its old value then never differ while both are live, and the allocator
  gives them the same bytes, with no copy. A pure temporary the write copies,
  defined earlier in the block and read by it alone, moves down with it.
  puff2's decode: `bitbuf >>= 1` after `val = bitbuf`, then `val & 1`.
  Before the pass, a byte or int and/or/xor/add/sub whose second operand is
  a constant defined once takes the immediate (the constant's instruction
  then dead).
- **Sign extension** (`sxt.8`, ca45): `ldx #0`, `ora #0`, `bpl`, `dex` (7
  bytes, no stack; was `pha` … `pla`, 10), A kept, N / Z from A.
- **Constant masks byte by byte** (`and.16`/`ora.16`/`eor.16` and the
  `.32` forms with `#imm`, ca45): a byte the constant leaves as it is (`and
  #$FF`, `ora` / `eor #$00`) is skipped, one it sets (`and #$00`, `ora
  #$FF`) loaded (`ldx #0` …), N / Z still A's (`x & $00FF` is `ldx #0` `and
  #$FF`, 4 bytes, was 8).
- **32-bit shifts by a constant over 8** (not a multiple of 8, cc45): the
  bytes moved first (the 8 / 16 / 24 forms), then the remaining 1–7 bits;
  after 24 only one byte is left, shifted with the 1-byte `lsr` / `asr` /
  `asl` (`u >> 28`: 11 bytes, was 28 `lsrq`, 84). Shifts by 1–7 stay
  single-bit shifts (a byte move and back would lose bits).
- ca45's `CmpElimination` and `RedundantLoad` passes below: flag tests
  and store-reloads.

A fused element load leaves `__zp_scratch` pointing at base + offset +
index*stride; the next fused load of the same global array and index
variable (no other instruction between, no label) reads through it with Y
moved by the offset difference (`a[j]` then `a[j + 1]`: `ldy #3` instead of
the address computed again). A load into the index variable itself
(`i = n[i]`) forgets it. Fused element stores use it too, and it survives
the instructions that cannot touch `__zp_scratch` or the index: a store of a
value to a variable in ZP, a load or store through a pointer in ZP (bubble
sort's swap: `a[j + 1] = t` reuses the address of the `a[j + 1]` load before
it). It survives a compare and a conditional branch of bytes and words whose
code does not use `__zp_scratch` (a simulated instruction other than
`cmp.16` counts as using it: `cmp.s16` does), and carries into a block whose
only predecessor is the conditional branch that ends the block before it (no
inline asm in the function, the label not address-taken). An `addr_elem`
the cache holds (`&a[j]` kept in ZP for a load and a store) copies it from
`__zp_scratch` instead of computing it: bubble sort's `if (a[j] > a[j + 1])
{ t = a[j]; a[j] = a[j + 1]; a[j + 1] = t; }` computes one address per
iteration. Benchmark: 759 ms.

A static-allocation function that makes calls cannot use the pool across
them; its most used variables go in a base-page block of its own, `$80+k`,
declared with `.zar $80, N`: pointers first, then `char`/`int`/`long` variables
(parameters too in the ZP convention) by number of uses, loop uses counted 4
times, up to 16 bytes (`-fzp-locals-max=N`; `c45.lib` is built with 8: there
8 bytes per function cover 70% of the static-storage accesses, 16 cover 87%,
but 16 makes deep stdio chains overflow the area; in programs 16 is 537 bytes
smaller over the examples than 8 without overflowing). ca45
relocates those operands against `<f>__zar` and ln45 places the blocks in
`$80`–`$F1` (from the end of the register pool the program uses, below the
`__zp` variables) so that functions active together never share bytes
(`computeZarOverlay`, the SAC overlay's call graph plus edges from functions
that call through pointers to address-taken functions; callers placed before
callees). The register pool ends at
`$7F`. Blocks that do not fit share bytes, and ln45 calls the functions on
the inside of such pairs through save/restore wrappers (a warning).
`-fno-zp-locals` turns it off; validation: `test_zp_locals_xemu.c` (two
modules) and the overflow program in `test_xemu.sh` (both conventions, a
wrapped function also called through a pointer). The choice can instead be
made for the whole program by a two-pass build: `ln45 --zp-plan-out=FILE`,
then `cc45 -fzp-plan=FILE` (#304,
[ln45: the program-wide plan](../bin/ln45.md#the-program-wide-base-page-plan);
vim2's code 6,716 bytes smaller, no wrapper).

The rest of a static-allocation function's locals and temporaries have
slots in its SAC block (`<f>__local_<id>`), and those never live at the
same time share their storage (`-fsac-slot-sharing`, on from `-O1`, #324;
`SacSlotShare.cpp`). The pass works on the function's finished assembly,
which shows what really reads and writes each slot: a liveness of every
byte of the slots over the code between `proc` and `endproc`, following its
labels and branches (a store writes the bytes it names, a load or
read-modify-write reads them; an instruction it does not know, or an indexed
or indirect operand, reads every byte of the slots it names; a jump through
a pointer or out of the function, or data in the code, has every slot live;
data right after a `jsr` is that call's argument list, never run, as
`__sac_args`' after the stack convention's entry thunk).
Two slots clash when one is written while the other is live, or both are
live at the entry; the others are grouped, largest first, and a group's
labels share one `.res`. A slot whose address is taken (`#<f>__local_N`) or
that is named outside its function keeps its own storage (its records,
`cc45.zc.<slot>` for the base-page plan and `.dbg_var`, are not uses: #790,
which had kept every slot from 2026-10-21), and a function
that calls `setjmp`, or one that calls itself in static allocation
(`cc45.selfrec.<f>`, #1013: its saves address its block by offset), is left as it is. Slots of values the code never stores
(kept in registers or folded away) take no storage. `cc45.sacsize.<f>` gives
the new size, so ln45's SAC overlay shares less: in vim2 the overlay went
from 2,749 to 2,347 bytes (the blocks before sharing from 18,130 to
12,768), in pfest from 957 to 474; the code is unchanged. Tests:
`test_sac_share_xemu.c` (two modules; with `-fno-zp-locals` too), the
pass on its own in `bin/test_validation alloc`, and that it shares at all in
`src/test/test_alloc_report.sh`. `cc45 -Ralloc` lists which variables share a
slot.

A function with a stack frame (recursive, an `__interrupt` handler, or every function with `-fno-staticalloc`)
shares its frame the same way (`-fframe-slot-sharing`, on from `-O1`, #65; `VRegAllocator::colorFrameLocals`).
Its temporaries already shared frame bytes by their live ranges. Its named locals now share them too: an
interference graph of their liveness over the function's blocks (the IR is not SSA, so a local is written by each
store into it), coloured first fit, largest first, in one region of the frame. Two locals interfere when both are
live, written or read at one instruction. Some code the generator emits reads or writes a slot away from the
instruction that names it, so that counts as live too. A temporary made from a local (a load left out and read
from the slot at its use, an address folded into later accesses) keeps the local live to the temporary's last use.
A value stored into a local may be computed into the slot, so the local is live from the value's definition on.
When that temporary or value is in another block, the local keeps its own bytes. Taking part: `char`, `int`,
pointer, `long` and `float` locals whose address is never taken (no `addr_local` of them), not volatile, not
`register`, not a parameter, not an array or struct. A function with inline assembly, a computed goto, a label's
address, a nested function (its static link reaches the frame), an access to an enclosing frame or a call to
`setjmp` is left as it is. A smaller frame costs fewer bytes of stack and fewer `plz` at each return. Tests:
`test_frame_share_xemu.c` (both conventions, without the switch too), and `test_sac_share_xemu.c` with
`-fno-staticalloc`; `test_alloc_report.sh` shows `-Ralloc` naming the locals that share bytes.

A static-allocation function's base-page block (`.zar`, the variables it keeps across its calls in `$80`–`$F1`)
shares its bytes the same way, with `sac-slot-sharing` (#65; `IRCodeGen::shareZarBlock`, the liveness of
`VRegAllocator::localClashes`): once the block's variables are chosen, its named locals never live together take one
region, after the parameters, the temporaries chosen for it and the locals that keep bytes of their own (a byte-joined
or volatile local, one whose value is held where the analysis cannot follow). Only a smaller block results: the
variables chosen, and their `cc45.zc.*` records for ln45's program-wide plan, are as before; `cc45.zarsize` is the
smaller size, which ln45 places. The library's blocks: 3,366 → 3,286 bytes. `-Ralloc` names the locals sharing
bytes. Test `test_zar_share_xemu.c` (both conventions).

A ZP-convention leaf function goes further: its parameters stay in the ZP
parameter block where the caller put them (`$10`…), with no copy at the entry
and no `leafPointerParamsToZp` copy ([calling conventions](calling-conventions.md);
`CC45_NO_ZP_PARAMS=1` turns it off, `test_zp_params_xemu.c`).

The IR is not in SSA form (a variable's slot is assigned by `STORE`; a
temporary can be defined on two paths, as in `a && b`), so every pass treats
a value as constant or fixed only when it has exactly one definition. The constants the passes see (`singleDefConsts`): a
temporary defined once by `CONST`; a `zext`/`sext`/`trunc` of one (the
converted value, sign-extended from its width); and a variable (a local's or
parameter's slot) stored exactly once with a constant, in the entry block
before any read there, when nothing branches to the entry block, its address
is never taken, it is not volatile, not reached by a nested function
(`memoryVregs`), not a `register` variable, and the function has no inline
assembly. Commutative operations (`+ * & | ^`) get a constant first operand
moved second before strength reduction and the algebraic simplification
look at them, which runs again after type narrowing.

## Loop unrolling

`-floop-unrolling` (on from `-O4`) fully unrolls a `for` loop whose variable
starts at a constant, is compared with a constant and changes by a constant
(`i++`, `i--`, `i += 3`, …), when the trip count is at most 255 and the
unrolled code is estimated (about 4 bytes per IR instruction) to fit
`-fmax-unroll-bytes` (default 128; `#pragma cc45 max_unroll_bytes(N)`, the
last one in the file). Inner loops are unrolled first. From `-O2` (not at
`-Os`), `-floop-unroll-small` applies the same rule to loops of at most 4
passes without calls, in twice the limit (see LoopUnrollSmall above);
`-fno-loop-unrolling` turns that off too.

Each copy of the body reads the loop variable's value for that iteration as
a constant, so indexes and conditions fold (`a[i]` becomes a fixed element
address); `continue` goes to the next copy and `break` to the end, and the
variable has its final value after the loop (and, when the body can break
out, in each copy). For a 4-iteration `a[i] = a[i] + k` loop run 60000 times
the run time on xemu dropped from 0.38 s to 0.20 s (startup subtracted;
2026-10-11), and the program grew from 345 to 434 bytes.

Not unrolled: loops whose body assigns the variable or takes its address,
contains inline asm, computed-goto labels or labels jumped to from outside;
variables that are volatile or address-taken; values that would cross the
sign bit or wrap; bounds that are not constants. `#pragma cc45
optimize(no-loop-unrolling)` turns it off for a function. `-Roptir` reports
`[unroll] _f: loop at for_condN unrolled K times`; `test_unroll_xemu.c`
checks the results.

## Loop interchange

`-floop-interchange` (on from `-O4`; `src/main/LoopInterchange.cpp`, run by
`OptimizeStage` on the AST before IR generation) swaps a perfectly nested pair
of `for` loops when the array subscripts put the inner loop's variable in an
earlier dimension than the outer one's, as in

```c
for (int i = 0; i < C; i++)
    for (int j = 0; j < R; j++)
        b[j][i] = a[j][i] + 1;      /* becomes: j outer, i inner */
```

The 45GS02 has no cache; the gain is that after the swap the row address
`a[j]` does not change in the inner loop, so LICM computes it once per row.
For a 16×16 `int` copy like the one above the loop ran about 35% faster on
xemu (3000 repetitions: about 1.5 s against 2.3 s, startup subtracted;
measured 2026-10-11). Only the two loop headers are exchanged; the body is
not copied, so the code size does not change.

It is done only when it cannot change behaviour (checked by name, conservatively):

- a perfect nest (the outer body is the inner `for` alone) with rectangular,
  side-effect-free headers: each loop's initializer, condition and `++`/`--`/`+=`/`-=`
  increment use its own variable and names the nest does not assign;
- a body without `break`, `continue`, `goto`, `return`, labels, `switch`,
  `asm`, `repeat`, inner loops, calls, `&`, volatile objects, or declarations
  that shadow a variable of the nest;
- stores only to elements of declared (non-pointer, non-parameter) arrays whose
  every access in the body uses the same subscripts, which mention both loop
  variables; scalars only as integer `+=`, `-=`, `^=`, `|=`, `&=` reductions
  not otherwise used, or as temporaries declared in the body; and, when
  anything is stored, no reads through pointers;
- loop variables declared by their `for` statements, or not used elsewhere
  in the function (their values after the nest would differ).

`#pragma cc45 optimize(no-loop-interchange)` turns it off for the function
it is in (or, at file scope, for the functions after it), and
`optimize(loop-interchange)` turns it on below `-O4`. `-Roptir` reports each
swap as `[interchange] _f (line N): loops over i and j interchanged`.
`test_interchange_xemu.c` checks the results of nests it swaps and of nests
it must leave alone.

## Optimization levels (cc45)

Each catalog optimization has a level from which it is on
(`OptimizationCatalog::isEnabledAtLevel`); `-f`/`-fno-` override it.

| Option | Level | Effect |
|---|---|---|
| `-O0` | 0 | No IR passes, no automatic inlining, no SAC slot sharing; SAC entries copy their parameters inline (no `zp-args`, no `float-copy-call`) |
| `-O1` | 1 | The IR passes, `sac-slot-sharing`, `frame-slot-sharing`, `zp-args` (in the ZP convention only at `-Os`, #1369), `float-copy-call`; the IR in the object for ln45's link-time code generation (`-flto`, #1052) |
| `-O2` (default) | 2 | `-O1`, automatic inlining of small functions, pointers kept in instruction operands (`inline-vars`, #776), and `auto-striped`, `loop-pointer-bound`, `loop-index-fold`, `addr-elem-split`, `const-arg-clone`, `static-inline`, `scalar-promotion`, `strict-aliasing`, `known-bits`, `peel-loop-exits`, `loop-unroll-small`, `cold-loop-arms` |
| `-O3` | 3 | `-O2` for speed: `zp-args` and `float-copy-call` off (inline copies), string compares with literals inline up to 8 bytes (not 1), `strcpy(d, "lit")` as `memcpy` (for `--target=c64`; the MEGA65 has it from `-O2`), `stridx` tries inline (the string builtins above) |
| `-O4` … `-O9` | 4–9 | `-O3` and loop interchange and loop unrolling. Identical output for all of them (the catalog entries for higher levels are not implemented) |
| `-Os`, `-Osize` | 2 | `-O2` with `-fmul-call` (multiplications as library calls), `-fno-rotate-loops` (unless `-frotate-loops`), `-fno-inline-vars` (unless `-finline-vars`), and `loop-fill`, `loop-pointer-bound`, `loop-index-fold`, `const-arg-clone`, `loop-unroll-small`, `peel-loop-exits`, `cold-loop-arms`, `static-inline` and `strict-aliasing` off unless switched on; ca45 gets `-Os`, and ln45 inlines into the program only where no larger (`CC45_OPT_SIZE`, #1086) |
| `-Ospeed` | 3 | `-O3` and `-ffast-float=1` (float `+ - * /` and comparisons by the RAM routines of `float_fast.s45`, `__ffast_add` …, about twice as fast as the ROM's and about 1 KB; `-ffast-float=0` / `-fno-fast-float` keeps the ROM's, `__float_add` …, which the library calls through its own map switch `__float_romcall`, #614) |
| `-O` (no digit), any other `-O<text>` | 0 | **Same as `-O0`** (not `-O2`), with a warning (#1004): `unknown optimization level '-Ospace' (using -O0; did you mean -Os?)`; other compilers' spellings get a suggestion (`-Ospace`, `-Osmall`, `-Oz` → `-Os`; `-Ofast` → `-Ospeed`; `-Og` → `-O1`); `-O` alone: `'-O' without a level is -O0 here (gcc and clang take it as -O1)` |

Only the first digit counts (`-O10` is `-O1`, with a warning naming the level used). The level is **not** passed on to
ca45 (only `-Os` is), and does not turn constant folding, dead static removal,
devirtualization or SAC on or off.

## Inlining

A function is an inline candidate when it is not variadic, `__interrupt` or
`__naked`, does not return a struct/union/float through the hidden `__sret`
pointer, takes no aggregate by value, and one of these is true:

- automatic inlining is on (`-O2`+ or `-finline-functions`),
- it is declared `inline` (or `__inline`, `__inline__`),
- it has `__attribute__((always_inline))` / `__forceinline`,
- it is a struct method with at most 3 statements.

Unless it is `always_inline`, a function is never inlined when its body
contains inline asm (which may name the parameters, `@_p_x`), labels or
`goto`, nested function definitions, `static` locals or variable-length
arrays, when a parameter is a variable-length array (`int a[2][n]`), or when
it takes the address of a parameter (`&x`): each of these needs the
function's own frame, symbols or a single copy. The inlined `return` value
has the inlined function's return type, the inlined body sees its own
parameters and locals and the globals (never the caller's locals), and a
parameter the body assigns becomes a local variable of the caller.

It also needs at most 20 body statements (`INLINE_MAX_STMTS`) and, after IR
generation, at most `max_inline_ir_size` IR instructions (default **11**).
`always_inline` skips both size limits; `__attribute__((noinline))` always
wins (and with both, cc45 warns and ignores `always_inline`). A recursive
`always_inline` function warns and is called normally; any other function
that calls itself is never inlined, into itself or its callers (#1013). Once all calls to a
`static` function are inlined, the function body is removed.

Inlining can make the program larger or smaller. One-step PRG sizes (bytes;
toolchain of 2026-12-05, `HOME` without a cc45.conf):

| File | `-O0` | `-O1` (IR passes) | `-O2` (IR passes + inlining) |
|---|---|---|---|
| `src/test-resources/test_phase91_validation.c` | 486 | 458 | 457 |
| `src/test-resources/test_phase91_tuning.c` | 766 | 759 | 693 |

Use `-O1`, `-fno-inline-small-functions` or `-fmax-inline-ir-size=0` when
inlining costs space (`-O2 -fmax-inline-ir-size=0` produced output identical
to `-O1` for `test_phase91_validation.c`). The limit also applies to `inline`
functions; only `always_inline` bypasses it.

## Options that control optimization

| Option / pragma | Default | Effect |
|---|---|---|
| `-O<n>` | `-O2` | See above |
| `-f<name>` / `-fno-<name>` | per level | Switch one optimization (see [Optimization switches](#optimization-switches)) |
| `#pragma cc45 optimize(<name>, no-<name>, …)` | — | Switch IR passes for the functions defined after it |
| `#pragma cc45 optimize(off)` / `optimize(on)` | — | `#pragma cc45 optimize(off)` … `optimize(on)`: the functions defined between them compiled as written, to read their code before and after optimizing or to step through it: no IR pass (nor dead-temporary removal, loop interchange), no inlining of them into callers or of calls inside them, and ca45's passes (redundant loads, branch inversion, tail calls, tail merging, sequence extraction, …) leave their code alone (cc45 puts it between `.noopt_start` and `.noopt_end`). Inside a function body, for that function only. What code generation always does (constant folding of the source, its choice of instructions) stays; the other functions are optimized as usual (`test_noopt_xemu.c`). |
| `--future` | off | Warn when an optimization that is not implemented is requested |
| `-Roptir` | off | Report the IR passes' changes on stderr |
| `-finline-functions` | off | Automatic inlining even at `-O0`/`-O1` (same as `-finline-small-functions`) |
| `-fmax-inline-ir-size=N`, `#pragma cc45 max_inline_ir_size(N)` | 11 | Largest inline candidate in IR instructions |
| `-fmax-unroll-bytes=N`, `#pragma cc45 max_unroll_bytes(N)` | 128 | Largest estimated unrolled code for vector-extension operations and for loop unrolling |
| `-ffast-float=0\|1` (`-ffast-float` alone is `=1`; `-fno-fast-float` is `=0`) | 0 (`-Ospeed`: 1) | 1: float `+ - * /` and comparisons by RAM routines (`__ffast_*`), not the ROM's (`__float_*`); any other level is an error |
| `-fmul-call` / `-fno-mul-call` | outside loops | Multiplications as calls of `__mul16` / `__mul32`: every one (`-fmul-call`, `-Os`) or none |
| `-fno-zp-locals`, `-fzp-locals-max=N` | on, 16 | The functions' base-page blocks (`$80`–`$F1`) off, or their size in bytes (0 = none) |
| `-fzp-plan=FILE` | — | The blocks' variables as `ln45 --zp-plan-out=FILE` chose them program-wide (#304) |
| `__attribute__((always_inline))`, `__forceinline` | — | Inline regardless of size limits |
| `__attribute__((noinline))` | — | Never inline |
| `-fstaticalloc` / `-fno-staticalloc` | on | SAC on/off |
| `#pragma cc45 recurse` | — | Next function uses a stack frame instead of SAC |
| `-fzpcall` / `-fno-zpcall` | ZP | Calling convention |
| `CC45_DUMP_IR=1` (environment) | — | Prints the final IR to stderr (debugging aid) |

The pragma forms accept `max_inline_ir_size(N)` and `max_inline_ir_size N`
(same for `max_unroll_bytes`) and apply from that point in the file.

## Assembler optimizer (ca45)

`cc45 -c` and the one-step build write the assembly to a temporary file and run
`ca45 temp.s45 -c -o out.o45` without an `-O` option (only the `-P` options of
the [switches](#optimization-switches) given, and `-Os` for cc45's `-Os`), so ca45 uses `-O2`. `cc45 -S` output is **before** this pass.

ca45 levels: `-O0` disables all passes; `-O1`, `-O2` and `-O3` enable the same
set (`OptimizationFlags::fromLevel` only distinguishes level 0; the pointer
field caching pass below runs from `-O2`). Individual
passes: `-P<Name>` / `-PNo<Name>` (case-sensitive, applied in command-line
order after `-O`). `-Roptimizer` prints every change
(`opt: file:line: [tag] ...`).

| `-P` name | Tag in `-Roptimizer` | What it does |
|---|---|---|
| `TailCall` | `tail-call` | `JSR x` + `RTS` → `JMP x`. When the `RTS` is a branch target (cc45's `@__return:`) it is kept and only the `JSR` becomes a `JMP`. `.loc` lines between them do not count: cc45's `jsr x` / `.loc` / `bra @__return`, the `bra` an `RTS` by `jump-rts`, is a `JMP x` too (#1122). cc45 writes its own tail calls as `jmp` already (a call with nothing after it but the return, in a function whose return is a plain `rts`); the pass is for hand-written assembly |
| `NoOpBra` | `no-op-bra` | Removes `BRA` to the next instruction (other labels and line info may lie between it and its target) |
| `BranchInvert` | `branch-invert` | `Bcc skip / BRA target / skip:` → inverted branch |
| `JmpBra` | `jmp-bra` | `JMP` → `BRA` when in range |
| `CmpElimination` | `cmp-repeat` | A `CMP`/`CPX`/`CPY`/`CPZ` at a label that only one conditional branch reaches, that branch right after the same compare, with no fall into the label: the flags are still that compare's (#341) |
| `RedundantLoad` | `dead-store` (base page) | A store into the proc's own base-page block (`.zar`), or in a cc45 proc into the register pool, that nothing in the proc reads is dropped (#341), and one that every path from it overwrites or leaves the proc by `rts`/`rti` before reading (#348; branches inside the proc are followed both ways, while a call, a jump out, a long or bit branch keeps the byte; not in a proc with subroutines of its own, `bsr __seqx_N`: their `rts` returns into it). 16/32-bit operations (`ora.16 .AX, $34`), a product or quotient of the registers (`mul.16 .AX, #35`) and a load into them (`ldax #_tab`) read their operands. `sxt.8` / `sxt.16` read no byte (#1272). A labelled store stays (its label may start a SeqExtract routine). An imported table, or one of the file's own code, data or bss (not its `zp` segment), indexed (`lda _tbl,y`; in an object its value is an offset until linked, #827) and the immediate of an imported symbol or of a label of the file's own code, data or bss (`adc #<_map`) are not reads of the block (#542, #544: an absolute address is never the relocated base page); the liveness of the base page across branches treats such an immediate the same way, and `sta $30+1` (an expression, assembled as a 2-byte base-page store) as a store of `$31` (#1131). Registers known at a branch include a byte they were stored to (`sta k` then `bne @l`: at `@l`, A is `k`); a local label that only forward branches reach, two or more (`beq @else` / `bcc @else` of a 16-bit compare), starts with what the registers hold at all of them: the same constant or the same base-page byte. Test `test_branch_liveness_xemu.c` |
| `JmpBra` | `jump-rts`, `jump-chain`, `dead-rts` | Jump threading (#340): a `BRA`/`JMP` to an `RTS` becomes the `RTS`; a branch to a `BRA`/`JMP` goes to its target (a relative one when in range); an `RTS` right after a `JMP`/`BRA`/`RTS` whose labels are local and named nowhere is dropped (not in a proc that branches by `*+n`). `endproc` adds no `RTS` after a final `JMP`/`BRA` either |
| `JSRRelocate` | `jsr-bsr` | `JSR` → `BSR` when the target is a resolved, non-relocatable label within ±32 KB (rare in `-c` objects) |
| `DeadStore` | `dead-store` | Removes dead `STW.SP` stores |
| `CmpElimination` | `cmp-elim`, `flag-test` | Removes `CMP #0` when flags already reflect the value — not when the carry it sets may be read: forward past what leaves C alone (loads, stores, transfers, `INX` …, `BEQ`/`BNE`/`BMI`/`BPL`/`BVS`/`BVC`) to what reads it (`BCC`/`BCS`, `ADC`/`SBC`/`ROL`/`ROR`/`PHP`: kept; `lda $lo` / `ldx $hi` / `cmp #0` / `txa` / `sbc #1` is a 16-bit compare) or sets it (`CLC`, `CMP`, `ASL` …: removed); a label, call or simulated instruction counts as a read (it looked at only the first instruction after the branches), but the `rts` of a cc45 function whose caller reads no flags (no `.var cc45.retnz`) does not, with a label on it or not (#1129). Also removes a flags test that changes nothing (`ORA #0`, `EOR #0`, `AND #$FF`: N / Z only) when the flags reflect A; when an `LDX`/`LDY`/`LDZ #imm` came between A's `LDA` and the test (a byte widened before it is tested, only stores between them and the test), the load moves before the `LDA` (not indexed by that register) and the test goes |
| `FCmpOpt` | `fcmp-opt` | Float compare result tests (`CMP #$FF` → `BMI`/`BPL`) |
| `RedundantLoad` | `redundant-load`, `store-transfer`, `const-store` | A constant stored from a register that holds it (#1130): `lda #k / sta m` (base page or absolute) with X, Y or Z holding k is `st<R> m` when A is not read after the store before it is written again (straight code; a branch, call or return counts as a read) nor the flags the `lda` set; with no register holding k and k stored again further on in straight code, the first `lda #k` becomes `ld<R> #k` for a register not read after it (Z, Y, X; at an `rts` what the proc returns), so a field-by-field fill is `ldz #0` once and `stz` for each zero (test `test_const_store_xemu.c`, `test_assembler.sh`). Any `ld<r> #k` with another register q holding k goes when every read of r until it is written again (or an `rts` that does not read it) is a plain store, q unchanged up to the last: the stores become `st<q>` (#1138: `ldx #1 / stx m` with A 1 is `sta m`; no label but one before the `rts`, no branch or call, N/Z not read, not a store of an `stq` run; tests `test_const_store.s45`, `test_const_store2_xemu.c`). A load of a zero-page slot that another register holds the value of (stored from it, both as they were since) becomes a transfer (`TAX` … `TZA`, 1 byte, the same N / Z); when the value stored from a register changed since, the transfer goes right after the store and the load disappears, if the register loaded is neither read nor written between (no label, call, branch or simulated instruction, no write through a pointer or an index) and N / Z are not read after it (or nothing between sets them). Removes `LDA/LDX/LDY/LDZ` when the register already holds the value (what A/X/Y/Z hold carries into a local label reached only by one branch: from a forward branch, or from a backward one when a referenced label lies between them, #138), unless its N/Z may be read (the flags reflect another value and a branch, `PHP`, jump, return or call may read them; N/Z reflect A after a load or transfer into it, and after `ADC`, `SBC`, `AND`, `ORA`, `EOR` and the accumulator's shifts, `INC A`, `DEC A`, `NEG`, #1121). A load of what was just stored from the same register (`sta x` / `lda x`, only other stores of that register and `.loc` lines between, no label) goes too, for any base-page or absolute `x` outside `$D000`-`$DFFF`, a variable's symbol as well as a number (#1121). Also removes an `LDX #imm` (cc45's zero extension of a byte used as a byte) when neither X nor the N/Z flags it sets are read on any path before they are written again: a liveness of X and N/Z over the file's statements, following branches and jumps to its labels, and, from a cc45 function, a `jsr` to another cc45 function of the file (not weak) into the callee (what is live before the call: what the callee reads from its entry and what is live after it; #1129); cc45's `.loop`, `.loop_vars`, `.sac`, `.local`, `.zar` and `.dbg_var` lines are no code; another call, a return, simulated instruction (but `ldax #v`), Q instruction (but `ldq`), X-indexed operand, jump through a pointer or to a label not in the file, data or `.segment` counts as reading both (#321; pfest: 214 fewer, 434 bytes) |
| `StoreLoadPair` | `store-load-pair` | Store/load pair simplification on ZP |
| `PreserveXSP`, `TSXRedundant` | `preserve-x-sp`, `tsx-redundant` | Avoid reloading X from SP |
| `TailDedup` | `tail-dedup`, `tail-dedup-suffix` | Merges identical tail sequences. A base-page operand of a proc with a `.zar` block is relocated against that proc's own block, so it matches only tails of the same proc (#327: a merged tail read another function's base-page bytes); an operand naming a local label (`@l`, a label inside a proc) matches only the same label (#827: two procs' `bne @l` were one tail) |
| `QuadMove` | `quad` | `sta x` / `stx x+1` / `sty x+2` / `stz x+3` (base page or absolute) → `stq x` (4 bytes instead of 8, 5 instead of 12); the same loads → `ldq x` when nothing reads N or Z before they are set again (a label on the instruction that sets them does not matter: this path runs it first; label-only lines and `.loop` tags passed over, #1133). Before SeqExtract, so a run it takes into a routine is already one `stq` |
| `SeqExtract` | `seq-extract` | Extracts a run of 3 to 8 instructions (6+ bytes) repeated in one proc into a routine before its `endproc` (`BSR` calls), the runs taken by the bytes all their occurrences save (a long repeated run before its own prefixes; a short one repeated often as well as a long one); cc45 `-fno-seq-extract` turns it off (benchmark: 98 bytes smaller, ~0.5% slower, with 4-instruction runs only) |
| `LoopRegs` | `loop-regs` | A loop's byte values in X / Y / Z (#827): cc45 (`IRCodeGen::planLoopRegisters`) finds each innermost natural loop with no call or inline asm (`ir::naturalLoops`: dominator-based, a rotated loop's header is its test) and names its byte values in the register pool or the function's own base-page block (`.zar`, #1272), counters (stepped by a constant and compared) first (`.loop_vars`), tagging each block with its loop (`.loop N`); ca45 (`promoteLoopRegisters`, after Pass 2b) picks for each the register the loop's code leaves alone and nothing reads after the loop, rewrites its accesses (`lda` → `txa`, `sta` → `tax`, `inc` → `inx`, an index load `ldy b` dropped when every `,y` read finds Y holding b), loads it at the loop's entries where the loop reads it (`ld<R> #v` when it was just set from a constant) and stores it at the exits (once at an exit target only the loop reaches), and drops a `t<R>a` where A holds the register already. A counted loop (#1140), cc45's `while (n--)` over a byte of the proc's own or of its parameter block (`$10`-`$2F`, ZP convention) that the body does not read (`bra Lc / Lb: dec b / body / Lc: lda b / bne Lb`), gets the counter in X (Y when the body uses X), tested once on the way in and stepped at its end: `ldx b / beq Lx / Lb: body / dex / bne Lb / Lx:` (1 byte less, `dex` for `dec b / lda b` in each pass); the body has no call and branches only inside, to the test (a `continue`: X is b + 1 in the body, so `dex` there tests what `lda b` did) or out after the loop, where the register, b and A are not read (the flags are as `lda b` left them: Z set, N clear), and A not read where the body starts; X, Y or Z (`lda b / taz`: no base-page `ldz`) not read after the loop. A `__budget`'s `.loopbound N` on `Lc` moves to `Lb`, now the loop's first instruction, as `N - 1` (a count of 0 ends the loop on the way in; `-Roptimizer`: `.loopbound 41 @while_cond0 -> 40 @while_body1`), and `Lx` is in the symbol table from the start, so `exact`'s padding round finds it (#1174). A ZP-convention function's byte parameters (`$10`-`$2F`) are candidates too: one only read in the loop is loaded once and not stored back (with `-Os` only where no larger), a store back is left out where the byte is dead, and a counted loop's counter is left to the counted rewrite unless the body reads it. The loop may hold `cmp.16 .AX, mem` / `#imm` and `sxt.8` (A and X only); a byte the loop only stores, or reads only by an `lda` just after its `sta`, gets no register (#1272). The register is picked once the loop's code exists, so the code generator needs no knowledge of it. c-bench-64 `crc8`: the crc in X, the bit counter in Y, 2.3 s → 1.8 s; the library 215 bytes smaller (on at `-Os` too); cc45 `-fno-loop-registers`, ca45 `-PNoLoopRegs`, `CC45_NO_LOOP_REGS=1` (no tags), `CA45_NO_LOOP_REGS=1`. Test `test_loop_regs_xemu.c`, `test_far_seg_xemu.c` (counted loops), `test_loop_inv_xemu.c` (invariants, counters in Y / Z, inc / dec pairs), `test_assembler.sh` |
| `StrengthReduction`, `AlgebraicSimplify`, `TypeNarrowing`, `BranchFold`, `CSE`, `LICM`, `CopyChains`, `AddrElemFusion` | — | Accepted, **no effect** (IR-level flags; ca45 has no IR) |

At `-O2` and above ca45 also runs the variable-size field pointer caching
pass (`variableSizeOpt`, Phase 96.4, on the metadata directives of such
arrays); it has no `-P` name.

cc45 has no option for the ca45 level, but the ca45 it runs reads ca45's own
configuration: `CA45_OPTIMIZE=0 cc45 -c x.c -o x.o45` assembles without the
peephole passes, and so does `-O0` in `.ca45rc` (or
`~/.config/m65/ca45.conf`). (This used to fail with `Failed to open input
file: x.o45`; it works with the toolchain of 2026-11-18.) To assemble with
other ca45 options, or to see both forms, run the steps yourself:

```bash
cc45 -S -O2 prog.c -o prog.s
ca45 -O0 -c prog.s -o prog.o45          # or: ca45 -PNoRedundantLoad -c ...
ln45 -basic -o prog.prg prog.o45 lib/build/c45.lib
```

## Optimization switches

Every optimization of the catalog has a switch `-f<name>` / `-fno-<name>`; the
name may also be written with underscores. Later switches win; a switch wins
over the `-O` level. What a switch does depends on how the optimization is
implemented:

| Name | Implemented as | On from |
|---|---|---|
| `ipa-pure-const`, `const-args`, `param-narrowing`, `strength-reduction`, `algebraic-simplify`, `type-narrowing`, `assume-facts`, `branch-folding`, `cse`, `loop-invariant-code-motion`, `loop-fill` (not at `-Os`), `loop-strength-reduction`, `loop-count-down`, `count-down-byte` (not with `-g`), `copy-propagation`, `addr-elem-fusion`, `sink-increments`, `sink-load-ops`, `post-increment-sink`, `rotate-loops`, `reorder-blocks` | IR pass ([IR passes](#ir-passes)); also per function by pragma | `-O1` |
| `loop-pointer-bound`, `loop-index-fold`, `const-arg-clone`, `loop-unroll-small`, `cold-loop-arms`, `static-inline`, `strict-aliasing`, `peel-loop-exits` (not with `-g`) | IR pass ([IR passes](#ir-passes)); also per function by pragma | `-O2` (not at `-Os`) |
| `addr-elem-split`, `scalar-promotion`, `known-bits` | IR pass ([IR passes](#ir-passes)); also per function by pragma | `-O2` |
| `auto-striped` | IRBuilder (`IRBuilderStriped.cpp`: `scanAutoStriped`, `autoStripe`, #1272): a `static` array used only as `a[i]` / `a[i].m` / `sizeof`, with run-time indexes at least as many as constant ones, kept as `__striped` ([striped-arrays](striped-arrays.md)); file-wide only | `-O2` (and at `-Os`) |
| `inline-small-functions` | IRBuilder inlining (`-fno-` also overrides `-finline-functions`) | `-O2` |
| `inline-vars` | Code generation (#776): a pointer a loop indexes kept in the operands of the instructions that use it ([inline-vars](inline-vars.md)); also per function by pragma | `-O2` (not at `-Os`) |
| `devirtualization` | IRBuilder | `-O0` |
| `builtin` | IRBuilder: the string builtins (`strlen`, `strcmp`, `strncmp`, `strcpy`, `stridx` of literals; the table above); `-fno-builtin` turns them off | `-O0` |
| `loop-idioms` | IRBuilder (`IRBuilderLoopIdiom.cpp`, #323): copy and fill loops of arrays as calls of `memmove` / `memset`; see [cc45.md](../bin/cc45.md) | off at every level: only with `-floop-idioms` |
| `sac-slot-sharing` | Code generation: SAC locals never live together share storage ([IR passes](#ir-passes)), in the function's base-page block too (#65); file-wide only | `-O1` |
| `frame-slot-sharing` | Code generation: a stack frame's locals never live together share its bytes (#65); file-wide only | `-O1` |
| `zp-args` | Code generation (#359): a SAC function's entry from another file copies its parameters into its storage through `__zp_args` / `__sac_args` and a list (3 bytes a parameter) instead of `lda` / `sta` (which is about 300 cycles a call faster); also per function by pragma (`optimize(no-zp-args)`) | `-O1`, off from `-O3` / `-Ospeed` |
| `float-copy-call` | Code generation (#485): a file with at least 14 copies of a float between places outside the base page (`__float_a`, `__float_b`, variables, constants) makes them `jsr __f32cpy` with the two addresses after it (`lib/stdlib_asm/f32cpy.s45`, 54 bytes, linked once; 7 bytes a copy, not an 11-byte loop; about 140 cycles a copy more; when they save more than their 90 bytes, a copy into `__float_a` / `__float_b` or out of `__float_a` is `jsr __f32lda` / `__f32ldb` / `__f32sta` with the one other address, 5 bytes, and one into `__float_a` right before one into `__float_b` is `jsr __f32ldab` with both sources, 7 bytes for the two; `CC45_NO_F32LD=1` keeps `__f32cpy`); a float read through a pointer into `__float_a` / written from it is `jsr __f32ldp` / `__f32stp` with the pointer in A/X (3 bytes, not the 14 of `sta`/`stx` and the loop), each when two or more of its kind in the file have the pointer just computed (six stores in all also do), then for every one of that kind (`CC45_NO_F32PTR=1` keeps the loops); a copy with a side in the base page (a register-pool temporary or a function's base-page block, #1003) is `jsr __f32ldaz` / `__f32ldbz` (into `__float_a` / `__float_b`), `__f32staz` / `__f32stbz` (out of them), `__f32cpzz` (base page to base page), `__f32cpwz` / `__f32cpzw` (from / to another address) with the base-page address as one byte (ca45 `.bpbyte`, relocated as an operand is) and any other address as a word: 4 to 6 bytes, not 11, about 150 cycles a copy more (`lib/stdlib_asm/f32cpz.s45`, 125 bytes, linked once), when the file's copies save more than that (`CC45_NO_F32CPZ=1` keeps the loops; astrocrash's overlay code 6.8 KB smaller). Each kind is used only when the file's copies pay for its helpers' code on their own; `-ffloat-copy-call=always` uses them whatever the file's count (for a program that links them anyway), `=never` is `-fno-float-copy-call`, `=auto` the rule by the count (#1008). Except at `-Os` (and with `=always`), a copy inside a loop (a label and a later branch back to it in its proc) stays a loop, as multiplies are calls only outside loops (pow's `tmp *= x`, #1403) | `-O1`, off from `-O3` / `-Ospeed` |
| `tail-call-optimization`, `branch-inversion`, `jump-optimization`, `redundant-load-elimination`, `dead-store-elimination`, `seq-extract`, `loop-registers` | ca45 pass: cc45 passes `-P<x>` / `-PNo<x>` (`TailCall`, `BranchInvert`, `JmpBra`, `RedundantLoad`, `DeadStore`, `SeqExtract`, `LoopRegs`) to ca45; file-wide only | ca45's default (always) |
| `constant-folding`, `dead-code-elimination`, `frame-pointer-optimization` | Part of code generation, always on: `-fno-` warns *"cannot be disabled"* | always |
| `loop-interchange` | AST pass before IR generation ([Loop interchange](#loop-interchange)); also per function by pragma | `-O4` |
| `loop-unrolling` | IR pass ([Loop unrolling](#loop-unrolling)); also per function by pragma | `-O4` |
| `cross-function-inlining`, `co-optimization`, `procedure-inlining`, `interprocedural-optimization` | **Not implemented**: accepted and ignored; with `--future` cc45 warns *"optimization 'procedure-inlining' is not implemented yet; -fprocedure-inlining has no effect"* | — |

`#pragma cc45 optimize(no-licm)` (or `optimize(cse, no-copy_propagation)`,
`optimize cse`) overrides the command line for the IR passes it names. Inside
a function body it applies to that function; at file scope it applies to the
functions defined after it, until another `optimize` pragma changes the same
pass. Only IR passes can be switched per function. Naming any other
implemented optimization is accepted when it asks for it to be on (it is on
anyway); `no-` of a ca45 or IRBuilder one warns that it applies to the whole
file, `no-` of an always-on one warns that it cannot be disabled, an unknown
name warns, and an unimplemented one warns with `--future`.

Any other unknown `-f…` (or other `-…`) option gives *"cc45: warning: unknown
option '-f…' ignored"*.

## Options that do nothing

| Option | What happens |
|---|---|
| `#pragma cc45 unroll [N]`, `#pragma cc45 unroll_default N` | Turned into a directive that nothing reads; no effect |
| `--emit-ir` | Parsed, never used. Use `CC45_DUMP_IR=1` for IR (`-Rcodegen` annotates the assembly: [cc45.md](../bin/cc45.md)) |
| `--pragma <p>` | Parsed into `cliPragmas`, never used: the pragma is not injected |

## Configuration file

cc45 reads `~/.config/m65/cc45.conf` (`$HOME/.config/m65/<program>.conf`, so
`cp45` reads `cp45.conf`) and puts its tokens **before** the command-line
arguments, so the command line wins (`-O0` in the file, `-O2` on the command
line → `-O2`).

- A line whose **first character** is `#` is a comment; blank lines are skipped.
- A `#` later in a line is not a comment: `-O0  # note` yields the tokens
  `-O0`, `#`, `note`. The extra tokens become a (later overwritten) input file
  name, so they are silently ignored as long as the command line names a source file.
- Tokens are split on spaces/tabs; `'...'` and `"..."` group.
- Unknown options starting with `-` warn and are ignored.

Example:

```
# ~/.config/m65/cc45.conf
-O1
-fmax-unroll-bytes=64
```

## Checking it yourself

```bash
cc45 -S -Roptir t.c -o t.s                                           # what the IR passes did
cc45 -S -O1 t.c -o t1.s ; cc45 -S -O2 t.c -o t2.s ; diff t1.s t2.s   # what -O2 adds
cc45 -S -O4 t.c -o a.s ; cc45 -S -O9 t.c -o b.s ; cmp a.s b.s        # identical
cc45 -c -O2 t.c -o t.o45 ; nm45 -s t.o45                              # segment sizes
nm45 -f t.o45                                                         # zp_call / leaf / clobbers per function
objdump45 -d t.o45                                                    # final code after ca45
cc45 -S t.c -o t.s ; ca45 -c -Roptimizer t.s -o /dev/null             # ca45 peephole report
CC45_DUMP_IR=1 cc45 -S t.c -o /dev/null                               # IR after the IR passes
```

A personal `~/.config/m65/cc45.conf` changes the default level; run with
`HOME=/some/empty/dir` to compare against the built-in defaults.
