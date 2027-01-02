# deploy45 — Programs and disk images to a MEGA65 or an Ultimate 64

`deploy45` sends a program (or a disk image) to real hardware: a MEGA65 over its Ethernet port or through the
serial port of its JTAG adapter, or an Ultimate 64 (or a C64 Ultimate: the same HTTP API) over the network. For the MEGA65 it runs the
[mega65-tools](https://github.com/mega65/mega65-tools) programs (`etherload`, `m65`, `mega65_ftp`), so their
protocols stay theirs; for the Ultimate 64 it speaks the device's HTTP API itself.

## Usage

```bash
deploy45 m65ether  [options] <prog.prg>     # Ethernet: etherload
deploy45 m65serial [options] <prog.prg>     # the JTAG adapter's serial port: m65
deploy45 m65mount  [options] <image.d81>    # an image onto the SD card, mounted: mega65_ftp
deploy45 m65mount  --virtual -l DEV <image.d81>   # the image served from this computer: m65 -d
deploy45 u64       [options] <file>         # an Ultimate 64: a PRG, CRT, SID or disk image
deploy45 -V | --version
deploy45 -h | --help
```

| Option | Description |
|--------|-------------|
| `-i`, `--host HOST` | The MEGA65's address (`etherload -i`: its IPv6 link-local address and interface, `fe80::…%eth0`, as `etherload -D` prints it, an IPv4 address refused (#895); `mega65_ftp -i`; default `$M65_HOST`, else the tool discovers the MEGA65), or the Ultimate 64's (`name[:port]`, `$U64_HOST`) |
| `-l`, `--device DEV` | The serial port (`/dev/ttyUSB1`; default `$M65_DEVICE`, else the one `m65` finds) |
| `-s`, `--speed BPS` | The serial speed (`$M65_SPEED`; else the tool's default, 2000000) |
| `--c64`, `--m65` | The mode the program starts in. Default: C64 mode for a program loading at `$0801`, MEGA65 mode otherwise (cc45's programs load at `$2001`) |
| `--no-run` | Load without running |
| `--no-reset` | No reset before loading (`m65serial`: no `-F`). `m65ether`: no `-4` / `-5`, so the mode is not chosen, but etherload (20251015) resets anyway, choosing the mode from the program's load address, with or without `-r` (#895) |
| `--name NAME.D81` | `m65mount`: the name on the SD card. Default: the file's name in 8.3 upper case (`my_game.d81` → `MY_GAME.D81`): its letters, digits and `_`, the first 8 (`ab-long.name.d81` → `ABLONGNA.D81`) |
| `--on-card NAME.D81` | `m65mount`: mount an image that is on the SD card already (nothing uploaded) |
| `--virtual` | `m65mount`: `m65 -d` — the MEGA65's drive reads and writes the image on this computer through the serial monitor, while `deploy45` runs (Ctrl-C ends it) |
| `--ether` | `m65mount`: over Ethernet (`mega65_ftp -e`) when no `-i` is given: the MEGA65 is discovered. `-i` chooses Ethernet too, and so does `$M65_HOST` when no serial port is named (no `-l`, no `$M65_DEVICE`); otherwise the serial port |
| `--password PW` | `u64`: the network password (`$U64_PASSWORD`), sent as `X-Password` |
| `--drive a\|b` | `u64`: the drive a disk image is mounted on (default `a`) |
| `--song N` | `u64`: the song of a SID to play |
| `--info` | `u64`: print the device's information (`GET v1/info`) |
| `--reset` | `u64`: reset the machine (`PUT v1/machine:reset`), with no file |
| `--poke ADDR HEX` | `u64`: write bytes to the C64's memory (`PUT v1/machine:writemem`); `ADDR` hex (`C0C0`, `$C0C0`), `HEX` like `FFFF` or `"FF FF"` |
| `--wait-mem ADDR [!]HEX` | `u64`: wait until the bytes at `ADDR` are `HEX` (with `!`: until they are not), polled every 250 ms; exit status 124 after `--timeout` |
| `--peek ADDR LEN` | `u64`: print `LEN` bytes from `ADDR` in hex (`GET v1/machine:readmem`) |
| `--keep-temp` | `u64`: leave a PRG's upload in the Ultimate's `/Temp` (by default it is deleted over FTP once the program is in; [The Ultimate's /Temp](#ultimate-64-u64)) |
| `--tool PATH` | The mega65-tools program to run. Default: `$ETHERLOAD`, `$M65` or `$MEGA65_FTP`, else the one on the `PATH`, else `~/mega65-tools/bin/` or `~/mega65-tools/` |
| `--timeout SEC` | Give up after SEC seconds (exit status 124); 0: never (for `u64` it is the wait for each step of the request: connecting, sending, each part of the answer). SEC is a whole number from 0 to 86400 (anything else an error). Default 60 for loading (`etherload` waits forever for a MEGA65 that is off), 30 for `u64`, none for `m65mount` (an upload over serial runs at about 5 KB/s) . With a limit the tool runs in a process group of its own, so a timeout stops what it started too (a wrapper script's children), and Ctrl-C is passed on to it (#895) |
| `-n`, `--dry-run` | Print the command (or the HTTP request: method, URL, the body's size) instead of running it; the file must still be readable |
| `-v` … `-vvvv` | Log on stderr as `[deploy45:LEVEL] …` |
| `-V`, `--version`; `-h`, `--help` | Version; help (anywhere among the arguments) |

The options go anywhere — before the command, between it and the file, after the file (`deploy45 --dry-run m65ether -i 1.2.3.4 a.prg`); the first argument that is not an option (nor an option's value) is the command, the next the file. An unknown command or option, no command, or a second file, is an error (exit status 1); with no arguments the help is printed (exit status 1).

## MEGA65 over Ethernet: `m65ether`

```bash
deploy45 m65ether game.prg                   # reset to MEGA65 mode, load, RUN
deploy45 m65ether -i fe80::54bc:3eff:fe93:784f%eth0 tool.prg
deploy45 m65ether --c64 --no-run c64game.prg
```

Runs `etherload [-i HOST] [-5|-4] [-r] prog.prg` (`-4`: C64 mode, `-5`: MEGA65 mode; neither with `--no-reset`). The MEGA65 must be waiting
for it: its Ethernet loader is started from the MEGA65 (see the MEGA65 Book's chapter on data transfer and the
mega65-tools documentation).

## MEGA65 through the JTAG adapter: `m65serial`

```bash
deploy45 m65serial -l /dev/ttyUSB1 game.prg
M65_DEVICE=/dev/ttyUSB1 deploy45 m65serial --c64 c64game.prg
```

Runs `m65 [-l DEV] [-s BPS] [-F] [-4] [-r] prog.prg`. The "serial" connection is the serial port of the JTAG
adapter (TE-0790) on the MEGA65's JB1 header — the serial monitor the m65 tool works through. `-F` (a reset) is left
out with `--no-reset`; `-4` starts C64 mode. Like `m65`, it loads through BASIC's `LOAD`, so the program must fit
the lower 64 KB.

## MEGA65 disk images: `m65mount`

```bash
deploy45 m65mount -l /dev/ttyUSB1 game.d81           # put GAME.D81 on the card, mount it
deploy45 m65mount -i 192.168.1.65 game.d81           # the same over Ethernet
deploy45 m65mount -l /dev/ttyUSB1 --on-card MEGA65.D81
deploy45 m65mount -l /dev/ttyUSB1 --virtual work.d81 # no copy: the drive is the local file
```

Runs `mega65_ftp {[-l DEV] [-s BPS] | -e [-i HOST]} -c "put image.d81 NAME.D81" -c "mount NAME.D81" -c exit` (`--on-card`: no `put`): the image
is written to the SD card's root and mounted as drive 8. The MEGA65 mounts only `.d81` (and `.d65`) images, and only
unfragmented ones. mega65_ftp should be used at the `READY.` prompt (it takes over the machine while it works), and
its `put` needs a file name without spaces. `--virtual` runs `m65 [-l DEV] [-s BPS] -d image.d81` instead: nothing is copied;
the MEGA65's drive reads and writes the local file (which must be writable) through `m65` for as long as it runs. It is serial only: an error with `-i` or `--ether`.

## Ultimate 64: `u64`

```bash
deploy45 u64 -i u64.local game.prg                    # reset, DMA load, RUN
deploy45 u64 -i 192.168.1.64 --password secret --no-run tool.prg
deploy45 u64 -i u64.local cart.crt                    # the cartridge started
deploy45 u64 -i u64.local --song 2 tune.sid
deploy45 u64 -i u64.local --drive b disk.d64          # mounted on drive b
deploy45 u64 -i u64.local --info
deploy45 u64 -i u64.local --reset
deploy45 u64 -i u64.local --peek C0C0 8               # 01 01 01 01 01 01 01 AA
deploy45 u64 -i u64.local --poke 03FC A55A
deploy45 u64 -i u64.local --wait-mem 03FC '!FFFF' --timeout 120
```

**Memory** (#1423): `--poke`, `--wait-mem` and `--peek` read and write the C64's 64 KB as its CPU sees them. They
take no file and go with each other only, applied in that order (so one call can wait for a program to finish and
then read its results). Reading halts the C64's CPU for a moment (the Ultimate's DMA). `src/test/hw/run_c64u_hw.sh`
runs the C64 test cases on the device with them.

The Ultimate 64's REST API over HTTP: `POST v1/runners:run_prg` (or `load_prg` with `--no-run`), `v1/runners:run_crt`,
`v1/runners:sidplay`, `v1/drives/<a|b>:mount?type=<d64|d71|d81|g64|g71>&mode=readwrite` with the file as the body;
`GET v1/info` (the answer printed); `PUT v1/machine:reset`; a SID's `--song N` is `?songnr=N`. The kind of file is its extension (`.prg`, `.crt`, `.sid`, a disk image's). The host may be written `http://name[:port]/` (port 80 by default; `--dry-run` prints it without the prefix and the `/`, as it is sent, #738). A device with a network password refuses a request without it (HTTP 403:
"wrong network password").

**The Ultimate's /Temp**: every POST body (a `runners:*` upload, a `machine:writemem` by POST) stays as a file
`/Temp/tempNNNN` on the Ultimate (firmware 3.14) and is never deleted. After a PRG has gone in, deploy45 deletes the
files the upload left there over the Ultimate's FTP server (port 21, user `anonymous`, the network password as the FTP
password): it lists `/Temp` before the upload and deletes the new `tempNNNN` names after. `--keep-temp` leaves them; an
Ultimate without FTP (or with it off) keeps them, and the PRG runs all the same. A CRT, SID or disk image's file is left
(a mounted image is read from it). Memory writes of up to 2 KB go in the URL (`PUT ...&data=<hex>`), which leaves no file.

**When the Ultimate refuses uploads**: with some 300 files in `/Temp` it stops taking any POST's body
(`runners:*` answer "Cannot open file", `machine:writemem` "Could not read data from attachment"). Deleting the
`tempNNNN` files there over FTP clears it at once (a power-cycle also does: a reboot does not). A PRG then goes in by DMA (U64Http.cpp's `u64LoadByDma`): the machine reset to
`READY.`, its bytes written by `PUT v1/machine:writemem?address=XXXX&data=<hex>` (128 a request: that call takes no upload),
BASIC's pointers set for one at `$0801` as LOAD leaves them, and for a run `RUN` and RETURN put in the KERNAL's keyboard
buffer; it prints `run (by DMA: the Ultimate refused the upload)`. A CRT, SID or disk image cannot go in without an upload:
the error says the Ultimate refuses uploads, that its /Temp is full, and to delete the files there or power-cycle it.

## What `--dry-run` Prints

`--dry-run` (`-n`; anywhere, as every option) prints the command deploy45 would run, or the HTTP request it would send, and exits 0; nothing is contacted:

```
$ deploy45 m65ether --dry-run -i fe80::1%eth0 avg.prg
etherload -i fe80::1%eth0 -5 -r avg.prg
$ deploy45 m65ether --dry-run --c64 --no-reset avg.prg
etherload -r avg.prg
$ deploy45 m65serial --dry-run -l /dev/ttyUSB1 avg.prg
m65 -l /dev/ttyUSB1 -F -r avg.prg
$ deploy45 m65serial --dry-run -l /dev/ttyUSB1 -s 4000000 --c64 --no-run avg.prg
m65 -l /dev/ttyUSB1 -s 4000000 -F -4 avg.prg
$ deploy45 m65mount --dry-run -l /dev/ttyUSB1 game.d81
mega65_ftp -l /dev/ttyUSB1 -c 'put game.d81 GAME.D81' -c 'mount GAME.D81' -c exit
$ deploy45 m65mount --dry-run -i 192.168.1.50 game.d81
mega65_ftp -e -i 192.168.1.50 -c 'put game.d81 GAME.D81' -c 'mount GAME.D81' -c exit
$ deploy45 m65mount --dry-run -l /dev/ttyUSB1 --on-card MEGA65.D81
mega65_ftp -l /dev/ttyUSB1 -c 'mount MEGA65.D81' -c exit
$ deploy45 m65mount --dry-run -l /dev/ttyUSB1 --virtual game.d81
m65 -l /dev/ttyUSB1 -d game.d81
$ deploy45 u64 --dry-run -i 192.168.1.64 avg.prg
POST http://192.168.1.64/v1/runners:run_prg (4261 bytes)
$ deploy45 u64 --dry-run -i 192.168.1.64 --no-run --password secret avg.prg
POST http://192.168.1.64/v1/runners:load_prg (4261 bytes) X-Password
$ deploy45 u64 --dry-run -i 192.168.1.64 cart.crt
POST http://192.168.1.64/v1/runners:run_crt (16464 bytes)
$ deploy45 u64 --dry-run -i 192.168.1.64 --song 2 tune.sid
POST http://192.168.1.64/v1/runners:sidplay?songnr=2 (4730 bytes)
$ deploy45 u64 --dry-run -i 192.168.1.64 game.d81
POST http://192.168.1.64/v1/drives/a:mount?type=d81&mode=readwrite (819200 bytes)
$ deploy45 u64 --dry-run -i 192.168.1.64 --drive b game.d81
POST http://192.168.1.64/v1/drives/b:mount?type=d81&mode=readwrite (819200 bytes)
$ deploy45 u64 --dry-run -i 192.168.1.64 --info
GET http://192.168.1.64/v1/info
$ deploy45 u64 --dry-run -i 192.168.1.64 --reset
PUT http://192.168.1.64/v1/machine:reset
```

The `X-Password` after a request is the header it would carry (the password itself is not printed). `--c64` with `--no-reset` gives `etherload` no mode (neither `-4` nor `-5`), and `--no-run` drops `-r`. Every command checks the file as it would for real: one that cannot be read is an error (`deploy45: cannot read nosuch.prg`, exit status 1; `m65mount --virtual`: read and written); `u64` reads it, for the body's size.

## Exit Status

0 when the transfer succeeded; the mega65-tools program's own status when it failed; 124 when it did not finish
within `--timeout` (`u64` too: no connection, or no answer, in time); 127 when it could not be started (not installed: name it with `--tool`); 128 + the signal's number
when a signal ended it; 1 for `deploy45`'s own errors (an unreadable file, an HTTP error, a refused connection, no host, a bad
command line).

## See Also

- The MEGA65 Book, "Data Transfer and Debugging Tools" (m65, mega65_ftp, M65Connect)
- [mega65-tools](https://github.com/mega65/mega65-tools) — etherload, m65, mega65_ftp
- [dbg45](dbg45.md) — debugging a program in xemu
- `src/test/test_deploy45.sh` — the commands run and requests sent, against stand-ins
