# cbm.h — Commodore KERNAL Interface for MEGA65

`<cbm.h>` provides small C wrappers for the standard Commodore KERNAL jump table, plus PETSCII control codes, device numbers and the jump-table addresses. Each wrapper is a `static __forceinline` function in the header (always inlined: a call of one is the register loads and the `JSR` in the caller, no call of a wrapper), one cc45 [`__jsr`](../bin/cc45.md#calling-an-address-__jsr-__jsr_raw-__jmp) call: `cbm_setlfs` is `__jsr(KERNAL_SETLFS, .A = lfn, .X = device, .Y = sa)`, `cbm_open` returns `__jsr(KERNAL_OPEN).Carry`. A KERNAL address goes through `__rom_calli` / `__rom_call`, which calls the routine on the ROM's base page 0 **and on the ROM's page-1 stack** (the caller's 8-bit stack, saved at startup): the KERNAL's disk code crashes on the program's 16-bit stack. Registers and flags pass through both ways, as for a direct `JSR`.

`__rom_call` comes from the library (`stdlib_asm/rom_call.s45`, linked only by programs that call it, #322) and `__jsr`'s register bytes from `c45.lib`/`c45_stack.lib` (`stdlib_asm/cbm_args.s45`), so programs must be linked with the library (a one-step `cc45 prog.c -o prog.prg` does this).

Compatible with C64, C128 and MEGA65 KERNAL jump tables.

## Usage

```c
#include <cbm.h>

int main() {
    cbm_chrout('H');
    cbm_chrout('I');
    cbm_chrout(CH_RETURN);
    return 0;
}
```

## Your own KERNAL calls

A routine the header does not wrap is one `__jsr` (see [cc45.md](../bin/cc45.md#calling-an-address-__jsr-__jsr_raw-__jmp)):

```c
unsigned char row, col;
__jsr(KERNAL_PLOT, .Carry = 1, .X -> row, .Y -> col);   /* where the cursor is */
if (__jsr(KERNAL_SAVE, .A = zp, .XY = end).Carry) ...  /* SAVE failed */
```

Test: `src/test-resources/test_cbm_xemu.c` (the wrappers at run time).

## Character I/O

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_chrout` | `void cbm_chrout(char c)` | Output character to the current output channel (KERNAL `$FFD2`) |
| `cbm_chrin` | `int cbm_chrin(void)` | Read character from the current input channel (KERNAL `$FFCF`) |
| `cbm_getin` | `int cbm_getin(void)` | Get character from the keyboard queue, non-blocking (KERNAL `$FFE4`). Returns 0 if the queue is empty |

## I/O Status

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_readst` | `int cbm_readst(void)` | Read the I/O status byte (KERNAL `$FFB7`). Bit meanings depend on the device |

## File I/O

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_setlfs` | `void cbm_setlfs(char lfn, char device, char sa)` | Set logical file number, device and secondary address (KERNAL `$FFBA`) |
| `cbm_setnam` | `void cbm_setnam(char *name, char len)` | Set filename for the next OPEN/LOAD/SAVE (KERNAL `$FFBD`) |
| `cbm_setbnk` | `void cbm_setbnk(char data_bank, char name_bank)` | The banks (0-5, chip RAM) of the next LOAD/SAVE's data and of its file name (the C65 KERNAL's SETBNK, `$FF6B`) |
| `cbm_load` | `unsigned int cbm_load(const char *name, unsigned char device, void *data)` | cc65's (library, `stdlib_asm/cbm_kernal.s45`): file `name` loaded from `device` to `data` (secondary address 0), or to the address in the file for `NULL` (1); the bytes loaded (for `NULL` the end address, as cc65's), 0 on an error with `_oserror` set. (The earlier `cbm_load(addr)` of this header is `cbm_k_load(0, addr)` now: its end address, or `addr` on an error) |
| `cbm_save` | `unsigned char cbm_save(const char *name, unsigned char device, const void *data, unsigned int size)` | cc65's (library): `size` bytes at `data` saved as `name`; 0, or the KERNAL's error (also in `_oserror`) |
| `cbm_load_far` | `int cbm_load_far(char *name, char len, char device, unsigned long lin)` | LOAD file `name` (`len` characters, in bank 0) from `device` to the linear address `lin` in chip RAM (banks 0-5), its two-byte header skipped: `cbm_setbnk`, `cbm_setnam`, `cbm_setlfs` with secondary address 0 and LOAD (`$FFD5`), then the banks back to 0. Returns 0 on success, 1 on error. `examples/mega65/c/glamlambs` loads its music into bank 5 and its salon's picture into banks 4 and 5 with it |
| `cbm_k_open` | `unsigned char cbm_k_open(void)` | Open the logical file set up by `cbm_setlfs`/`cbm_setnam` (KERNAL `$FFC0`; library, `stdlib/stdio_kernal.c`). Returns 0 on success, else the KERNAL's status (`READST`), 1 when that is 0 |
| `cbm_k_close` | `unsigned char cbm_k_close(unsigned char lfn)` | Close a logical file (KERNAL `$FFC3`; library). Returns 0 |
| `cbm_chkin` | `int cbm_chkin(char lfn)` | Set input channel. Returns 0 on success, 1 on error (KERNAL `$FFC6`) |
| `cbm_chkout` | `int cbm_chkout(char lfn)` | Set output channel. Returns 0 on success, 1 on error (KERNAL `$FFC9`) |
| `cbm_clrchn` | `void cbm_clrchn(void)` | Restore default I/O channels (KERNAL `$FFCC`) |
| `cbm_clall` | `void cbm_clall(void)` | Close all open files (KERNAL `$FFE7`) |

`cbm_open(device, filename, type)` and `cbm_close(fd)` are `stdio.h`'s, library functions in cc65's style (see [stdlib.md](stdlib.md#cbm-file-api)). `cbm.h` once had `static` `cbm_open(void)` / `cbm_close(char)` for the KERNAL's OPEN and CLOSE; with both headers in one file those took over without a diagnostic, and since #806 their conflicting types are an error, so they were removed: call `cbm_k_open()` / `cbm_k_close(lfn)` instead. The two headers can be included together.

### File I/O Example

```c
#include <cbm.h>

void read_file(void) {
    char ch;
    int st;

    // Open file "DATA" on device 8, secondary address 0
    cbm_setlfs(1, DEV_DISK_8, 0);
    cbm_setnam("data", 4);
    if (cbm_k_open()) return;    // error

    cbm_chkin(1);                 // set as input channel

    do {
        ch = cbm_chrin();
        cbm_chrout(ch);           // echo to screen
        st = cbm_readst();
    } while (st == 0);

    cbm_clrchn();
    cbm_k_close(1);
}
```

## Keyboard

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_stop` | `int cbm_stop(void)` | Check the STOP key (KERNAL `$FFE1`). Returns 1 if pressed, 0 otherwise |

## Screen

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_gotoxy` | `void cbm_gotoxy(char col, char row)` | Set cursor position (0-based). KERNAL PLOT (`$FFF0`) with carry clear |
| `cbm_wherexy` | `int cbm_wherexy(void)` | Get cursor position (PLOT with carry set). Returns col in the low byte, row in the high byte |
| `cbm_screen` | `int cbm_screen(void)` | Get screen size (KERNAL `$FFED`): its X in the low byte, Y in the high byte. The MEGA65's KERNAL gives the last column and row (79 and 24 on the 80x25 screen); the C64's gives the counts |

### Screen Example

```c
#include <cbm.h>

void print_at(char col, char row, char *msg) {
    cbm_gotoxy(col, row);
    while (*msg) {
        cbm_chrout(*msg);
        msg = msg + 1;
    }
}
```

## System Clock

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_rdtim` | `unsigned long cbm_rdtim(void)` | KERNAL RDTIM (`$FFDE`): the MEGA65's returns the CIA 1 time of day in packed BCD (Y hours, X minutes, A seconds, Z tenths; the C64's jiffy count is not on the machine). Returned as `0xHHMMSSTT`: hours `$00`-`$23`, minutes and seconds `$00`-`$59`, tenths `$00`-`$09` (12:34:56.7 is `0x12345607`; #742, it was an `int` of hours and minutes). The KERNAL turns the CIA's 12-hour clock into 24 hours by adding 12 for PM, so its 12 o'clock hours come out as `$24` (12 PM) and `$12` (12 AM); `cbm_rdtim` corrects them to `$12` and `$00` (#908; no other hour gives those values). For frames use `clock()` (`<time.h>`) |

## Serial Bus (IEC)

| Function | Signature | Description |
|----------|-----------|-------------|
| `cbm_listen` | `void cbm_listen(char device)` | Send LISTEN to a device (KERNAL `$FFB1`) |
| `cbm_unlisten` | `void cbm_unlisten(void)` | Send UNLISTEN (KERNAL `$FFAE`) |
| `cbm_talk` | `void cbm_talk(char device)` | Send TALK to a device (KERNAL `$FFB4`) |
| `cbm_untalk` | `void cbm_untalk(void)` | Send UNTALK (KERNAL `$FFAB`) |
| `cbm_second` | `void cbm_second(char sa)` | Send secondary address after LISTEN (KERNAL `$FF93`) |
| `cbm_tksa` | `void cbm_tksa(char sa)` | Send secondary address after TALK (KERNAL `$FF96`) |
| `cbm_ciout` | `void cbm_ciout(char data)` | Send a byte on the serial bus (KERNAL `$FFA8`) |
| `cbm_acptr` | `int cbm_acptr(void)` | Get a byte from the serial bus (KERNAL `$FFA5`) |

## cc65's `cbm_k_` Functions

Library functions under cc65's names (not `static` in the header; `__fastcall__`): each the MEGA65 KERNAL's routine, its arguments in the registers it takes, doing what the MEGA65's KERNAL does (its UDTIM samples the STOP key into `$91`, no jiffy clock; its SCNKEY acts on the modifier keys and fills no buffer, the keys waiting at `$D610`), through `__rom_call`, so disk I/O works on the program's relocated base page and 16-bit stack. In assembly (`stdlib_asm/cbm_kernal.s45`): `cbm_k_acptr`, `cbm_k_basin` (CHRIN), `cbm_k_bsout` (CHROUT), `cbm_k_ciout`, `cbm_k_ckout` (CHKOUT: 0 or the KERNAL's error), `cbm_k_clall`, `cbm_k_clrch` (CLRCHN), `cbm_k_getin`, `cbm_k_iobase`, `cbm_k_listen`, `cbm_k_load(flag, addr)` (the end address; on an error `addr`, `_oserror` set), `cbm_k_save(start, end)` (0 or the error; its start pointer goes in the ROM's page 0 at `$FB`/`$FC`, whose bytes are put back), `cbm_k_scnkey`, `cbm_k_second`, `cbm_k_settim(timer)` (SETTIM with `timer` in Q: A the low byte, X, Y, Z the high byte; the MEGA65's takes the time of day in packed BCD, A seconds, X minutes, Y hours, Z tenths, `0xTTHHMMSS`, as its RDTIM returns in Q; Z was left as it was), `cbm_k_talk`, `cbm_k_tksa`, `cbm_k_udtim`, `cbm_k_unlsn`, `cbm_k_untlk`. In C (`stdlib/stdio_kernal.c`, also declared in `stdio.h`): `cbm_k_chkin`, `cbm_k_chkout`, `cbm_k_clrchn`, `cbm_k_readst`, `cbm_k_setlfs`, `cbm_k_setnam` (the name's length counted), `cbm_k_open`, `cbm_k_close`, `cbm_k_chrin`, `cbm_k_chrout`. `_oserror` (also in `errno.h`) holds the last load or save error. Besides: **`get_tv()`** `TV_NTSC` (0) or `TV_PAL` (1) from `$D06F` bit 7 (cc65's `TV_OTHER`, 2, is defined and never returned); **`waitvsync()`** waits for the raster to start the next frame (`$D011` bit 7 set, then clear). Tests: `test_cc65_more_xemu.c` (`cbm_save` and `cbm_load` on a D81 in drive 8), `test_cbmk_xemu.c` (each against the KERNAL: `cbm_k_settim` read back by RDTIM, a file through the channel and through the serial bus wrappers, `cbm_k_save`, `cbm_k_clall`, `cbm_k_udtim`, `cbm_k_scnkey`). cc65's `kbrepeat` is not there: the MEGA65's key repeat is not the C64 KERNAL's `$028A`.

## PETSCII Control Codes

| Constant | Value | Description |
|----------|-------|-------------|
| `CH_RETURN` | `$0D` | Carriage return |
| `CH_DELETE` | `$14` | Delete character |
| `CH_INSERT` | `$94` | Insert |
| `CH_CLEAR` | `$93` | Clear screen |
| `CH_HOME` | `$13` | Cursor home |
| `CH_CURSOR_UP` | `$91` | Cursor up |
| `CH_CURSOR_DOWN` | `$11` | Cursor down |
| `CH_CURSOR_LEFT` | `$9D` | Cursor left |
| `CH_CURSOR_RIGHT` | `$1D` | Cursor right |
| `CH_REVERSE_ON` | `$12` | Reverse video on |
| `CH_REVERSE_OFF` | `$92` | Reverse video off |

### Color Constants

| Constant | Value |
|----------|-------|
| `CH_COLOR_BLACK` | `$90` |
| `CH_COLOR_WHITE` | `$05` |
| `CH_COLOR_RED` | `$1C` |
| `CH_COLOR_CYAN` | `$9F` |
| `CH_COLOR_PURPLE` | `$9C` |
| `CH_COLOR_GREEN` | `$1E` |
| `CH_COLOR_BLUE` | `$1F` |
| `CH_COLOR_YELLOW` | `$9E` |

## Device Numbers

| Constant | Value | Description |
|----------|-------|-------------|
| `DEV_KEYBOARD` | `0` | Keyboard |
| `DEV_TAPE` | `1` | Datasette |
| `DEV_RS232` | `2` | RS-232 |
| `DEV_SCREEN` | `3` | Screen |
| `DEV_PRINTER` | `4` | Printer |
| `DEV_DISK_8` | `8` | Disk drive (unit 8) |
| `DEV_DISK_9` | `9` | Disk drive (unit 9) |

## KERNAL Jump Table Addresses

All addresses are available as `#define` constants with the `KERNAL_` prefix:

| Constant | Address | Description |
|----------|---------|-------------|
| `KERNAL_ACPTR` | `$FFA5` | Get byte from serial bus |
| `KERNAL_CHKIN` | `$FFC6` | Open channel for input |
| `KERNAL_CHKOUT` | `$FFC9` | Open channel for output |
| `KERNAL_CHRIN` | `$FFCF` | Get character from input channel |
| `KERNAL_CHROUT` | `$FFD2` | Output character to channel |
| `KERNAL_CIOUT` | `$FFA8` | Send byte to serial bus |
| `KERNAL_CINT` | `$FF81` | Initialize screen editor |
| `KERNAL_CLALL` | `$FFE7` | Close all open files |
| `KERNAL_CLOSE` | `$FFC3` | Close a logical file |
| `KERNAL_CLRCHN` | `$FFCC` | Clear I/O channels to default |
| `KERNAL_GETIN` | `$FFE4` | Get character from keyboard queue |
| `KERNAL_IOBASE` | `$FFF3` | Get I/O base address |
| `KERNAL_IOINIT` | `$FF84` | Initialize I/O devices |
| `KERNAL_LISTEN` | `$FFB1` | Send LISTEN to serial bus |
| `KERNAL_LOAD` | `$FFD5` | Load from device |
| `KERNAL_MEMBOT` | `$FF9C` | Get/set bottom of memory |
| `KERNAL_MEMTOP` | `$FF99` | Get/set top of memory |
| `KERNAL_OPEN` | `$FFC0` | Open a logical file |
| `KERNAL_PLOT` | `$FFF0` | Get/set cursor position |
| `KERNAL_RAMTAS` | `$FF87` | Initialize RAM, tape buffer, screen |
| `KERNAL_RDTIM` | `$FFDE` | Read system clock |
| `KERNAL_READST` | `$FFB7` | Read I/O status word |
| `KERNAL_RESTOR` | `$FF8A` | Restore default I/O vectors |
| `KERNAL_SAVE` | `$FFD8` | Save to device |
| `KERNAL_SCNKEY` | `$FF9F` | Scan keyboard |
| `KERNAL_SCREEN` | `$FFED` | Get screen size |
| `KERNAL_SECOND` | `$FF93` | Send secondary address after LISTEN |
| `KERNAL_SETLFS` | `$FFBA` | Set logical/first/second address |
| `KERNAL_SETMSG` | `$FF90` | Set KERNAL message control |
| `KERNAL_SETNAM` | `$FFBD` | Set filename |
| `KERNAL_SETTIM` | `$FFDB` | Set system clock |
| `KERNAL_STOP` | `$FFE1` | Check for STOP key |
| `KERNAL_TALK` | `$FFB4` | Send TALK to serial bus |
| `KERNAL_TKSA` | `$FF96` | Send secondary address after TALK |
| `KERNAL_UDTIM` | `$FFEA` | Update system clock |
| `KERNAL_UNLSN` | `$FFAE` | Send UNLISTEN to serial bus |
| `KERNAL_UNTLK` | `$FFAB` | Send UNTALK to serial bus |
| `KERNAL_VECTOR` | `$FF8D` | Get/set KERNAL vectors |

## Implementation Notes

- The functions are `static __forceinline` (`inline __attribute__((always_inline))`): every call is expanded in the caller, at any `-O` level, and no copy of a wrapper is emitted unless its address is taken. `inline` alone would not do: cc45 does not look into a statement expression (which `__jsr` is) of a function with parameters when it decides what is safe to inline, and calls it.
- Those with parameters are `__regparm` as well: where one is called after all (through a pointer, or in a function compiled as written, `#pragma cc45 optimize(off)`), its first argument arrives in A or A:X.
- Arguments are loaded into the registers from where they are (`cbm_setlfs(1, 8, 2)` is `ldy #2` / `ldx #8` / `lda #1` and the call); `__jsr`'s bytes (`___jsr_a`, `___jsr_x`, … in `stdlib_asm/cbm_args.s45`) hold only a value with no address of its own, and the results read after the call.
- The KERNAL addresses are hardcoded — they are the same on C64, C128 and MEGA65 ROMs.
- Values are returned in A (low) and X (high), cc45's return convention.
- Functions that can fail convert the KERNAL carry flag into the return value: carry set = 1 (error), clear = 0.

## See Also

- [stdlib.md](stdlib.md) — standard C library (including the `stdio.h` CBM file API)
- [../bin/cc45.md](../bin/cc45.md) — C compiler (inline assembly, calling conventions)
