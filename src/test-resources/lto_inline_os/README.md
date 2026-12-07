# lto_inline_os

Link-time inlining at `-Os` (#1086), run by `src/test/test_lto.sh` (built only, never run:
`wait_frame` waits for a frame counter nothing changes).

`main.c` calls `lib.c`'s `wait_frame` 17 times. Each inlined copy is about 9 bytes larger
than the call it replaces, so at `-Os` ln45 keeps the calls: the program is no larger than
with `--no-lto`, and `--lto-report` says why (`keep the calls of _wait_frame in main.o45
(-Os: inlined, 153 bytes more)`). At `-O2` all 17 calls are inlined, as before.
