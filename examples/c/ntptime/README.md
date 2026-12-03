# ntptime

The network's time (SNTP, `<net.h>`'s `net_sntp`) beside the MEGA65's RTC, and the RTC set from it. The server and
the RTC's time zone come from the BASIC line, after `:REM` (in `main`'s `argc` / `argv`):

```
RUN "NTPTIME"                          the NTP server DHCP gave, else pool.ntp.org; UTC
RUN "NTPTIME" : REM TIME.GOOGLE.COM    that server
RUN "NTPTIME" : REM POOL.NTP.ORG, -5   and the RTC's time zone: hours from UTC (or -3:30, +5:45)
```

It starts the network (DHCP), asks the server, reads the RTC and shows both in the RTC's time zone and how far apart
they are. Y sets the RTC (`clock_settime`) at the start of the network's next second.

```
make              Build ntptime.prg and ntptime.d81
make check        Build ntpcheck.prg: a fixed network time shown, no network (make test runs it)
make clean        Remove build artifacts
```

Without a disk: send it with `etherload -r ntptime.prg` and type `RUN : REM POOL.NTP.ORG, -5`.

More: [doc/examples](../../../doc/examples/README.md#ntptime).
