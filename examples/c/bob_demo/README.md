# bob_demo

`<bob.h>`'s software sprites: ten spinning balls drawn into the TGI page by DMA in depth order with a save-under,
bouncing apart when they touch, and a star on a hardware sprite above them.

```
make              Build bob_demo.prg
make check        Build bobcheck.prg (150 frames, then reports)
make clean        Remove build artifacts
make run          Build and run in xemu (if available)
```

More, and its screen: [doc/examples](../../../doc/examples/README.md#bob_demo).
