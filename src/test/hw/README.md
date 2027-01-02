# Hardware tests (a real MEGA65)

Programs to run on a MEGA65, for the parts of the library that an emulator
does not stand in for: `<net.h>` over the Ethernet port, and checks of the
45GS02 itself. None of them run in `make test` or `make test-xemu`.

They are sent with mega65-tools' etherload, which finds the MEGA65 on the
local network (IPv6 discovery) and resets it to MEGA65 mode first:

```
cc45 -O2 -DPART=1 src/test/hw/net_hw.c -o nethw1.prg
etherload -5 -r nethw1.prg
```

The network ones need `net_hw_peer.py` running on a PC on the same network
(UDP 4567 and 6666, TCP 4568: a firewall must let them in). It answers the
MEGA65's broadcast, echoes UDP and TCP, connects to it for the listen step,
and writes out the lines the diagnostics send with `net_log` (UDP port 6666;
`nc -lu 6666` shows them too) instead of printing everything on the MEGA65's
screen. Broadcasts to a PC on Wi-Fi are now and then lost: a missing log line
is not a failure.

| Program | What it does |
|---|---|
| `net_hw.c` | `<net.h>`, PASS / FAIL per step on the screen. `-DPART=1`: init, DHCP, DNS (example.com), the helper found, UDP echo of 1, 500 and 1000 bytes. `-DPART=2`: init, DHCP, the helper found, TCP to it (3000 bytes echoed), listen / accept (the helper connects, 100 bytes each way). Two programs so that each fits bank 0 with the C stack. |
| `net_hw_dhcp.c` | The driver and DHCP: the PHYs' registers, `net_link`, every frame in and out (`net_tap_rx` / `net_tap_tx`), DHCP decoded, `net_stats`, 10 s of the lease watched; logged with `net_log`. |
| `tcp_hw.c` | TCP step by step (connect, 10 / 600 / 2000 bytes, close, listen), each call's result and the socket's fields (`__net_sk`) reported with `net_log`; the TCP segments of the 2000-byte and listen steps traced by the frame taps. |
| `tls_hw.c` | `<tls.h>`: a handshake with `openssl s_server` on the PC (port 4568, `-www -tls1_3 -keylogfile`), each traffic secret sent to the PC (key log lines: compare with the server's), `GET /` and its first lines; then example.com. Logged with `net_log`. Too large for bank 0 as it is: linked with its TLS and crypto in copied overlays (by hand; the overlay file loaded with `etherload -b 50100`, `--overlay-store=$50100 --overlay-no-load`: a reset overwrites `$50000`'s first page). `-DSMALL_FRAMES`: `NET_FRAME_SIZE(590)`. |
| `tgi3d_hw.c` | `tgi_polygon` and `<tgi3d.h>` timed (#848): polygons 32 times each against `tgi_bar`'s rectangle, a turning cube 64 frames in wireframe, hidden-line and flat shading; logged with `net_log` (`-DPC_IP`, as `run_hw.sh` builds). |
| `report_hw.c` | Any test program run on a MEGA65 with its printed lines sent to the PC (`net_log`, UDP 6666; to one PC: the program's first argument, `RUN "X" : REM 192.168.1.96`, or `-DPC_IP='"a.b.c.d"'` for etherload `-r`, which passes none), so no one has to read the screen: `cc45 -O2 '-DTEST_FILE="../../test-resources/test_x25519_xemu.c"' src/test/hw/report_hw.c -o x.prg`. The `<crypto.h>` tests were run on the MEGA65 this way. |
| `sntp_hw.c` | `net_sntp` (#879): the default server (DHCP's, else pool.ntp.org), time.google.com, pool.ntp.org and an address that does not answer, each call's time; the RTC; logged with `net_log` (`-DPC_IP='"a.b.c.d"'`), the PC's clock to compare. |
| `icmp_hw.c` | ICMP errors (#881): a traceroute to 8.8.8.8 (`net_ping_ttl`), a connected UDP socket to port 9 of the router and of the PC, a TCP connect to 10.255.255.1; the program's `net_icmp_error` calls; logged with `net_log`. |
| `net_irq_hw.c` | `net_irq` (#882): bursts of numbered datagrams from the helper (`D5 05`) while the program is busy for 2 s, counted by a frame tap (each number once, its bytes as sent): without `net_irq`, with it (5 rounds: the ring wraps), with it and polling all the while (what the network delivers), a burst larger than the ring (`rx_lost`), off again; logged with `net_log` (the PC's address the first argument). `net_hw.c` and `tls_hw.c` take `-DUSE_IRQ` too. |
| `tcp_persist_hw.c` | TCP's zero-window probing (#885): 8000 bytes to the helper's port 4570, which reads nothing for 5 s with a 1 KB receive buffer (its window 0); the frame taps count our probes and its zero-window ACKs; the helper checks every byte. Logged with `net_log`. |
| `select_hw.c` | `net_select` (#886): a UDP socket and a TCP connection to the helper's echoes waited on together, each reported as its echo comes; the timeout; writable; the keyboard (a key pressed within 5 s). Run by `run_hw.sh` (any program here that logs with `net_log` and ends with `--END--`: built with the PC's address, the helper started, sent with `etherload -5 -r`, the log followed). |
| `mcast_hw.c` | Multicast and IGMPv2 (#887): joined to 239.255.0.1, the helper's datagram to it taken (UDP `D5 09`), not after `net_leave`; an mDNS responder (224.0.0.251, port 5353) answering A queries for `mega65.local` for 10 s while the helper runs `getent hosts mega65.local` (avahi; UDP `D5 0A`). `run_hw.sh src/test/hw/mcast_hw.c`. |
| `tcp885_hw.c` | TCP's keep-alive, simultaneous open and out-of-order data (#885): `SO_KEEPALIVE` (times shortened to 6 s / 2 s) on a connection to the echo port, idle 20 s, probes and answers counted, the echo after; a simultaneous open with the helper's port 4572 (UDP `D5 07`: it connects at once while we hold off polling for 300 ms, then connect: the SYNs cross); 32000 bytes the helper sends to our listening port 4601 (UDP `D5 08`: the PC connects out, no firewall port needed), checked, segments that came ahead counted. `run_tcp885_hw.sh` does it all unattended (the helper started, the program built with the PC's address and sent with `etherload -5 -r`, the log followed to `--END--`); `--reorder IFACE` (sudo: from your own terminal) reorders the PC's segments with netem for the run. |
| `net6_hw.c` | `<net.h>`'s IPv6 (#889) against the real network, logged with `net_log`. `-DPART=1`: SLAAC (the configuration), `net_ping6` to the router, the PC and 2001:4860:4860::8888, the PC pinging our addresses, a traceroute (`net_ping6_hops`), `gethostbyname2` (example.com; ipv6.google.com, a CNAME), UDP echo of 1, 500 and 1000 bytes, `net_join6` / `net_leave6` (the helper's datagram to ff02::4d36). `-DPART=2`: TCP over IPv6 (3000 bytes echoed), `HEAD /` to example.com's AAAA, listen / accept (the PC connects, 100 bytes each way). `run_net6_hw.sh [IFACE]` does both unattended: `helper6.py` started (UDP 4567, TCP 4568, IPv6 only), the PC's addresses found, each part run by `run_hw.sh`. Needs IPv6 with router advertisements. |
| `ssh_hw.c` | `<ssh.h>` against OpenSSH in a container on the PC (#912): a wrong password then the right one, a shell's 17 KB, its exit status; a non-blocking session. |
| `sshkey_hw.c` | `ssh_auth_publickey` (#939) against OpenSSH in `examples/mega65/c/sshterm`'s container: a key it does not know refused (`EACCES`), the one in `authorized_keys` taken (about 5.7 s), a shell's output and exit status. |
| `sshwin_hw.c` | `ssh_window` (#913): `stty size` 25 80, 30 100, 50 80. |
| `sshexec_hw.c` | A channel without a terminal (#1126, #1127) against OpenSSH in `examples/mega65/c/sshterm`'s container: `ssh_exec("echo hi")`, `ssh_subsystem("sftp")` answering SFTP's INIT with VERSION 3 (its sshd has only `internal-sftp`), `"nonesuch"` refused, `cat` ended by `ssh_eof`, stderr kept by `ssh_recv_stderr` or passed over. |
| `clock_hw.c` | `clock()` sampled each frame for 10 s: steps other than +1 logged (#863). |
| `negq_hw.c` | What `$42 $42 $42` (NEGQ) does: A alone negated (#863). |
| `qflags_hw.c` | N Z C after SBCQ, CMPQ, ADCQ, LDQ, INQ, DEQ, and after STQ (which sets N and Z from A: #865). |
| `romram_hw.c` | `<rom_ram.h>`'s protection (#951): whether DMA and CPU writes to `$2A000` take, at start, after `romram_enable`, after `romram_protect`, and what `$D67D` reads (`$00` in every state outside the hypervisor). |
| `raster_hw.c` | The raster (#955): `hw_raster_get_line`'s range in PAL and NTSC (a MEGA65: 0-312 and 6-261; xemu 0-311 and 0-262), `wait_line`, `in_vblank`, `get_x`. |
| `input_hw.c` | Keys pressed through the virtual key registers from the program's start (#956): each key `input_key` gives and its frame; a modifier written with its key is sometimes scanned after it. |
| `basic_ti_hw.c` | basic45's TI conversion against BASIC 65's FDIV in both standards (#957): the results 1-2 units apart (the hardware divider rounds differently from xemu). |
| `digi_hw.c` | `test_audio_xemu.c`'s check [6] (`<audio_digi.h>`): every audio DMA register it reads back, raw, against what the test wants; the control registers' bit 2 (the read-only `sample_valid` flag, #971) shows as a difference once a sample has played since power-on. |
| `wide64_hw.c` | `test_wide_shiftdiv_xemu.c` run as it is, its result bytes sent to the PC (#960); the pattern for running any `*_xemu.c` test by hand: its results read by DMA, under the ROM at `$C000`. |
| `path_hw.c` | `<path.h>`'s speed (#847): each bake ten times (Catmull-Rom through 5 points, one Bezier segment, a closed square of lines, a point every 2 pixels), 10000 `path_step` and `path_heading` calls; the ticks logged with `net_log` (`run_hw.sh`). |

## The C64 cases on a C64 Ultimate (`run_c64u_hw.sh`, #1423)

`U64_HOST=... U64_PASSWORD=... src/test/hw/run_c64u_hw.sh [--only NAME,...] [--verbose]` runs `test_c64.sh`'s cases
(test_xemu.sh's that a C64 can run, and `src/test/c64_cases.txt`'s) on a real C64 Ultimate, one at a time, checked
as `test_c64.sh` checks them on mmemu (`run_c64_cases.py --c64u HOST`):
- Each case is compiled as `test_c64.sh` compiles it, then loaded without running (`deploy45 u64 --no-run`: the
  Ultimate resets the C64 first).
- The exit status at `$03FC` is the mailbox. The KERNAL's reset clears page 3, so `$A55A` is written there first,
  and `RUN` is typed through the keyboard buffer. crt0_c64 writes `$FFFF` at its start and the exit status at the
  end: the runner waits for `$A55A` to go, then for `$FFFF` (`C64U_CASE_TIMEOUT` seconds, 300: a real C64 runs at
  1 MHz), and reads the results with `deploy45 u64 --peek`.
- A case whose machine column sets mmemu up (an REU, SIDs) is skipped: on the device those are its menu settings.
  Run it with the Ultimate as a stock C64 (turbo off, no REU), as its firmware starts.
- The known failures are `c64_known_failures.txt`'s. Results: `build/hw/c64u/results.txt`; exit status 1 when a
  case not on the list failed.
- A local hardware gate, not CI: one device. `test_deploy45.sh` runs the same path against `u64_mock.py`
  (mmemu's C64 behind the Ultimate's API).

## The runtime tests on a MEGA65 (`run_xemu_hw.sh`, #782)

`src/test/hw/run_xemu_hw.sh [NAME_REGEX]` runs `make test-xemu`'s tests on the MEGA65, one at a time, checked as
xemu's are:
- The list comes from `test_xemu.sh` itself (`XEMU_CASE_LIST`: each case as the script expands it, the loops'
  variants too, nothing run; about 2 minutes); `HW_REUSE_LIST=1` takes the last one.
- Each test is built as `test_xemu.sh` builds it, plus `xemu_hw/hw_save.s45`: crt0's weak `___exit_hook`, which at
  the test's exit sends the PC its exit status, `$BFF0`-`$BFFF` and its results as one UDP datagram (port 4590),
  straight through the Ethernet controller (`xemu_hw/hdr.py` makes its headers; `xemu_hw/recv.py` receives it).
- `etherload -5 -r` resets the MEGA65 and runs the test (up to 3 tries of `ETHERLOAD_TIMEOUT`, 30 s); the next test
  starts as soon as the datagram comes, or after `HW_TIMEOUT` (60 s) from the load: "timed out".
- A case that gives xemu a disk or typed keys is skipped (SKIP), as is one whose program `test_xemu.sh` builds
  its own way. Results: `build/hw/xemu_hw/results.txt`; exit status 1 when one failed.
- Environment: `PC_IP`, `PC_MAC` (else the route out's), `HW_SRC_IP` (the datagram's source, `<PC net>.253`).

What a MEGA65 does differently from xemu, found by the first full run (2026-12-04; 924 passed, 21 failed, 317
skipped; all since fixed): RAM is not zero at boot (#950); PHP pushes bit 5 as 1 (#949); `$D67D` reads `$00`
(#951); the version and peripheral registers are the machine's (#953, #954); the raster's frame (#955); a modifier
key and its key pressed together (#956); the hardware divider's rounding (#957); and the bytes at `$0000`, which
`(__int128)0` read (a cc45 bug, #960).

**Examples that need the hardware** (a network, a server, a joystick…) are not run by `make test`: building them
there is enough, so that they keep compiling and fitting bank 0; they need not have an automatic test. Where one can
be checked unattended, it gets a demo mode for that: `examples/mega65/c/sshterm` (the SSH terminal, formerly `sshterm_hw.c`
here) has `demo.sh` (`make demo`), which starts OpenSSH in a container on the PC, builds the `-DDEMO` program with the
PC's address, sends it with etherload and checks the results it sends back (UDP 6666).

`fix_clock.h`, with `-DFIX_CLOCK`: a `clock()` that does not use NEGQ, in the
program in place of the library's; for a library from before #863's fix (the
library's `clock()` no longer uses NEGQ).

Results so far (2026-12-02, MEGA65 on a home network, a DHCP router, the
helper on a PC over Wi-Fi):
- **The C stack:** parts 1 and 2, 5 / 5 each, with `-DFIX_CLOCK`.
- **The assembly stack** (`lib/stdlib_asm/net_*.s45`): the same, after these fixes found on the hardware:
  - the ACK routine's name shared with the SEG.ACK variable (#864);
  - flags tested across STQ (#865);
  - `__net_udp_*` and the socket calls sharing variables;
  - DHCP's borrow chain broken by CPY;
  - `accept` reading the flags of another socket.
- **The one driver** (`net_drv.s45`, also `<hw_io.h>`'s `hw_eth_*`), `net_link`, `net_stats`, the taps and
  `net_log`: parts 1 and 2 5 / 5, both diagnostics complete, after these fixes found on the hardware:
  - MII reads taken before the PHY's answer had come (MDC ~250 kHz), and the odd read a bit out (read until two agree);
  - the link up once after the reset and down again: `net_init` waits for autonegotiation too;
  - `net_log` keeping a socket of the 4 (a listening program had none left to accept on).
- **`net_sntp`** (`sntp_hw.c`, 2026-12-03): three servers within 0.1 s of each other, the PC's clock agreeing to the second (calls of
  31-69 ms, DNS included), the address that does not answer `ETIMEDOUT` after 3.0 s (`net_timeout`); the router gives
  no NTP server (option 42 tested on the simulated network only); the RTC was local time (UTC-5), 62 s fast.
- **ICMP errors** (`icmp_hw.c`, 2026-12-03): the traceroute to 8.8.8.8 complete in 9 hops (time exceeded from each
  router, 1-17 ms; hops 3 and 4 answer nothing), the echo reply at the end; UDP to a closed port of the router and of
  the PC: `ECONNREFUSED` on the next `recv` (both sent port unreachable, `net_icmp_error` saw them); the TCP connect to
  10.255.255.1 `ETIMEDOUT` (the router drops it without an ICMP error: the TCP case is tested on the simulated network).
- **`net_irq`** (`net_irq_hw.c`, 2026-12-03): without it 1 datagram of a 100-datagram burst arrives (the controller's
  buffers); with it every one the network delivered, none twice or wrong, over 5 bursts (the ring wrapping); the
  network itself (the PC on Wi-Fi) now and then drops a run of 33 of a burst, also when the program polls all the
  while; 40 x 1000 bytes into the 16 KB ring: 15 kept, the rest counted in `rx_lost`. `net_hw.c` parts 1 and 2 with
  `-DUSE_IRQ`: all steps.
- **`net_select`** (`select_hw.c` by `run_hw.sh`, 2026-12-04): the UDP and TCP echoes each reported by `net_select`
  (in the frame they came), the timeout's 50 frames waited exactly, the TCP socket writable.
- **Multicast, mDNS** (`mcast_hw.c` by `run_hw.sh`, 2026-12-04): the group's datagram taken after `net_join` (through
  the access point and switch), not after `net_leave`; the PC's `getent hosts mega65.local` (avahi's multicast query)
  answered: `192.168.1.89 mega65.local`.
- **Keep-alive, simultaneous open, out of order** (`tcp885_hw.c` by `run_tcp885_hw.sh`, 2026-12-04): 3 probes in
  20 s idle, each answered by Linux, the echo after; Linux's SYN to us while we were in SYN_SENT (a simultaneous open
  on both sides), established, the echo; 32000 bytes received and checked (without netem: no segment ahead).
- **Zero-window probing** (`tcp_persist_hw.c`, 2026-12-03): Linux's window 0 for the 5 s its reader slept, 2 probes
  from the MEGA65 (after 1 s, then 2 s more) each answered with its zero window, then all 8000 bytes in order.
