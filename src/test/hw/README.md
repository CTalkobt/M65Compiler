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
(UDP 4567, TCP 4568: a firewall must let them in). It answers the MEGA65's
broadcast, echoes UDP and TCP, connects to it for the listen step, and writes
out the log lines (`D5 10` datagrams) that the diagnostics send instead of
printing everything on the MEGA65's screen.

| Program | What it does |
|---|---|
| `net_hw.c` | `<net.h>`, PASS / FAIL per step on the screen. `-DPART=1`: init, DHCP, DNS (example.com), the helper found, UDP echo of 1, 500 and 1000 bytes. `-DPART=2`: init, DHCP, the helper found, TCP to it (3000 bytes echoed), listen / accept (the helper connects, 100 bytes each way). Two programs so that each fits bank 0 with the C stack. |
| `net_hw_dhcp.c` | The driver (a C copy, counted) and DHCP, every frame in and out logged and sent to the helper. |
| `tcp_hw.c` | TCP step by step (connect, 10 / 600 / 2000 bytes, close, listen), each call's result and the socket's fields (`__net_sk`) reported to the helper; every TCP segment traced, the CPU stack recorded at each send. |
| `clock_hw.c` | `clock()` sampled each frame for 10 s: steps other than +1 logged (#863). |
| `negq_hw.c` | What `$42 $42 $42` (NEGQ) does: A alone negated (#863). |
| `qflags_hw.c` | N Z C after SBCQ, CMPQ, ADCQ, LDQ, INQ, DEQ, and after STQ (which sets N and Z from A: #865). |

`fix_clock.h`, with `-DFIX_CLOCK`: a `clock()` that does not use NEGQ, in the
program in place of the library's, until #863's fix is in the library.

Results so far (2026-12-02, MEGA65 on a home network, a DHCP router, the
helper on a PC over Wi-Fi):
- **The C stack:** parts 1 and 2, 5 / 5 each, with `-DFIX_CLOCK`.
- **The assembly stack** (`lib/stdlib_asm/net_*.s45`): the same, after these fixes found on the hardware:
  - the ACK routine's name shared with the SEG.ACK variable (#864);
  - flags tested across STQ (#865);
  - `__net_udp_*` and the socket calls sharing variables;
  - DHCP's borrow chain broken by CPY;
  - `accept` reading the flags of another socket.
