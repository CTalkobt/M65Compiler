# dbg45 — Source-Level Debugger

`dbg45` debugs a cc45 program by its C source in xemu: breakpoints by line and function, stepping by line, the call stack, and variables by name and type. It reads the program's debug file (`program.dbg`, from `ln45 -g` or `cc45 -g`: [ln45.md](ln45.md#debug-file)), starts xemu with the program and drives it through xemu's monitor socket. The same debugger speaks the Debug Adapter Protocol (`--dap`), which the VS Code extension in `tools/ide` uses (#202). A compiled BASIC program (`basic45 --compile -g`, compiled procs with `-g`) is debugged the same way, by its BASIC source ([Compiled BASIC](#compiled-basic)).

## Requirements

- The program built with debug information: `cc45 -g main.c -o prog.prg`, or `ln45 -g ...` (objects always carry it).
- An xemu whose monitor has a **breakpoint list** that stops before the opcode: the `k` command of [CTalkobt/xemu](https://github.com/CTalkobt/xemu), branch `cc45-dev` (the one the Docker images build, with the hardware divider and `XEMU_PREF_DIR` too; `monitor-breakpoints` has the breakpoints alone) (`k` lists, `k+ADDR` adds, `k-ADDR` removes, `k-` clears). The monitor's own `b` holds one breakpoint and stops after the opcode has run. dbg45 says so when the xemu it runs has no `k`. `--xemu`, `$DBG45_XEMU` or `xemu-xmega65` on `PATH`.

## Usage

```bash
cc45 -O2 -g main.c -o prog.prg
dbg45 prog.prg                                  # interactive: (dbg45) prompt
dbg45 --headless --batch -ex "break sum" -ex start -ex bt -ex "print *p" prog.prg
dbg45 --dap                                     # for an editor
```

| Option | Meaning |
|--------|---------|
| `--xemu <path>` | The xemu to run (default `$DBG45_XEMU`, else `xemu-xmega65`) |
| `--xemu-arg <arg>` | One of xemu's options (again for more: `--xemu-arg -8 --xemu-arg disk.d81`) |
| `--headless` | xemu without a window |
| `--fast` | xemu as fast as it can (`-sleepless`) |
| `--u64 <host>` | Debug on a C64 Ultimate instead of xemu ([On a C64 Ultimate](#on-a-c64-ultimate)): its REST API at `host[:port]`; `-` for `$U64_HOST` |
| `--u64-password <p>` | The Ultimate's network password (default `$U64_PASSWORD`) |
| `--timeout <s>` | A run or continue that reaches no breakpoint in s seconds (a fraction is allowed: `0.5`) pauses the program there (`[no stop within the timeout: paused]`). Default: no limit |
| `-ex <command>` | A command to run first (again for more) |
| `-x <file>` | The commands of a file, one a line (empty lines and lines starting with `#` are skipped) |
| `--batch` | Quit after the `-ex` / `-x` commands (each is echoed after the prompt) |
| `--dap` | The Debug Adapter Protocol on stdin/stdout |
| `-v` … `-vvvv`, `-v0` | Log on stderr as `[dbg45:LEVEL] …` (the toolchain's format, `include/Logger.hpp`); cumulative, at most `-vvvv`; `-v0` off: the program and its debug file, xemu's command line and the monitor connection (`-v`), each monitor command (`-vv`) and its reply (`-vvv`); with `--dap` too (the protocol stays on stdout) |
| `-V`, `--version`; `-h`, `--help` | Version; help |

## Commands

As gdb names them; RETURN at the prompt repeats the last command (at a terminal; commands can also be piped in on standard input, without the prompt). Breakpoints can be set before `run`; the commands that read the program (`bt`, `info locals`, `print`, …) answer `error: the program is not running` until it runs.

| Command | Meaning |
|---------|---------|
| `run` (`r`) | Start the program (again: xemu is restarted) and run to a breakpoint or its end |
| `start` | The same, stopping at `main` |
| `continue` (`c`) | On to the next breakpoint or the end |
| `next` (`n`) [N] | The next source line in this function (calls run through) |
| `step` (`s`) [N] | The next source line, into calls (a call into code without lines, a library's assembly, runs through) |
| `finish` | Until the function returns (stops in the caller) |
| `stepi` (`si`) [N] | One instruction |
| `break` (`b`) LOC | A breakpoint: `function` (where its first statement begins, after the entry's own code, as gdb does: the parameters are where the function keeps them there), `file.c:line`, `line` (of the file it stopped in), `*ADDR` (`*$2124`, `*0x2124`, or decimal `*8484`). A line without code moves to the next one with code; a line whose code is in several places (a `for` loop's parts) breaks at each |
| `delete` (`d`) [N] | Delete a breakpoint (all without N) |
| `info breakpoints` | The breakpoints and their addresses (`info` is also `i`, its word any abbreviation: `i b`) |
| `info locals`, `info args` | The frame's local variables, its parameters |
| `info registers` | A X Y Z B SP P (and its flags `NVEBDIZC`), PC |
| `info frame` | The selected frame |
| `backtrace` (`bt`, `where`) | The call stack |
| `frame` (`f`) [N], `up` [N], `down` [N] | Select a frame (variables are read in it); `frame` alone shows the selected one |
| `print` (`p`) EXPR | A value: a variable, `*e`, `&e`, `e.member`, `e->member`, `e[i]`, numbers (`$hex`) |
| `x` ADDR [N] | N bytes of memory (16 without N; ADDR: `$hex` or an expression: a pointer's target, another variable's own address) |
| `list` (`l`) | The source around the selected frame's line (4 lines before it, 5 after, within the file; `=>` marks it). A source file it cannot read is an error (`error: cannot read the source file`); a frame without a line, `error: no source here` |
| `kill` | End xemu |
| `quit` (`q`) | Quit |
| `help` (`h`) | The usage text and this list |

The program's end is reported with its exit status (`[program exited with status 11]`: `main`'s return value or `exit()`'s, at crt0's `__exit`).

## A Session

`sum.c`, built with `cc45 -O2 -g sum.c -o sum.prg`. The build writes `sum.dbg` beside the program; dbg45 looks for
the debug file under the program's name with its extension replaced by `.dbg`, in the program's directory.

```c
#include <stdio.h>

struct point { int x, y; };

int sum(struct point *p, int n) {
    int total = 0;
    for (int i = 0; i < n; i++)
        total += p[i].x + p[i].y;
    return total;
}

int main(void) {
    struct point pts[2] = { {1, 2}, {3, 5} };
    int t = sum(pts, 2);
    printf("%d\n", t);
    return t;
}
```

The session below is `dbg45 --headless --batch` with each command as an `-ex` (batch mode prints the command
after the prompt; at a terminal it is what you type):

```
(dbg45) break sum
Breakpoint 1 at $212a: sum
(dbg45) info breakpoints
1   sum at $212a
(dbg45) run

Breakpoint 1, sum (p=0x2a2f, n=2) at sum.c:6
6	    int total = 0;
(dbg45) bt
#0  sum (p=0x2a2f, n=2) at sum.c:6
#1  main () at sum.c:14
(dbg45) info args
p = 0x2a2f
n = 2
(dbg45) print *p
*p = {x = 1, y = 2}
(dbg45) print p[1].y
p[1].y = 5
(dbg45) next
7	    for (int i = 0; i < n; i++)
(dbg45) next
8	        total += p[i].x + p[i].y;
(dbg45) info locals
total = 0
i = 0
(dbg45) finish
Run till exit from sum (p=0x2a2f, n=2) at sum.c:8
main () at sum.c:14
14	    int t = sum(pts, 2);
(dbg45) list
  10	}
  11	
  12	int main(void) {
  13	    struct point pts[2] = { {1, 2}, {3, 5} };
=>14	    int t = sum(pts, 2);
  15	    printf("%d\n", t);
  16	    return t;
  17	}
(dbg45) continue
[program exited with status 11]
```


- **Breakpoints** are xemu's `k` list: they stop before the instruction at the address. A stop at an address whose bytes are not the program's (the ROM's code, mapped there while BASIC runs before the program is loaded) resumes by itself. A function breakpoint covers both entries of a static-allocation function (`f` and `f__sac`, which callers that know it call).
- **next** and **finish** set temporary breakpoints (the function's other line starts and its return address; the return address) and run at full speed, going on past a stop deeper in the stack (recursion). **step** runs one instruction at a time until the line changes (xemu's monitor answers once a frame while paused, so long lines step slowly). A call cc45 inlined (`-O2`'s small functions) is part of its statement's line: `next` and `step` go over it, and the function's own lines are not stepped through.
- **The call stack**: the return addresses on the CPU stack that a `JSR` (or `BSR`) into the frame's function pushed, from SP up to `__stack_top`.
- **Variables**: the debug file gives each one's place: a fixed address (globals, statics, a static-allocation function's locals and parameters, a base-page block's bytes), a byte of the base page the code runs with (the B register: the program's, or an interrupt handler's own), a frame offset from the frame pointer at `$FD/$FE`, or registers. A caller's base-page, frame and register values are not shown (the callee may have changed them). A local kept in storage shared with another the function does not have live at the same time shows that one's value while it is not live. Types: integers by size and signedness (cc45's plain types are unsigned), `char` with its PETSCII character, `bool`, the CBM 5-byte float, pointers (`char *` with its string), arrays (`char` arrays as strings), structs and unions with bit-fields, a struct parameter passed by copy; compiled BASIC's strings and arrays.

## Compiled BASIC

`basic45 --compile -O2 -g prog.bas -o prog.prg` writes `prog.dbg` ([basic45](basic45.md#debugging-compiled-code--g), #1201): the
lines are the BASIC source's (`break prog.bas:12`, an `#include`d file's `break inc.bas:3`), the program is `main`
and each proc a function (`break show`). What differs from C:

- **Procs are entered by `GOSUB`** (the debug file's `"entry": "gosub"`), their return addresses on BASIC's GOSUB
  stack (`__bas_stk`), not the CPU's: `bt` shows the procs a `call` entered and the line of each `call`; `finish`
  runs to the proc's return; `next` runs over a `GOSUB` (a `call`, or a `GOSUB` to a label) as over a call. A
  proc is a part of `main` (its code within main's): `break` and `step` take the innermost.
- **Variables are BASIC's** globals, by their source names: `print score%`, `print name$` (its text),
  `print grid(1, 2)` (an element: subscripts separated by commas, the first varying fastest in memory),
  `print grid()` (the array: `dim(3, 4) {…}`, its first 16 elements); a name in any case (`print SCORE%`). A float
  narrowed to an integer by the compiler shows as one.
- A compiled proc of an interpreted program runs when BASIC calls it: the program does not end at `__exit` (BASIC
  goes on after it), so `continue` after the last breakpoint runs until `--timeout`, or `kill`.

## Debug Adapter Protocol

`dbg45 --dap` handles `initialize`, `launch` (`program`, `xemu`, `xemuArgs`, `headless`, `fast`, `stopOnEntry`), `setBreakpoints`, `setFunctionBreakpoints`, `setExceptionBreakpoints` (none), `configurationDone` (starts the program), `threads` (one: the MEGA65), `stackTrace`, `scopes` (Locals, Arguments, Globals), `variables` (structs, unions and arrays expand), `evaluate`, `continue`, `next`, `stepIn`, `stepOut`, `pause` (also while the program runs), `disconnect` and `terminate`; it sends `initialized`, `stopped`, `exited`, `terminated` and `output`.

To `initialize` it answers the capabilities `supportsConfigurationDoneRequest`, `supportsFunctionBreakpoints`, `supportsEvaluateForHovers` and `supportsTerminateRequest`; nothing else is announced (no conditional breakpoints, no setting of variables, no stepping back). Each message has the protocol's `Content-Length` header; the `initialize` exchange (a `disconnect` after it) on stdout:

```
{"type":"response","request_seq":1,"success":true,"command":"initialize","body":{"supportsConfigurationDoneRequest":true,"supportsFunctionBreakpoints":true,"supportsEvaluateForHovers":true,"supportsTerminateRequest":true},"seq":1}
{"type":"event","event":"initialized","body":{},"seq":2}
{"type":"response","request_seq":2,"success":true,"command":"disconnect","body":{},"seq":3}
```

In VS Code, the extension in `tools/ide/vscode-extension` contributes the `cc45` debug type (setting `m65.dbg45Path`, default `${workspaceFolder}/bin/dbg45`):

```json
{
  "type": "cc45",
  "request": "launch",
  "name": "Debug in xemu",
  "program": "${workspaceFolder}/prog.prg",
  "stopOnEntry": true,
  "xemu": "/path/to/xmega65.native"
}
```

## On a C64 Ultimate

`--u64 HOST` debugs a C64 program (`cc45 --target=c64 -g`) on a C64 Ultimate (or an Ultimate 64) over its REST API,
as `deploy45 u64` reaches it (#1308): the same commands, the same Debug Adapter Protocol.

```
$ cc45 --target=c64 -O2 -g sum.c -o sum.prg
$ dbg45 --u64 192.168.1.64 --u64-password secret sum.prg
(dbg45) break sum
(dbg45) run
```

The API reads and writes memory (by DMA: the CPU runs on) and loads programs, but has no CPU monitor, so the
program brings one: `lib/c64/dbgmon.s45`, about 200 bytes, which `ln45 -g` links into a C64 program
(`--no-dbgmon` leaves it out) and `crt0_c64` starts before `main`:

- A breakpoint is a `BRK` dbg45 writes over the instruction (memory reads show the program's byte). The KERNAL's
  IRQ entry finds the B flag and goes through `CBINV` (`$0316`) to the monitor, which puts the registers in its
  mailbox (`__dbgmon`, its address in the debug file) and waits, interrupts off, until dbg45 writes the command
  byte (and any registers it changed).
- A pause sets the mailbox's request byte; the monitor's wedge on `CINV` (`$0314`) stops at the next interrupt
  (1/60 s), then runs the KERNAL's handler.
- A step puts temporary `BRK`s where the instruction can go (both ways of a branch, a `JSR`'s routine, `RTS`'s and
  `RTI`'s return address from the stack, `JMP ($nnnn)`'s target) and resumes. No `BRK` goes at `$D000` and up
  (I/O, the KERNAL's ROM) or where BASIC's ROM is banked in: a `JSR` into ROM is stepped over; a breakpoint there
  is refused.
- `run` loads the program (`runners:load_prg`: the machine is reset), waits for the `READY.` after the Ultimate's
  `LOADING` (the boot screen's comes first), writes the breakpoints and types `RUN` into the KERNAL's keyboard buffer.
  The upload's file is then deleted from the Ultimate's `/Temp` over FTP (see [deploy45](deploy45.md)); breakpoints and
  other writes go in the URL, leaving none. `kill` resets the machine.
- An Ultimate that refuses uploads (firmware 3.14 after many in a session: "Cannot open file", "Could not read data
  from attachment"; see [deploy45](deploy45.md)): the program goes in by DMA (the machine reset, its bytes and BASIC's
  pointers written) and every write (breakpoints, memory, registers) as `PUT machine:writemem` with the bytes in the
  URL, so a session goes on as before.

The mailbox is laid out as m65ide's C64 Ultimate monitor's (m65ide #60): state, command, request, A, X, Y, P, SP,
PC, the IRQ vector it replaced; then a stop count and `DM`. A program that turns interrupts off for good, banks the
KERNAL out (its interrupts then go through `$FFFE`, past the monitor) or moves `CBINV` / `CINV` cannot be stopped
or paused that way. Each stop, step and read is an HTTP request: a `step` through a long line takes a while.

## Exit Codes

0, or 1 on an error before it starts (no program, no debug file, an unknown option, an unreadable `-x` file); a session's errors are printed (`error: ...`) and it goes on.

## Tests

`src/test/test_dbg45.sh` (run by `test_xemu.sh`, both calling conventions): a command-line session on `test_debug_file_xemu.c` checked line by line, a DAP session and a DAP pause (`src/test/dap_client.py`), `--timeout`. Without an xemu that has the breakpoint list it is skipped (`DBG45_XEMU` points at one).

`src/test/test_dbg45_u64.sh` (both calling conventions): `--u64` against `src/test/u64_mock.py`, a C64 Ultimate's REST API answered by mmemu's `c64u` machine: the same session on the program built for the C64, a pause of a program that runs on (`--timeout`), a wrong password; that the monitor is linked with `-g` only. Without mmemu it is skipped.

## See Also

- [ln45](ln45.md#debug-file) — the debug file (`-g`)
- [cc45](cc45.md) — `-g` in a one-step build
- [deploy45](deploy45.md) — `u64`: the same Ultimate, its REST API
- [objdump45](objdump45.md) — `-g`, an object's debug information
