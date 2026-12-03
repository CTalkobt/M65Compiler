# wget

A page over HTTP or HTTPS with `<http.h>`, shown on the screen or saved to a file. The URL (and a file name) come
from the BASIC line, after `:REM`:

```
RUN "WGET" : REM EXAMPLE.COM/
RUN "WGET" : REM HTTPS://EXAMPLE.COM/
RUN "WGET" : REM HTTPS://EXAMPLE.COM/, PAGE
```

It runs DHCP, then `http_get`: DNS, the connection, the request, redirects followed, chunked transfer coding undone.
Each header line is shown as it comes, then the page; with a file name the page goes into a sequential file on drive
8 instead. `HTTP_HTTPS;` links the TLS client, so `https://` works (the server's certificate is not checked).

```
make              Build wget.prg and wget.d81
make clean        Remove build artifacts
```

More: [doc/examples](../../../doc/examples/README.md#wget).
