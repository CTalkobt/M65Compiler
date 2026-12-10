# lto_isr — cycles given stack frames with an interrupt handler (#1103)

A test of link-time code generation's stage B5 ([link-time-codegen.md](../../../doc/architecture/link-time-codegen.md))
together with an `__interrupt` handler and the overlaid storage of static-allocation functions:

- `a.c`'s `is_even` and `b.c`'s `is_odd` call each other. With LTO, ln45 gives them stack frames, so a raster
  interrupt (`<hw_raster.h>`, three lines a frame) runs them while the main program is in the middle of them.
- The handler also calls `b.c`'s `twice`, which ln45 inlines into it (B7).
- `outer` (static allocation) keeps an array and scalars across a call through the cycle into `b.c`'s `mix`
  (static allocation, an array of its own): their storage must not be overlaid.

Results at `$C0C0`: `01 01 01 01 01 AA`.

```bash
cc45 -O2 -c a.c -o a.o45
cc45 -O2 -c b.c -o b.o45
ln45 -basic -o isr.prg a.o45 b.o45 c45.lib
```

- With `-DISR_LEAF` the handler also runs `down_a`'s cycle. Its static-allocation `leaf_sum` is inlined into
  `down_a` (by ln45) and `down_b` (by cc45), so nothing with static storage is reached: the program links and runs.
- With `-DISR_MIX` the handler reaches `mix` through the cycle, which is the link's error ("reachable from ISR
  handler"). So is `twice` without inlining (`-fno-inline-small-functions`).

The handler multiplies (`down_a`'s `n * n`) while the main program does (`mix`). That found #1108: an `__interrupt`
handler now saves the math unit's inputs. Registered in `src/test/test_lto.sh` (both conventions, `ISR_LEAF`, and
the errors).
