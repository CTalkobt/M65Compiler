# lto_cycle — call cycles across files under static allocation with LTO (#1054)

The acceptance program of link-time code generation's stage B5
([link-time-codegen.md](../../../doc/architecture/link-time-codegen.md)):
`a.c` and `b.c` call each other in cycles (even / odd, a recursion that keeps
locals across the calls, a three-function cycle over both files), with no
`#pragma cc45 recurse`. Results at `$C0C0`: `01 01 01 01 AA`.

```bash
cc45 -O2 -flto -c a.c -o a.o45
cc45 -O2 -flto -c b.c -o b.o45
ln45 -basic -o cycle.prg a.o45 b.o45 c45.lib
```

Without LTO (`-fno-lto`) ln45 rejects the link: each function of the cycles "uses
static allocation but is recursive". Built with `-fno-staticalloc` (stack
frames) it passes in both conventions. With B5, ln45 sees the cycles in the
program's IR and gives those functions stack frames, as cc45 does within one file.
Registered in `src/test/test_lto.sh` (both conventions, with and without inlining; and without IR, the link error).
