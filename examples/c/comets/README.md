# comets

`<particle.h>`'s emitters with `<bob.h>`'s software sprites on the 320x200 full-colour TGI screen: five balls (bobs on
`bob_blit`, each one's background saved) bounce, each dragging a fiery tail (an emitter following it, a copy of
`particle_fire` pointed away from its way); two that touch (`bob_hit`) blow up in `particle_explosion` bursts and
come back elsewhere. The frame draws the tails, the balls, the explosions, and erases them in the reverse order, so
every byte comes back as it was.

```
make              Build comets.prg
make check        Build ccheck.prg (300 frames, then reports)
make clean        Remove build artifacts
make run          Build and run in xemu (if available)
```

More, and its screen: [doc/examples](../../../doc/examples/README.md#comets).
