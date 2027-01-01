# Calling Conventions — Quick Reference

Short summary of [calling-conventions.md](calling-conventions.md). See that
document for details and examples.

## Modes

| Flag | Parameters | Library | Notes |
|---|---|---|---|
| (default) / `-fzpcall` | ZP block `$10-$2F` | `c45.lib` | variadic or >32 bytes of params → stack convention |
| `-fno-zpcall` | pushed right to left, caller pops | `c45_stack.lib` | |
| (default) SAC | locals/params in static BSS | — | `-fno-staticalloc` disables |

`__fastcall__ int f(...)` forces the ZP convention in a `-fno-zpcall` module.
`__regparm` passes the first argument in A or A:X.

## Parameter slots

- `char` takes 2 bytes; `int` and pointers take 2; `long` takes 4; `float`
  takes 5.
- A struct, union or `long long` passed by value is copied by the caller,
  and the copy's address is passed (2 bytes).
- Slots are laid out left to right: from `$10` in the ZP convention, or from
  `SP+3` at entry in the stack convention.

## Return values

```
char / _Bool          A
int / short / ptr     A (lo), X (hi)
long                  A X Y Z (Q)
bool of a __carry function
                      the carry flag (A is not part of it)
struct / union of 1, 2 or 4 bytes of a __regs function
                      A; A X; A X Y Z (first byte in A), no __sret
float, struct, union, long long
                      the caller passes a hidden __sret pointer as the
                      first parameter; the callee writes through it and
                      returns it in A:X
```

## Frames (non-SAC functions)

- A frame exists only if the function has stack temporaries. The frame
  pointer `$FD/$FE` is saved by the callee and set to SP+1 with
  `tsy/tsx/inx/bne/iny`.
- From FP the layout is:
  `[frame bytes][saved FP (2)][return address (2)][stack params]`.
- The frame pointer is never recalculated after calls.
- Locals are accessed with `lda ($FD),y`; the pseudo-ops are
  `ldax.local`, `ldax.param` and `stax.local`.

## SAC

SAC is not used, and the function gets a stack frame instead, for:

- direct recursion (warning; silence it with `#pragma cc45 recurse`);
- recursion through other functions in the same file;
- `__interrupt` and `__naked` functions;
- a runtime `alloca`;
- the function after `#pragma cc45 recurse`.

Variadic functions use SAC too (stack convention; their `...` arguments stay
on the stack, `va_start` reads `<fn>__va`).

Each SAC function has two entries:

- `<fn>` copies the parameters into `<fn>__param_<name>`.
- `<fn>__sac` skips that copy. Stack-mode SAC callers in the same file use it.

ln45 reports an error for a SAC function on a call cycle (tail calls, `JMP`
to a function's entry, count as edges; a cycle of tail calls alone is a
loop and links), or one reachable from an `__interrupt` handler.

## Zero page (program base page `__zp_page`)

```
$06-$07 static chain    $08-$0F scratch (__zp_scratch..4)
$10-$2F ZP parameters   $30-$7F temporaries    $80-$F1 functions' blocks (ln45; from the pool's end)
$F2-$F5 32-bit temp     $F6-$FC library temps  $FD-$FE frame pointer
```

- ROM calls are wrapped as `jsr __bp_rom` … `jsr __bp_prog`; the float
  ROM routines are reached through the library's map switch
  `__float_romcall` (none with `-ffast-float=1` for `+ - * /` and
  comparisons).
- The functions' blocks can be chosen program-wide: `ln45 --zp-plan-out=FILE`,
  then `cc45 -fzp-plan=FILE`.
- An `__interrupt` handler runs on `__zp_page_isr`.

## Stack

The stack is 16-bit, with its top at `$CFFF`. Change it with
`-fstack-top=ADDR` or `#pragma cc45 stack_top(ADDR)`; keep the ROM's page-1
stack with `-fno-stack16` or `#pragma cc45 no_stack16`.

## Mixing modes (ln45)

- A cross-module mismatch, in either direction, gets a bridge thunk:
  `__thunk_s2z_<fn>` or `__thunk_z2s_<fn>`.
- ln45 warns about each thunk (`-Wthunk` is accepted and changes nothing);
  `--no-thunks` makes a mismatch an error.
- A tail call (`JMP`) is bridged only in objects cc45 made; a `JMP` between
  routines of a hand-written object never is.
- Calls through function pointers are not bridged, except a ZP function's
  address taken in a `-fno-zpcall` file (its `__thunk_s2z_<fn>`, #1335).
