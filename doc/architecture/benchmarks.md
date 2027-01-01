# Benchmarks: cc45 beside the other 6502 C compilers

`make bench` (or `python3 src/bench/run_bench.py`) builds the 6502 C compiler
benchmarks with cc45, runs them in xemu, checks their results and prints cc45's
program sizes and times beside the published results of cc65, llvm-mos, Oscar64,
sdcc, vbcc and Calypsi (#129).

The benchmarks are gglabs' bench8 ([6502 C Compilers
Comparison](https://gglabs.us/node/2293), 2022) as kept up to date by
[c-bench-64](https://github.com/thred/c-bench-64), which also publishes the
other compilers' results. They are not in this repository (they carry no
licence): `run_bench.py` downloads c-bench-64 at a pinned commit
(`SUITE_COMMIT`, checked against `SUITE_SHA256`) into `build/bench/`, once.

| Benchmark | What it exercises |
|---|---|
| `aes256` | AES-256-CBC of 8 KB: table lookups, arrays, bit operations |
| `crc8`, `crc16`, `crc32` | a CRC of the 8 KB at `$E000`: shifts of `char`, `int`, `long` |
| `dhrystone` | Dhrystone 2.1, 1000 runs: structs, `strcpy`/`strcmp`, calls |
| `fact` | recursion |
| `pi` | 160 digits of π: `long` multiply and divide |
| `pow` | recursion and `float` |
| `puff2` | zlib's inflate (puff) of a deflated file |
| `sieve`, `sieve_bit` | the sieve of Eratosthenes, in bytes and in bits |

## Running

```bash
make bench                                    # all, at 1 MHz, cc45 -O2 -ffunction-sections
make bench BENCH_ARGS="--speed 40"            # at the MEGA65's 40 MHz
python3 src/bench/run_bench.py --cflags=-O3 pi fact
python3 src/bench/run_bench.py --json r.json  # the results as JSON too
```

| Option | |
|---|---|
| `--speed 1\|3\|40` | the CPU's speed while the benchmark runs (`$D031`/`$D054`). 1 (default) compares with the published results, all measured on a C64. |
| `--cflags=OPTS` | cc45's options (default `-O2 -ffunction-sections`; `-fsigned-default` is always added: the sources are standard C). `-fno-zpcall` links `c45_stack.lib`. With `-ffunction-sections`, ln45 links with `--gc-inputs`, dropping the functions and data nothing reaches (aes256's decryption: the benchmark only encrypts), as Oscar64's and llvm-mos's whole-program builds do. |
| `--target mega65\|c64` | the machine: the MEGA65 on xemu (default), or `cc45 --target=c64` on mmemu's C64 ([below](#the-c64-target-1334)) |
| `--xemu PATH` | the emulator (default `xemu-xmega65`, or `XEMU`) |
| `--mmemu PATH` | `--target c64`: the emulator (default `mmemu-cli`, or `MMEMU`) |
| `--steps N` | `--target c64`: at most N instructions a run (default 2,000,000,000) |
| `--rom PATH` | the MEGA65 ROM xemu uses, read for the expected values of the benchmarks that read the KERNAL (not passed to xemu; default `MEGA65_ROM`, `/rom/MEGA65.ROM`, `~/.local/share/xemu-lgb/mega65/MEGA65.ROM`). Without one those four are reported `unchecked`. |
| `--timeout S` | seconds per run (default 900) |
| `--work DIR` | the download and build directory (default `build/bench`) |
| `--json FILE` | write the results |
| `--fetch-only` | download the suite and stop |

It needs `bin/cc45`, `bin/ln45`, the library (`make lib`) and xemu; `openssl`
for `aes256`'s check (without it `aes256` is `unchecked`). The programs are
built in `build/bench/out-<speed>mhz/`. The exit status is 1 when a benchmark does not build,
does not finish or gives a wrong result.

## The harness

Each program is the benchmark's file, compiled with cc45, and cc45's own
`src/bench/main45.c` and `out45.c` in place of the suite's `main.c`,
`cia_timer.c` and `out.c`:

- **Time**: CIA 2's timer A counts phi2 (1 MHz on the MEGA65 at every CPU
  speed) and timer B counts its underflows: 32 bits of ticks, read as
  microseconds. The suite times with the TOD clock (tenths of a second), which
  does not run in step with a headless xemu (`-sleepless`).
- **Output**: `print`, `print_int`, `print_hex` keep the text at `$C100`
  instead of putting it on the screen; `main` writes `benchmark_check()`'s
  result and the ticks at `$C0C0` and prints one line, `CHECK n, $ticks TICKS`.
  (A screen that scrolls keeps xemu's `-prgexit` from seeing `READY.`.)
- **Checks**: a benchmark passes when its check returns 0 and it printed no
  `[FAIL]` (Dhrystone's check always returns 1: it passes on its `[OK]`s).
  The CRC benchmarks read the KERNAL at `$E000`, and their expected values are
  those of the C64's KERNAL; in C65 mode `$E000` is the C65 KERNAL (ROM
  `$3E000`), so `run_bench.py` computes the CRCs of those bytes from the ROM and
  compares them with the printed ones. `aes256` copies `$E000` with `memcpy`,
  which in cc45 is a DMA copy: the RAM there, not the ROM; its expected value is
  that RAM (from xemu's memory dump) encrypted by `openssl`.
- **Size**: the `.prg` file (with the BASIC stub), as the published sizes.

## Results

cc45 (2027-01-01, `-O2 -ffunction-sections`, at a54ec231) in xemu at 1 MHz, beside the published results of
each compiler's performance build (bytes / seconds; `!` a wrong result):

| Benchmark | cc45 | cc65 | llvm-mos | Oscar64 | sdcc | vbcc | Calypsi |
|---|---|---|---|---|---|---|---|
| aes256 | 3430 / 12.2 | 9491 / 203.7 | 10595 / 10.4 | 3585 / 10.4 | 5825 / 62.5 | 13573 / 38.6 | 6757 / - |
| crc8 | 1476 / 1.0 | 3014 / 3.2 | 7627 / 1.0 | 2097 / 0.4 | 2053 / 1.2 | 5490 / 1.2 | 4229 / 1.9 |
| crc16 | 1530 / 2.1 | 3056 / 4.3 | 7812 / 1.7 | 2145 / 1.6 | 2113 / 2.6 | 5715 / 2.6 | 4281 / 2.5 |
| crc32 | 1584 / 3.0 | 3409 / 40.0 | 8047 / 3.6 | 2244 / 2.5 | 2254 / 4.2 | 6026 / 5.0 | 4379 / 4.7 |
| dhrystone | 5104 / 3.5 | 6303 / 8.4 | 8289 / 1.9 | 3483 / 1.6 | 4680 / 5.6 | 11479 / 2.3 | 7028 / 10.5 |
| fact | 1967 / 33.4 | 3537 / 237.1 | 8958 / 43.6 | 2872 / 0.0 | 2761 / 112.3 | 7013 / 187.4 | 4666 / 209.0 |
| pi | 2400 / 9.0 | 3700 / 105.1 | 9403 / 63.1 | 3335 / 31.5 | 2843 / 81.1 | 5970 / 96.3 | 4788 / 122.0 |
| pow | 5670 / 6.5 | - | 33661 / 19.9 | 6713 / 3.3 | 8216 / 8.0 | 16235 / 23.6 | 13850 / 13.3 |
| puff2 | 10899 / 9.3 | 12845 / 47.7 | 26045 / 16.0 | 15831 / 7.3 | 11537 / 16.5 | 25411 / 19.8 | 12269 / 25.0! |
| sieve | 1972 / 9.3 | 3235 / 20.5 | 7217 / 18.8 | 2600 / 8.7 | 2291 / 20.8 | 5948 / 13.5 | 4285 / 21.2 |
| sieve_bit | 1827 / 18.5 | 3437 / 51.2 | 7912 / 20.4 | 2556 / 15.3 | 2414 / 29.5 | 6194 / 20.3 | 4406 / 27.7 |

(With `--cflags=-O2`, every function kept: aes256 4891 bytes, sieve 2224, sieve_bit 2267, puff2 11101; the
times the same.)

At 40 MHz (`--speed 40`) the times were about 1/34 of those at 1 MHz (measured
2026-11-04: crc8 0.07 s, fact 1.1 s, puff2 0.74 s).

**What the comparison is not**: the others ran on a PAL C64 in VICE (0.985 MHz,
the VIC-II taking cycles on badlines); cc45 runs on xemu's MEGA65 at 1 MHz,
with the 45GS02's instructions (`inw`, `asw`, 16-bit stack, the Z register,
`ldq`…) and its cycle counts at that speed, and the C65 KERNAL's bytes for the
CRCs (a CRC's time depends a little on its data). Read the times as a guide to
where cc45 stands, not to a tenth of a second.

`src/bench/basic_compile_bench.bas` is a different benchmark, of basic45
`--compile` (#369): seven BASIC loops timed in frames, built interpreted,
compiled and with `--speed`; it is run by hand and its results are in
[../bin/basic45.md](../bin/basic45.md).

## The C64 target (#1334)

`run_bench.py --target c64` builds the same programs with `cc45 --target=c64`
(and `c64.lib`) and runs them on mmemu's PAL C64 (`mmemu-cli -m c64`, until
`READY.`; `--mmemu PATH` or `MMEMU`). The harness is the same: CIA 2's timer A
counts the C64's phi2, 985,248 ticks a second, as on the C64s the published
results come from; mmemu's VIC-II takes its bad lines' cycles as a real one does.
The KERNAL readers read the C64's own KERNAL there, so `benchmark_check` knows
their values, as in the published runs. `--speed` is 1 only.

```bash
python3 src/bench/run_bench.py --target c64
python3 src/bench/run_bench.py --target c64 --cflags="-O2 -fundocumented"
```

The same programs on each machine (2027-01-01, cc45 `-O2 -ffunction-sections`
at a54ec231, both columns), bytes /
seconds; cc65, llvm-mos and Oscar64 are c-bench-64's published results (their
performance builds, on a C64):

| Benchmark | cc45 MEGA65 (1 MHz) | cc45 C64 | cc45 C64 `-fundocumented` | cc65 | llvm-mos | Oscar64 |
|---|---|---|---|---|---|---|
| aes256 | 3430 / 12.2 | 3951 / 14.2 | 3927 / 14.0 | 9491 / 203.7 | 10595 / 10.4 | 3585 / 10.4 |
| crc8 | 1476 / 1.0 | 1938 / 1.1 | 1938 / 1.1 | 3014 / 3.2 | 7627 / 1.0 | 2097 / 0.4 |
| crc16 | 1530 / 2.1 | 1994 / 2.3 | 1994 / 2.3 | 3056 / 4.3 | 7812 / 1.7 | 2145 / 1.6 |
| crc32 | 1584 / 3.0 | 2115 / 3.4 | 2115 / 3.4 | 3409 / 40.0 | 8047 / 3.6 | 2244 / 2.5 |
| dhrystone | 5104 / 3.5 | 5947 / 5.2 | 5928 / 5.2 | 6303 / 8.4 | 8289 / 1.9 | 3483 / 1.6 |
| fact | 1967 / 33.4 | 2969 / 86.2 | 2968 / 86.1 | 3537 / 237.1 | 8958 / 43.6 | 2872 / 0.0 |
| pi | 2400 / 9.0 | 3179 / 49.1 | 3178 / 49.0 | 3700 / 105.1 | 9403 / 63.1 | 3335 / 31.5 |
| pow | 5670 / 6.5 | 6447 / 11.1 | 6447 / 11.1 | - | 33661 / 19.9 | 6713 / 3.3 |
| puff2 | 10899 / 9.3 | 14959 / 13.1 | 14885 / 13.0 | 12845 / 47.7 | 26045 / 16.0 | 15831 / 7.3 |
| sieve | 1972 / 9.3 | 2426 / 11.2 | 2426 / 11.2 | 3235 / 20.5 | 7217 / 18.8 | 2600 / 8.7 |
| sieve_bit | 1827 / 18.5 | 2373 / 20.7 | 2373 / 20.7 | 3437 / 51.2 | 7912 / 20.4 | 2556 / 15.3 |

Every program gives the right result on the C64. They are 14 to 51% larger
than the MEGA65's (the lowered 45GS02 code: `ldq`/`stq`, `inw`, `phx`, `(zp),z`
become 6502 sequences), and smaller than cc65's and llvm-mos's in every
benchmark but puff2 (cc65's). In time cc45 on the C64 is ahead of cc65 in
all ten benchmarks both ran, ahead of llvm-mos in five of eleven (crc32, pi,
pow, puff2, sieve), and behind Oscar64 in all.

**Oscar64 on the same harness.** c-bench-64's published times are 5/6 of real time: its `tod_init` runs
the TOD clock in 60 Hz mode on a PAL C64, so the published columns read about 20% fast. Oscar64's own
programs, timed with this harness on mmemu's C64 (cc45 `-O2` from the table; lower is better):

| Benchmark | cc45 C64 | Oscar64 | cc45 / Oscar64 |
|---|---|---|---|
| aes256 | 14.2 | 12.37 | 1.15 |
| crc8 | 1.1 | 0.94 | 1.17 |
| crc16 | 2.3 | 2.08 | 1.11 |
| crc32 | 3.4 | 3.13 | 1.09 |
| dhrystone | 5.2 | 1.87 | 2.8 |
| pi | 49.1 | 36.85 | 1.33 |
| pow | 11.1 | 4.25 | 2.6 |
| puff2 | 13.1 | 8.54 | 1.53 |
| sieve | 11.2 | 10.38 | 1.08 |
| sieve_bit | 20.7 | 17.87 | 1.16 |

(fact: Oscar64 computes it at compile time.) The large gaps: Dhrystone (Oscar64 inlines the whole program
and folds much of it at compile time), pow (its floats have a 24-bit mantissa, cc45's the BASIC ROM's 32),
puff2 (the bit buffer's shifts) and pi (32-bit multiply and divide in software).

**Where the time goes** (profiled with the 2026-12-30 builds; the ratios are
those builds', now smaller: pi 5.5x, fact 2.6x, pow 1.7x, dhrystone 1.5x,
puff2 1.4x, the others 1.1-1.2x). A sample of the program counter every 10,000 to
200,000 instructions (mmemu's monitor, `run n` / `regs`) against ln45's map;
the shares are of the samples in the program (not BASIC's `READY.` after it):

| Benchmark | C64 / MEGA65 time | The most time |
|---|---|---|
| pi | 16x | `__udiv32` 59%, `__mul32` 32%: `long` divide and multiply in software (the MEGA65 has the math unit) |
| fact | 7.7x | `__mul32` 70%: `long` multiply |
| pow | 3.3x | the BASIC ROM's float routines (at `$B000` and `$E000`) about half, `__fr_enter` / `__fr_leave` (saving and restoring the zero page the ROM uses around each call) about a third |
| dhrystone | 2.2x | `__mul16k` 25% (indexing by a multiply by a constant), `strcpy` / `strcmp` |
| crc32 | 2.0x | the CRC loop itself, 99%: its 32-bit shifts and XORs, one 45GS02 Q instruction each, four 6502 instructions each once lowered |
| puff2 | 1.5x | `bits` 54% (32-bit shifts of the bit buffer), `decode` |
| aes256, crc8, crc16, sieve, sieve_bit | 1.1-1.2x | byte code the 6502 runs as fast |

So the most costly parts, in order: multiplication and division (the library's
6502 routines in place of the MEGA65's hardware multiplier and divider), the
float calls' zero-page save around the ROM, and 32-bit arithmetic lowered from
the Q instructions. The software stack costs nothing here:
`-fhw-stack-frames` gives the same sizes and times: these functions' frames
are static (ln45's `__sac` sections), fact's included.

**`-fundocumented`** saves 0 to 70 bytes (puff2: 70, dhrystone: 19) and up to
1% of the time: the pairs it replaces (ca45's *The undocumented instructions*)
are few in compiled code, and the library, where the time goes, is built
without it.

## Changing the suite

To move to a newer c-bench-64, set `SUITE_COMMIT` and `SUITE_SHA256` in
`run_bench.py` (the hash of
`https://codeload.github.com/thred/c-bench-64/tar.gz/<commit>`) and remove
`build/bench/`. A new benchmark goes in `BENCHMARKS` (its name in the results:
its source file).

## Compiler bugs the benchmarks found

Fixed with #129: a `typedef` with several declarators (`typedef struct {...}
Rec_Type, *Rec_Pointer;`, Dhrystone) did not parse; the second subscript of
`(*p)[i][j]` through a pointer to a 2-D array stepped by the size of a pointer
(tiny-AES's `state_t *`); a function whose multiply by a constant calls
`__mul16y` did not count Y among its clobbered registers, so a caller kept an
index in Y across the call (AES's MixColumns at `-O0`).
