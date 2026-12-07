# lto_inline

Link-time inlining (LTO stage B7, #1056), run by `src/test/test_lto.sh`.

`main.c` calls the functions of `lib.c`. ln45 inlines a function from another object by
cc45's own rule for inlining within one file (the IR record's `inlineCandidate`,
`-fmax-inline-ir-size`): `clampc`, `twice`, `count`, `pick`, `widen` and `get_shelf_x` are
inlined into `main` (`get_shelf_x` reads a global struct's member at an offset, `@_shelf+3`:
`_shelf` becomes an extern of `main.c`'s code, #1084). These are not:

- `get_hidden`: it reads a file-static of `lib.c`, which `main.c`'s object cannot name.
- `get_hidden_field`: it reads a member of a file-static struct, the static named with an
  offset (`@_closet+2`, #1084).
- `next_id`: it has a static local.
- `weak_one`: it is weak, so the link may replace it.

With `-fno-inline-small-functions` on `main.c`, nothing is inlined into it. The
results at `$C0C0` are `01` eight times, then `$AA`.
