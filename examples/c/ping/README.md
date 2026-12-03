# ping

ICMP echo to a host over the MEGA65's Ethernet port (`<net.h>`), like the ping command. The host and count come
from the BASIC line, after `:REM` (in `main`'s `argc` / `argv`):

```
RUN "PING" : REM WWW.CNN.COM
RUN "PING" : REM 192.168.1.1, 10
```

It starts the network (DHCP), looks the name up (DNS), sends an echo request of 56 data bytes a second (4 unless a
count is given), prints each reply's time and then the statistics. Any key stops it early.

```
make              Build ping.prg and ping.d81
make clean        Remove build artifacts
```

Without a disk: send it with `etherload -r ping.prg` and type `RUN : REM WWW.CNN.COM`.

More: [doc/examples](../../../doc/examples/README.md#ping).
