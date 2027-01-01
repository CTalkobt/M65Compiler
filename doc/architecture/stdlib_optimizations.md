# Standard Library Implementation Notes (Performance)

How the performance-relevant parts of the C library are implemented, their known limits, and open work. For the API see [stdlib.md](stdlib.md).

Times are measured by `make bench-stdlib` (`src/test/bench_stdlib.sh`, #982): `src/test-resources/bench_stdlib_critical.c` run in xemu at 40.5 MHz, each benchmark timed with `clock_us()` and its results checked. In xemu, 2026-12-05 (`-O2`, ZP convention; per call): malloc + free of 32 bytes 24.8 us, memcpy of 256 bytes 28.2 us, memset of 512 bytes 19.9 us, strlen of 5 / 123 characters 4.6 / 44.9 us, strcmp of equal 9-character strings 10.5 us (3.5 us when the first character differs), qsort of 8 ints 562 us and of 32 reversed ints 3.55 ms, bsearch in 64 ints 119 us (found) / 142 us (missing), rand 2.8 us. These are xemu's timings; a MEGA65's own come from running the program there.

## Assembly Routines (`lib/stdlib_asm/`, ZP convention)

### malloc / free / calloc / realloc — `malloc.s45`

- Sorted singly-linked free list, first fit, block splitting, coalescing with both neighbours on `free`.
- Header: 2-byte size with bit 0 = allocated; free blocks also hold a 2-byte next pointer.
- Lazy initialization on the first `malloc`; bounds from `__heap_start`/`__heap_end` (0 = automatic, see [stdlib.md](stdlib.md#4-general-utilities-stdlibh)).
- `calloc` = `malloc` + `memset`; `realloc` always allocates, copies and frees (it never grows in place).
- Cost of `malloc` grows with the length of the free list (linear search).

### memcpy / memset / memmove / memcmp

`memcpy`, `memmove` and `memset` are one DMA job each (#325): `memmove` and `memset` set the command and jump to `__dma_mem` (`dma_mem.s45`), which runs an F018B copy or fill in bank 0 as the CPU sees it and returns the destination; `memcpy` fills in the same job itself, without `__dma_mem`'s loop over the two addresses (#1370: about 120 cycles of setup at 1 MHz, not 180). `memmove` copies downwards, from the last byte, when the destination is above the source. A length of 0 returns at once (a DMA length of 0 would be 64 KB). `memcmp` is a byte loop over `(zp),y` with a 16-bit count.

### strlen, strcpy, strcmp, strcat, strchr, …

Byte loops over `(zp),y`; when `Y` wraps the pointer's high byte is incremented, so strings of any length up to 65535 bytes work (`strlen` counts the pages in X; `puts` / `putstr` and `strcpy` step to the next page the same way). `strcpy` and `strcmp` take two bytes a pass (Y is even at the loop's top, so only the second `iny` can wrap), and `strcmp` reads each byte of the first string once (#1370: 19.6 cycles a byte for `strcpy` at 1 MHz on the MEGA65, not 21.4; `strcmp` 17.5 on the 6502, not 24). `strcpy` returns the destination it was given (it returned it 256 higher for each page copied).

### rand / srand — `rand.s45`

Until `srand`: two reads of the hardware RNG (`$D7EF`), each after waiting for `$D7FE` bit 7 to clear; bit 15 is cleared. After `srand`: C's reference generator, `next * 1103515245` by the hardware multiplier (the low 32 bits of the product) `+ 12345`, result bits 16–30 (143 bytes; the C version was 336).

### clock — `clock.s45`

Reads the KERNAL's 24-bit frame counter (`$110C`–`$110E`) until no byte changed since, and negates it (complemented, + 1: not `negq`, which the 45GS02 does not have; `$42 $42 $42` negates A alone): 46 bytes (the C version was 222).

### strtoul / strtol — `strtoul.s45`

A digit loop with the product `result * base` from the hardware multiplier (32 × 32 bits: any bit above the low 32, or a carry adding the digit, is an overflow); `strtol` checks its sign, calls `strtoul` and limits the range. 708 bytes for both (the C versions were 1733).

### strtok / strtok_r — `strtok.s45`

One routine: `strtok` passes its static save pointer to `strtok_r` (136 bytes; 584 in C).

### qsort / bsearch — `sort.s45`, `stdlib/qsort.c`

- Not recursive: median of three (element 0, the middle and the last) as the pivot, the smaller part of each partition sorted next and the larger one on a 16-entry stack (enough for any 16-bit count), insertion sort for 8 elements or fewer. An element's address is `base + index * size` by the hardware multiplier; the swap is a byte loop over `(zp),y`.
- The comparison function is called through `__sort_cmp` (`stdlib/qsort.c`), compiled in each library's calling convention: it calls the program's function through the pointer in that convention (ln45 bridges the assembly's call of `__sort_cmp` in `c45_stack.lib`, not a call through a pointer). The comparator may change any zero-page byte, so the state is in BSS: `qsort` is not reentrant (a comparator must not call `qsort` or `bsearch`).
- 1.3 KB with the C part (the C versions were 2.2 KB); 20 sorts of 300 ints: 58 → 49 frames (the comparator calls dominate).

### itoa / ltoa / utoa

Repeated division with the MEGA65 hardware divider (`$D770`…), digits pushed on the stack and popped in order.

## C Routines (`lib/stdlib/`)

### memcpy_optimized — `memcpy_fast.c`

Exported as `memcpy_optimized` (not declared in any header). For `n > 4` with both pointers 4-byte aligned it runs a C loop copying 4 bytes per iteration, otherwise it calls `memcpy`. It is not used by anything in the library, and no measurement shows it beating the assembly `memcpy`.

### strtof — `strtof.c`

The digits gathered as a whole number (up to 10 significant digits, the rest only moving the exponent), then scaled at the end by powers of ten from a table of 10^0–10^9 (multiplied or divided in steps of up to 10^9), so short decimals are exact (0.25 is 25 / 100).

### Float math — `float_rom_fns.c`, `floatmath.c`, `stdlib_asm/float_rom.s45`

- `sinf`, `cosf`, `tanf`, `atanf`, `logf`, `expf`, `sqrtf`, `fabsf` copy the argument into `__float_a` and call the BASIC 65 ROM routine through `float_rom.s45` (which switches to base page 0 around the ROM call); there are no tables or series in the library.
- Every ROM routine is entered through `__float_romcall` (`stdlib_asm/float_map.s45`, #614): the library's own map switch (`$4000-$7FFF` to the ROM, the map at `$011C` put back afterwards), about 110 cycles a call against 260 through the KERNAL's JSRFAR.
- With `cc45 -ffast-float=1` (or `-Ospeed`) the compiler's `+ - * /` and comparisons call the RAM routines of `stdlib_asm/float_fast.s45` (`__ffast_add` …) instead of the ROM's; the math functions above still use the ROM.
- `powf` = `expf(y * logf(|x|))`; `log10f` scales `logf`; `ldexpf` and `frexpf` change the exponent byte (no loop, exact); `log2f` is `frexpf`'s exponent plus `logf` of the fraction (exact for powers of two); `truncf` goes through `long` for |x| < 2^31.
- Speed is bounded by the ROM routines.

### printf family — `stdlib_asm/__vformat.s45`

One formatter for all `printf`/`sprintf`/`snprintf`/`fprintf` variants, writing through a per-call `put` callback (`__fastcall__`). It is hand-written assembly (1.7 KB; the C version compiled to 5.5 KB) with its state in BSS. Integer digits come from the `__fmt_utoa`/`__fmt_ultoa` hooks, linked only as the program's format strings need them; float formatting (`printf_float.c`/`sprintf_float.c`) is only linked when a float is passed to a variadic call. A program whose one call is a `sprintf` of `%d` is about 2.6 KB (2026-12-05; was 7 KB).

## Open Work

| Item | Notes |
|------|-------|
| `malloc` | Size-class free lists for small blocks; in-place `realloc` growth |
| `qsort` | Word/long fast paths in `swap`; iterate on the larger partition |
