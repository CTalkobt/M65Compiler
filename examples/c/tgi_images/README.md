# tgi_images

`<tgi.h>`'s images: a ball made in the image layout (vertical stripes), stamped with
`tgi_putimage` (masked, scaled with `tgi_putimage_scaled`) and bounced with a save-under
(`tgi_getimage` / `tgi_putimage`).

```
make              Build tgi_images.prg
make check        Build imgcheck.prg (200 frames, then reports)
make clean        Remove build artifacts
make run          Build and run in xemu (if available)
```

More, and its screen: [doc/examples](../../../doc/examples/README.md#tgi_images).
