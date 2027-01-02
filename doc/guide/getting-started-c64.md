# Getting Started with C on the C64

cc45 builds programs for the Commodore 64 too (`--target=c64`): the same compiler, the same C and most of the same
library, with the 45GS02 code lowered to the 6502's. This page takes a program from source to a running C64 (an
emulator, a disk image, an Ultimate 64), then shows what is different from the MEGA65 and what of the C64's
hardware the library drives. Every command in a "run" block here is run as written by `make test`
(`src/test/test_guides.py`).

**Work in progress.** The C64 target works (the library's test programs pass on an emulated C64, in both calling
conventions) but the code is larger and slower than hand-written 6502, and cc45 says so with a warning on every
build. Read [getting-started-c.md](getting-started-c.md) first for the tools themselves; the reference for the
option is [cc45.md](../bin/cc45.md) (`--target`).

## 1. A first program

The tools are the same as for the MEGA65 (a release archive or a build: see
[getting-started-c.md](getting-started-c.md#1-the-tools)); the C64's library ships beside the MEGA65's
(`lib/cc45/c64/`).

<!-- guide: file hello.c -->
```c
#include <stdio.h>

int main(void) {
    printf("HELLO FROM CC45\n");
    return 0;
}
```

<!-- guide: run -->
```console
$ cc45 --target=c64 -O2 hello.c -o hello.prg
cc45: warning: --target=c64 is work in progress: ca45 lowers the 45GS02 code to the 6502's (larger and slower); no far memory
Linked 1 object to hello.prg (406 bytes)
```

`CC45_TARGET=c64` in the environment does the same as `--target=c64` for every command. The program is a normal
C64 PRG: it loads at `$0801` with a `10 SYS2061` line, so `LOAD"HELLO",8` and `RUN` start it, and it returns to
BASIC's `READY.` when `main` returns (the exit status is at `$03FC`).

The portable examples build for the C64 with `make MACHINE=c64` (`MACHINE=c64u` for a C64 Ultimate), and
`examples/c64/` holds the C64's own ([examples](../examples/README.md)).

## 2. Running it

- **VICE**: `x64sc hello.prg` loads and runs it.
- **A disk image** for an emulator, an SD2IEC or a real 1541 (disk45 writes D64, D71 and D81 images):

  <!-- guide: run -->
  ```console
  $ disk45 create hello.d64 -n HELLO
  Created D64 (1541) image: hello.d64 (35 tracks, 174848 bytes)
  $ disk45 add hello.d64 hello.prg hello
  Added "HELLO" (406 bytes, PRG)
  ```

- **An Ultimate 64** (or a C64 with an Ultimate cartridge) on the network:
  `deploy45 u64 -i 192.168.1.64 hello.prg` sends and runs it ([deploy45.md](../bin/deploy45.md)).
- **A MEGA65 in C64 mode**: `deploy45 m65ether --c64 hello.prg`.

dbg45 debugs a C64 program on a C64 Ultimate (or an Ultimate 64) over its REST API: build it with `-g`, then
`dbg45 --u64 HOST hello.prg` ([dbg45.md](../bin/dbg45.md#on-a-c64-ultimate)).

## 3. What is different from the MEGA65

The C is the same: cc45's dialect, plain `int` and `char` unsigned ([troubleshooting.md](troubleshooting.md)), the
calling conventions. What changes is the machine.

| | MEGA65 | C64 (`--target=c64`) |
|---|---|---|
| CPU | 45GS02 | 6502/6510: ca45 lowers the 45GS02's extra instructions (Z is the byte `$02`, `$03`/`$04` are scratch) |
| Predefined | `__MEGA65__`, `__45GS02__` | `__C64__` (`__6502__` on both); `-DC64U` adds `__C64U__` |
| Program | `$2001`- | `$0801`-`$9FFF` (BASIC's ROM is above) |
| Multiply, divide | the hardware unit | software (`lib/c64/divmod.s45`, `mathu.s45`): slower |
| Stack frames | the 45GS02's stack | a software stack, `__csp` at `$8E`/`$8F`, from `__soft_stack_top` (`$A000`) down; `-fhw-stack-frames` uses the 6502's 256-byte stack instead |
| Floats | the BASIC 65 ROM | the C64's BASIC ROM (`float`/`double`, `<math.h>`, `printf`'s `%f`/`%e`/`%g`), except `*`: in RAM with the ROM's result bit for bit, about half the time (#1403); `__fixed` in software; `-ffast-float`: the RAM routines, the MEGA65's results (+ - twice as fast as the ROM's, `/` 15% faster; #1422) |
| Zero page | the base page | the KERNAL's layout kept: `$02`-`$8F` saved at startup and restored at exit, `$F5`-`$FA` left to the KERNAL |
| Far memory, DMA | `__far`, attic RAM, the DMA controller | an REU's, through the far memory API (`<reu.h>`, attic RAM on a 16 MB one); `__far` is an error, and so is `[zp],z` in assembly |

The default (ZP) calling convention links `c64.lib`; `-fno-zpcall` links `c64_stack.lib`. Recursion, `alloca`,
variable-length arrays and `-fno-staticalloc` use the software stack. `-fundocumented` lets ca45 use the 6502's
stable undocumented instructions where one does what a pair did ([cc45.md](../bin/cc45.md)).

## 4. The C64's hardware

`<c64.h>` names the VIC-II, SID and both CIAs as structures at their addresses, with their bits and the colours
(it is an error on the MEGA65, whose header is `<mega65.h>`). The rest of the hardware library takes the C64's
chips where the MEGA65 has its own:

- `<conio.h>`: the 40 x 25 screen at the KERNAL's screen page (`$0288`), colour RAM at `$D800`.
- `<input.h>`: keys from the KERNAL's buffer, SHIFT / C= / CTRL as modifiers, joysticks, paddles through SID.
- `<sprites.h>`: the VIC-II's 8 sprites; the VIC-IV's extras (16 colours, wide, tall, alpha) do nothing.
- `<audio_sid.h>`: one SID, three voices (`SID_CHIPS` 1). With `-DC64U` (`SID_CHIPS` 4, `SID_VOICES` 12),
  `sid_detect()` finds the other SIDs a C64 Ultimate's menu maps (UltiSIDs and sockets, at `$D420`-`$D7E0`) and
  makes them chips 1-3; `sid_chips()` counts them; `sid_set_bases()` names them instead (`$DE00`-`$DFE0` too).
  A voice of a chip that is not there plays silently.
- `<audio_tune.h>`: tune45's tunes, the same data as on the MEGA65 (PAL or NTSC from the KERNAL). A C64 plays
  tune voices 0-2; a C64 Ultimate, after `sid_detect()`, up to 12. No digi voices (samples). Call `tune_update()`
  once a frame from the main loop. `tune45 convert --sid` makes a PSID file of the player and the tunes instead.
- `<tgi.h>`: the VIC-II's bitmaps, `"c64-hi.tgi"` (`tgi_stddrv`, 320 x 200) and `"c64-mcm.tgi"` (160 x 200
  multicolour). The bitmap is at `$E000`, in the RAM under the KERNAL ROM, and its colours at `$CC00` (VIC bank
  3): keep your own data out of `$CC00`-`$CFE7` and `$E000`-`$FF3F` while it is on. One page, the 16 fixed
  colours, the character ROM's font; patterns (`tgi_setpattern`) and images (`tgi_getimage` / `tgi_putimage`)
  a pixel at a time. No text drivers and no `tgi_putimage_scaled`.
- `<unpack.h>`: pack45's streams, formats 1 and 2, unpacked by 6502 code (in place too). Pack with `-d` below
  `0x10000` (`pack45 --raw -d 0x6000 level.bin level.pk`): a stream for `$10000` or above gives `UNPACK_ERROR`
  ([pack45.md](../bin/pack45.md#on-the-c64)).
- `<reu.h>`: a RAM Expansion Unit (a 17xx, an Ultimate's, a C64 Ultimate's built in, VICE's): `reu_init()`
  finds it and counts its 64 KB banks (their bytes kept); `reu_stash` / `reu_fetch` move bytes to and from it.
  The far memory API (`<far_ptr.h>`, `<far_ops.h>`, `<far_string.h>`, `<dma.h>`'s `dma_copy_far`) works on
  it: far bank 0 is the C64's RAM, banks 1-255 the REU's; `far_malloc`'s banks 4 and 5 need 512 KB (it calls
  `reu_init` the first time if the program has not). Attic RAM (`far_attic_enable`, `far_malloc(..,
  BANK_ATTIC)`) is a 16 MB REU's top 8 MB, banks `$80`-`$FF` as on the MEGA65; a smaller REU has none (#1421).
  `memcpy`, `memmove` and `memset` of 32
  bytes or more go through it (about 6 times as fast as the CPU's loops), in 1 KB chunks (`reu_chunk`), its
  bank 0 their scratch; `reu_mem(0)` turns that off. Without an REU, `reu_init` gives 0, `far_malloc` NULL,
  and the CPU does the copies.
- `<c64u.h>`: a C64 Ultimate's (or Ultimate 64's) turbo and its Ultimate Command Interface, each turned on in
  its menu. `c64u_turbo_set(48)` runs the CPU at 48 MHz when the menu's Turbo Control is "U64 Turbo Registers"
  or "TurboEnable Bit" (`c64u_turbo_regs()` tells), `c64u_turbo()` reads the speed, `c64u_badlines(0)` skips
  the VIC-II's bad lines. The CIAs, SIDs and raster stay at 1 MHz, and so do the library's timings (`clock`,
  `clock_us`: CIA timers). `uci_present()`, `uci_command()` (a target, a command and its arguments; the
  reply's data and status text) and `uci_identify()` talk to the Ultimate's firmware: its DOS, network,
  control and HTTP targets; their text is ASCII (compare it with `a"..."` literals: cc45's plain ones are
  PETSCII). On another C64 they find nothing (0, -1).
  `udos_open`, `udos_read`, `udos_write`, `udos_seek`, `udos_close`, `udos_stat` / `udos_fstat`, `udos_remove`,
  `udos_rename`, `udos_mkdir`, `udos_chdir`, `udos_getcwd` and `udos_dir` (a callback per entry) work on files
  on the Ultimate's own storage through its DOS target (`a"/Usb0/scores.dat"`; one file open at a time);
  each returns -1 with errno (`ENOENT`, `EEXIST`, `EACCES`, `ENOSPC`, `EIO`) and `udos_status()` gives the
  Ultimate's text.
  `uci_random(buf, n)` fills `buf` with the Ultimate's hardware random bytes (the network target's
  `GET_RANDOM`: the Wi-Fi module's generator, true random only while its radio runs) and returns `n`, or -1
  when there are none: Wi-Fi off ("87,NO ENTROPY SOURCE"), a Wi-Fi module firmware older than V1.15 (V1.7 on
  an Ultimate 64), no interface. `c64u_random(buf, n)` always fills it: 1 when the bytes are the Ultimate's,
  0 when they came from `<crypto.h>`'s `crypto_random` instead (the C64's timers, raster and SID voice 3,
  hashed by SHA-256: weaker).
- `<net.h>` on a C64 Ultimate: the Ultimate's own TCP/IP through the Command Interface's network target, so
  the C64 runs no stack. `net_init()` (-1 `EIO` without the interface), `net_info()` (address, mask, gateway,
  MAC), `socket`, `connect`, `send`, `recv` (up to 240 bytes a call; blocking until `net_timeout`'s frames
  pass, or `net_nonblock`), `sendto` / `recvfrom` (a UDP socket talks to one peer), `closesocket`;
  `net_connect_host(s, a"example.com", 80)` connects by name, the Ultimate resolving it. 4 sockets; no
  `bind` / `listen` / `accept` (`EOPNOTSUPP`: the target has no documented command for them).
  `<http.h>`'s `http_get` works over them as on the MEGA65 (http:// only: `https://` is `EPROTONOSUPPORT`).
- Files: `fopen` and the rest of `<stdio.h>`, `<cbm.h>`'s KERNAL calls, through the C64's KERNAL and its drives.
- `clock()` counts the 60 Hz jiffies (`CLOCKS_PER_SEC` is 60); `time()` reads CIA 1's time-of-day clock.

A border that flashes until a key is pressed:

<!-- guide: file border.c -->
```c
#include <c64.h>
#include <conio.h>

int main(void) {
    unsigned char old = VIC.border;
    unsigned char c;
    clrscr();
    cputsxy(10, 12, "PRESS A KEY");
    for (c = 0; !kbhit(); c++) VIC.border = c;
    cgetc();
    VIC.border = old;
    return 0;
}
```

<!-- guide: run -->
```console
$ cc45 --target=c64 -O2 border.c -o border.prg
Linked 1 object to border.prg
```

Lines on the hires bitmap:

<!-- guide: file lines.c -->
```c
#include <tgi.h>
#include <conio.h>

int main(void) {
    int i;
    tgi_install(tgi_static_stddrv);
    tgi_init();
    for (i = 0; i < 320; i += 8) {
        tgi_setcolor(i / 8 % 15 + 1);
        tgi_line(i, 0, 319 - i, 199);
    }
    tgi_setcolor(TGI_COLOR_WHITE);
    tgi_outtextxy(124, 96, "CC45 ON A C64");
    cgetc();
    tgi_uninstall();
    return 0;
}
```

<!-- guide: run -->
```console
$ cc45 --target=c64 -O2 lines.c -o lines.prg
Linked 1 object to lines.prg
```

With the ZP convention ln45 may warn here that a drawing routine "needs ... bytes of the base page that functions
active together with it use": the C64 leaves the program less of the zero page than the MEGA65 does, so those
calls save and restore the bytes they share. The program is correct, a little slower.

### Interrupt handlers

An `__interrupt` function works on the C64 too: it saves A, X and Y and the zero-page bytes that it and the
functions it calls use, and ends with `RTI`. ln45 works out those bytes when it links, so a small handler saves
only a few. (The MEGA65 switches to a base page of the handler's own instead.) `<c64.h>` installs one:
- `c64_irq_set(handler, kernal)` points the KERNAL's IRQ vector (`$0314`) at it. With `kernal` = 1 the KERNAL's
  own interrupt (the keyboard scan, the jiffy clock) runs after it.
- `c64_raster_irq(line)` turns on the VIC-II's raster interrupt at that line (0-311) and CIA 1's interrupts off.
  The handler acknowledges it (`VIC.irr = VIC_IRQ_RASTER`).
- `c64_irq_reset()` puts the KERNAL's interrupt back.

With the KERNAL banked out, write the handler's address to `$FFFE` instead.

A border that changes colour at line 100 each frame:

<!-- guide: file split.c -->
```c
#include <c64.h>
#include <conio.h>

volatile unsigned char frames;

__interrupt void split(void) {
    VIC.irr = VIC_IRQ_RASTER;               /* acknowledged */
    VIC.border = frames & 1 ? COLOR_RED : COLOR_BLUE;
    ++frames;
}

int main(void) {
    c64_irq_set(split, 1);                  /* the KERNAL's interrupt after it */
    c64_raster_irq(100);
    cputsxy(10, 12, "PRESS A KEY");
    cgetc();                                /* the keyboard scan still runs */
    c64_irq_reset();
    return 0;
}
```

<!-- guide: run -->
```console
$ cc45 --target=c64 -O2 split.c -o split.prg
Linked 1 object to split.prg
```

A function that both the handler and the program call needs `#pragma cc45 recurse`, so that its variables are on
the stack, not in static storage. ln45 stops with an error when it is missing.

## 5. What is not on the C64

The MEGA65's own hardware has no C64 version: attic RAM and DMA (an REU stands in for far memory and attic
RAM: `<reu.h>` above), `__far` variables and pointers (the CPU reaches 64 KB), the VIC-IV's modes (full colour,
bitplanes, RRB), the audio mixer and DMA audio (the tune player's digi voices), Ethernet (`<net.h>` only on a C64
Ultimate, above), overlays, the hypervisor calls. A program that calls them fails to link (or, for `__far`, to compile). Use `#ifdef
__C64__` where one source builds for both machines.

## 6. Assembly

`ca45 --target=c64` assembles for the 6502 and lowers the 45GS02 instructions the library and cc45 use (`ldz`,
`inw`, `bra`, the Q instructions, `phx`/`plx`, `(zp),z` ...) to 6502 sequences:

<!-- guide: file z.s45 -->
```asm
    .cpu 45gs02
    ldz #3
    inw $fb
    rts
```

<!-- guide: run -->
```console
$ ca45 --target=c64 z.s45 -o z.bin
Assembled to z.bin
```

`ca45 --cpu 6502` (without `--target=c64`) stays strict: only the 6502's own instructions.

BASIC programs for the C64 come from `basic45 --c64`: BASIC V2's tokens, loaded at `$0801`, with basic45's labels,
block `IF` and procedures lowered to plain V2 lines ([basic45](../bin/basic45.md#the-c64s-basic-v2---c64)).

## 7. Tests

`make test` runs the library's test programs built for the C64 on mmemu's emulated C64 (`src/test/test_c64.sh`,
when `mmemu-cli` is installed), in both calling conventions, plus the C64's own cases in
`src/test/c64_cases.txt` (conio, `<c64.h>`, sprites, SID, TGI, the tune player on a C64 and a C64 Ultimate). The cases that test the MEGA65 itself are listed
with their reasons in `src/test/c64_known_failures.txt`.
