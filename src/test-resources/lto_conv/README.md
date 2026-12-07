# lto_conv — calls between calling conventions with LTO (#1055)

The acceptance program of link-time code generation's stage B6
([link-time-codegen.md](../../../doc/architecture/link-time-codegen.md)):
`zp.c` (ZP convention) and `stack.c` (`-fno-zpcall`) call each other with
chars, ints, longs, a pointer, a struct result, a float and a chain of calls
back and forth. Results at `$C0C0`: `01 01 01 01 01 01 AA`.

```bash
cc45 -O2 -flto -c zp.c -o zp.o45
cc45 -O2 -flto -fno-zpcall -c stack.c -o stack.o45
ln45 -basic -v -o conv.prg zp.o45 stack.o45 c45.lib
```

Today (2026-12-07) ln45 bridges the ten calls between the files with thunks
("calling convention mismatch ... (generating thunk)"), with or without
`-flto`, and the program passes. With B6, both objects regenerated, the calls
are made in the callee's convention: no thunk, the same results. Not yet
registered in a test suite.
