# `lib/src/`: the unbuilt library sources (removed, #981)

`lib/src/` held 14 files, but `lib/Makefile` built only `float_rom.s45`, the float runtime, which is now
`lib/stdlib_asm/float_rom.s45`. The others were in no library. They were removed on 2026-12-05 and can be read from
git history, for example `git show 71ccdd3e:lib/src/idiom_sum16.s45`:

| File | What it was |
|------|-------------|
| `idiom_sum16.s45`, `idiom_find8.s45`, `idiom_count8.s45`, `idiom_dot16.s45` | `__idiom_sum16`, `__idiom_find8`, `__idiom_count8`, `__idiom_dot16`: the routines that `LoopIdiomRegistry.cpp` replaces a summing, searching, counting or dot-product loop with. That pass is in `lib45-phases.a`, which no tool links. A revived loop-idiom pass would need these routines, or new ones, in the library. |
| `float_rom_indirect.s45` | Another float runtime, through the BASIC jump table's `MOVFM` / `MOVMF` instead of the FAC / ARG bytes directly |
| `intwide_rt.s45` | An early `__intN_*` runtime; the library's is `lib/stdlib/intwide.c` |
| `dma_controller.c`, `far_malloc.c`, `far_ops.c`, `stdlib_overloads.c` | Older copies of the `lib/stdlib/` files of those names |
| `joystick.c`, `test_joystick.c`, `sprites.c` | Earlier joystick and sprite code; the library's are `<joystick.h>` over `input_joy` and `stdlib_asm/sprites.s45` |

`lib/stdlib/malloc_opt_hints.md` was removed too. It held estimated (not measured) cycle counts for `malloc` and
`free`, ideas for small-size pools, bucket and buddy allocators, and plans tied to the "Phase 99 / 100" code in
`lib45-phases.a`. The far heap's attic-RAM allocator is a buddy allocator (`far_attic.c`).
