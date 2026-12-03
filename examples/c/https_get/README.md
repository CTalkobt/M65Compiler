# https_get

A page over HTTPS from a MEGA65: `<tls.h>` (TLS 1.3, ChaCha20-Poly1305, X25519) over `<net.h>`'s TCP. The host and
path come from the BASIC line, after `:REM`:

```
RUN "HTTPSGET" : REM EXAMPLE.COM/
```

It runs DHCP and DNS, connects to port 443, runs the TLS handshake (about 3.5 s), sends an HTTP/1.0 GET and prints the
response until the server closes. The server's certificate is not checked: the connection is private from someone
listening, not from someone answering in the server's place.

```
make              Build https_get.prg and https_get.d81
make clean        Remove build artifacts
```

More: [doc/examples](../../../doc/examples/README.md#https_get).
