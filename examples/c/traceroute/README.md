# traceroute

The routers on the way to a host over the MEGA65's Ethernet port (`<net.h>`), like the traceroute command. The host
and the most hops come from the BASIC line, after `:REM` (in `main`'s `argc` / `argv`):

```
RUN "TRACEROUTE" : REM WWW.CNN.COM
RUN "TRACEROUTE" : REM 8.8.8.8, 20
```

It starts the network (DHCP), looks the name up (DNS), then sends ICMP echo requests with a time to live of 1, 2,
3 ... (`net_ping_ttl`, as `traceroute -I` and Windows' `tracert`): each router where one runs out answers "time
exceeded", and `net_ping` gives its address and the round trip. Three requests a hop (`*` when no answer came in 2 s);
the host's echo reply ends it, a destination unreachable is marked `!H`, `!N` or `!P`. Any key stops it early.

```
make              Build traceroute.prg and traceroute.d81
make clean        Remove build artifacts
```

Without a disk: send it with `etherload -r traceroute.prg` and type `RUN : REM WWW.CNN.COM`.

More: [doc/examples](../../../doc/examples/README.md#traceroute).
