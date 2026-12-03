# weather

The weather in a line, from [wttr.in](https://wttr.in) over plain HTTP with `<http.h>`:

```
RUN "WEATHER" : REM LONDON
```

It runs DHCP, then `http_get("http://wttr.in/LONDON?format=3")` and shows the line that comes back, the place, the
sky and the temperature, its weather symbol (an emoji) as words. Plain HTTP only: without `HTTP_HTTPS` no TLS is
linked, so the program stays small.

```
make              Build weather.prg and weather.d81
make clean        Remove build artifacts
```

More: [doc/examples](../../../doc/examples/README.md#weather).
