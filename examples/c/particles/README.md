# particles

`<particle.h>`'s emitters on the 320x200 full-colour TGI screen: a fire (the `particle_fire` preset), two torches (a
copy of its style with three fields changed) and fireworks at random (copies of `particle_sparks`, each burst its own
colours, speeds and lives), a pixel each with the byte under it saved and put back, at 50 frames a second.

```
make              Build particles.prg
make check        Build pcheck.prg (300 frames, then reports)
make clean        Remove build artifacts
make run          Build and run in xemu (if available)
```

More, and its screen: [doc/examples](../../../doc/examples/README.md#particles).
