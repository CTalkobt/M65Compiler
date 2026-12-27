/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* hyppo.h — the MEGA65 hypervisor's (Hyppo's) DOS calls, by their registers
 *
 * A DOS call is a write of the function number to $D640 (A) with its
 * arguments in X, Y and Z; the hypervisor runs it and returns to the
 * instruction after the write (a CLV), with its results in A, X, Y, Z and the
 * carry set when it succeeded (clear: A holds the error code, which
 * hyppo_error() also gives). Each wrapper here is a __jsr_raw call of the
 * library's __hyppo_trap (sta $D640 / clv / rts, stdlib_asm/hw_hyper.s45):
 * cc45 loads every register just before the jsr and reads the results just
 * after it, so nothing the optimizer does in between can change them (#1245).
 *
 * Usage:
 *   #include <hyppo.h>
 *   if (!hyppo_setname(name) || !hyppo_loadfile(0x40000UL))
 *       printf("error %u\n", hyppo_error());
 *
 * Writing your own: __jsr_raw(__hyppo_trap, .A = function, .X = ..., .Y = ...,
 * .Z = ..., .A -> result).Carry. In assembly, ca45 keeps a write to
 * $D640-$D67F and the instruction after it as written; put any other code
 * whose registers matter in ways the optimizer cannot see between
 * .noopt_start and .noopt_end (in C: #pragma cc45 optimize(off) around the
 * function). See doc/bin/cc45.md, "Hypervisor calls".
 *
 * Function numbers and registers: mega65-core src/hyppo/dos.asm
 * (dos_and_process_trap_table). Bits 1-6 of A select the function.
 */
#ifndef HYPPO_H
#define HYPPO_H

/* the library's trap: sta $D640 / clv / rts, every register its argument and result */
extern void __hyppo_trap(void);

/* DOS function numbers (A at $D640) */
#define HYPPO_GETVERSION      0x00  /* A.X the OS version, Y.Z the DOS version (high bytes first) */
#define HYPPO_GETDEFAULTDRIVE 0x02  /* A the default drive */
#define HYPPO_GETCURRENTDRIVE 0x04  /* A the current drive */
#define HYPPO_SELECTDRIVE     0x06  /* X the drive */
#define HYPPO_GETCWD          0x0A  /* Q the current directory's cluster */
#define HYPPO_CHDIR           0x0C  /* to the directory entry found last */
#define HYPPO_OPENDIR         0x12  /* A the file descriptor */
#define HYPPO_READDIR         0x14  /* X the descriptor, Y the page the entry goes to */
#define HYPPO_CLOSEDIR        0x16  /* X the descriptor */
#define HYPPO_OPENFILE        0x18  /* the entry found last: A the descriptor */
#define HYPPO_READFILE        0x1A
#define HYPPO_WRITEFILE       0x1C
#define HYPPO_MKFILE          0x1E  /* the name set; X/Y/Z the length ($ZZYYXX) */
#define HYPPO_CLOSEFILE       0x20  /* X the descriptor */
#define HYPPO_CLOSEALL        0x22
#define HYPPO_RMFILE          0x26
#define HYPPO_SETNAME         0x2E  /* X/Y the name's address (ASCII, 0-terminated, below $8000) */
#define HYPPO_FINDFIRST       0x30
#define HYPPO_FINDNEXT        0x32
#define HYPPO_FINDFILE        0x34
#define HYPPO_LOADFILE        0x36  /* the file named to X/Y/Z: a 24-bit address in the first 16 MB */
#define HYPPO_GETERRORCODE    0x38  /* A the last error */
#define HYPPO_CDROOTDIR       0x3C  /* X the drive */
#define HYPPO_LOADFILE_ATTIC  0x3E  /* as LOADFILE, to $8000000 + X/Y/Z (attic RAM) */
#define HYPPO_D81ATTACH0      0x40  /* the disk image named, as drive 0 */
#define HYPPO_D81DETACH       0x42
#define HYPPO_D81WRITE_EN     0x44  /* the attached image writable */
#define HYPPO_D81ATTACH1      0x46  /* the disk image named, as drive 1 */

/* Any function: 1 when it succeeded (the carry) */
static __forceinline unsigned char hyppo_call(unsigned char fn, unsigned char x, unsigned char y, unsigned char z) {
    return __jsr_raw(__hyppo_trap, .A = fn, .X = x, .Y = y, .Z = z).Carry;
}

/* The last error's code (0: none) */
static __forceinline unsigned char hyppo_error(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_GETERRORCODE).A;
}

/* The hypervisor's version, high byte first ($0100: 1.0) */
static __forceinline unsigned int hyppo_os_version(void) {
    unsigned char hi, lo;
    __jsr_raw(__hyppo_trap, .A = HYPPO_GETVERSION, .A -> hi, .X -> lo);
    return ((unsigned int)hi << 8) | lo;
}

/* The DOS's version, high byte first */
static __forceinline unsigned int hyppo_dos_version(void) {
    unsigned char hi, lo;
    __jsr_raw(__hyppo_trap, .A = HYPPO_GETVERSION, .Y -> hi, .Z -> lo);
    return ((unsigned int)hi << 8) | lo;
}

static __forceinline unsigned char hyppo_default_drive(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_GETDEFAULTDRIVE).A;
}

static __forceinline unsigned char hyppo_current_drive(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_GETCURRENTDRIVE).A;
}

static __forceinline unsigned char hyppo_select_drive(unsigned char drive) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_SELECTDRIVE, .X = drive).Carry;
}

static __forceinline unsigned char hyppo_cd_root(unsigned char drive) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_CDROOTDIR, .X = drive).Carry;
}

static __forceinline unsigned char hyppo_close_all(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_CLOSEALL).Carry;
}

/* The name for the next load, attach or find: ASCII (not PETSCII), 0-terminated,
 * at an address below $8000 (hw_hyper_set_filename of <hw_io.h> converts a
 * PETSCII name and copies it to a page-aligned buffer, as older Hyppos want) */
static __forceinline unsigned char hyppo_setname(const char *name) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_SETNAME, .XY = (unsigned int)name).Carry;
}

/* The file named, whole, to a 24-bit address (the first 16 MB) */
static __forceinline unsigned char hyppo_loadfile(unsigned long address) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_LOADFILE, .X = (unsigned char)address,
                     .Y = (unsigned char)(address >> 8), .Z = (unsigned char)(address >> 16)).Carry;
}

/* The file named, whole, to attic RAM at $8000000 + offset */
static __forceinline unsigned char hyppo_loadfile_attic(unsigned long offset) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_LOADFILE_ATTIC, .X = (unsigned char)offset,
                     .Y = (unsigned char)(offset >> 8), .Z = (unsigned char)(offset >> 16)).Carry;
}

/* The disk image named (.d81) as drive 0 or 1; detach; make it writable */
static __forceinline unsigned char hyppo_d81_attach(unsigned char drive) {
    return __jsr_raw(__hyppo_trap, .A = drive ? HYPPO_D81ATTACH1 : HYPPO_D81ATTACH0).Carry;
}
static __forceinline unsigned char hyppo_d81_detach(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_D81DETACH).Carry;
}
static __forceinline unsigned char hyppo_d81_write_enable(void) {
    return __jsr_raw(__hyppo_trap, .A = HYPPO_D81WRITE_EN).Carry;
}

#endif /* HYPPO_H */
