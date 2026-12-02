# bob_rrb

`<bob.h>`'s software sprites on the raster rewrite buffer (`bob_rrb`): thirty spinning balls over a TGI picture, each
a GOTOX token and characters in cells after the screen's rows, placed to the pixel by the token's Y offset; nothing is
drawn into the page and nothing erased. A second set of three big balls, made later, is in front.

```
make              Build bob_rrb.prg
make check        Build rrbcheck.prg (150 frames, then reports)
make clean        Remove build artifacts
make run          Build and run in xemu (if available)
```

More, and its screen: [doc/examples](../../../doc/examples/README.md#bob_rrb).
