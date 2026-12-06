# fortune

A small TCP server on the MEGA65 (`<net.h>`): it listens on port 23 (or the port given after `:REM`), greets each
connection with a fortune, then sends back each line typed until `quit`.

```
RUN "FORTUNE"
RUN "FORTUNE" : REM 2323
```

On the PC:

```
telnet <the MEGA65's address>
```

It shows `socket`, `bind`, `listen` and `accept`, and one loop serving several connections: `net_select` waits for
the listening socket (readable when `accept` has a connection), up to three connections and the keyboard together; a
fourth connection is told "Busy" (`NET_SOCKETS(5, 1024)`: a socket spare for it). telnet's option negotiation
(`IAC DO` / `WILL`) is refused, so the client stays in its line-by-line mode, and a 255 in the data is sent back
doubled as telnet wants. RUN/STOP ends it.

```
make              Build fortune.prg and fortune.d81
make demo         The unattended check on a MEGA65 (demo.sh; etherload, UDP port 6666 open on the PC)
make clean        Remove build artifacts
```

More: [doc/examples](../../../doc/examples/README.md#fortune).
