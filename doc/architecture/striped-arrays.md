# Striped Arrays (`__striped`)

**Implemented (#767).** `T __striped a[N]` keeps an array of `N` elements (at most 256) as one `N`-byte *plane* per
byte of `T`: byte `k` of `a[i]` is at `a + k * N + i`. Reading or writing `a[i].hp` is then the index in X and one
`lda` / `sta abs,x` per byte, with no multiply and no pointer:

```c
struct Mob { unsigned char x; unsigned int hp; signed char dy; };
__striped struct Mob mob[4] = { {1, 1000, -1}, {2, 2000, -2}, {3, 3000, -3}, {4, 4000, -4} };

unsigned int get(unsigned char i) { return mob[i].hp; }
```

```
_mob:
    .byte 1, 2, 3, 4, 232, 208, 184, 160, 3, 7, 11, 15, 255, 254, 253, 252
...
_get:
    ldx $10
    lda _mob+8,x        ; hp's high bytes: plane 2
    pha
    lda _mob+4,x        ; hp's low bytes: plane 1
    plx
    rts
```

The same function on a plain array computes `i * 4` and adds it to the array's address.

## What can be striped

- One-dimensional arrays of at most 256 elements, of static storage: file scope, `static` (also a function's
  `static` local) and `extern` (declare the size: `extern __striped struct Mob mob[4];`).
- Any element type: `char` (the layout is then unchanged), integers, `long`, floats, pointers, structs and unions
  (members of members, member arrays).
- `__striped` comes before the type (`__striped int a[8]`), with `static`, `const`, `volatile`, `__zp` (the planes
  in the base page, `lda _a,x` still) as usual.

Errors: a local array that is not `static`; more than one dimension; over 256 elements (a plane is indexed with X);
`__bank(n)`; an initializer with addresses or strings (`const char *names[]`), or of floats as a list (set those at
run time).

## Using the elements

| Code | What it becomes |
|------|-----------------|
| `a[i]`, `a[i].m`, `a[i].m.n`, `a[i].arr[2]` (a constant index into a member array) | `STRIPED_LOAD`: `ldx i` and `lda a+off,x` for each byte (a constant `i`: absolute addresses); a 16-bit value `ldy i` / `lda a+N,y` / `tax` / `lda a,y` (#1272) |
| `a[i] = v`, `a[i].m = v` | `STRIPED_STORE`, the same per byte |
| `a[i].m += v` (every compound assignment), `++` / `--` before and after | the element (or member) read into a hidden local, the operation done there, the local written back |
| a whole struct element: `t = a[i]`, `a[i] = t`, `f(a[i])`, `a[i].pos = p` | copied byte by byte (two at a time) to or from a hidden local |
| `sizeof a`, `sizeof a[0]` | as without the keyword (`N * sizeof(T)`) |

The index is evaluated once. Its low byte is used: an index of `N` or more reads another plane.

An element has no address, because its bytes are a plane apart. These are errors:

- `&a[i]` and `&a[i].m` (*"an element of a __striped array has no address"*);
- `a` used as a pointer: `memset(a, ...)`, `memcpy`, passing the array to a function (*"a __striped array has no address: index it"*);
- a member array as a whole (`a[i].name` given to `strcpy`; its elements at constant indexes are fine);
- bit-field members (not supported).

The loop-idiom pass (fill and copy loops made `memset` / `memmove`) leaves striped arrays alone.

## Implementation

| Part | Where |
|------|-------|
| Lexer / parser | `__striped` / `__striped__` → `VariableDeclaration::isStriped` (`Parser.cpp`) |
| Declarations, initializer layout, element access | `src/main/IRBuilderStriped.cpp`: `declareStriped` (checks, the symbol registered, the constant initializer laid out in planes), `stripedLvalue` (`a[i]`, members, member arrays at constant indexes: the plane offset and the element type), `emitStripedRead` / `emitStripedAssign` / `emitStripedIncDec` (hooked in `IRBuilder::visit` of `ArrayAccess`, `MemberAccess`, `VariableReference`, `UnaryOperation`, `Assignment`) |
| IR | `STRIPED_LOAD` / `STRIPED_STORE` (`IR.hpp`): the index in `src1` / `src2`, the symbol in `asmText`, the first plane's offset in `elemOffset`, the plane size in `stride` |
| Code generation | `IRCodeGen.cpp`: the index in X (`ldx`), each byte `lda` / `sta sym+off,x` (`NEAR_LOAD`'s shape); a 16-bit read with the index in Y, its high byte through `tax` (no `pha` / `plx`) |

Test: `src/test-resources/test_striped_xemu.c` (`test_xemu.sh`, both conventions): the initializer read back and
its planes in memory, writes, compound assignments, `++` / `--`, `long` / float / pointer members, nested members, a
member array, whole elements in and out and by value, a static local array, loops, 200 elements, 16-bit elements read through Y (a computed index, a sum, a reversal). The errors are in
`src/test/test_compiler.sh`.
