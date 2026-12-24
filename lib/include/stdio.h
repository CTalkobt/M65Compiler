/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* stdio.h — Standard I/O for cc45 / MEGA65
 *
 * Provides traditional C FILE I/O (fopen, fread, fwrite, etc.) and
 * Commodore-style file handle I/O for native disk/tape operations.
 */

#pragma once

#include <stddef.h>
#include <stdarg.h>

/* ============================================================================
 * CHARACTER & STRING I/O (KERNAL-based)
 * ============================================================================ */

__fastcall__ int getchar(void);
__fastcall__ int putchar(int c);
__fastcall__ int puts(__petscii char *s);
/* puts without the newline (also __builtin_putstr); cc45 compiles
 * printf("text") -- no %, result unused -- as putstr("text") */
__fastcall__ int putstr(const char *s);
int sprintf(char *restrict buf, char *restrict fmt, ...);
int snprintf(char *restrict buf, size_t size, char *restrict fmt, ...);
int printf(__petscii char *restrict fmt, ...);
/* printf with the arguments as a va_list (stdlib/vprintf.c): what a
 * variadic function of the program's own passes on */
int vprintf(const __petscii char *restrict fmt, va_list ap);
int sscanf(const char *restrict str, const char *restrict fmt, ...);
int vsscanf(const char *restrict str, const char *restrict fmt, va_list ap);
int vsprintf(char *restrict buf, char *restrict fmt, va_list ap);
int vsnprintf(char *restrict buf, size_t size, char *restrict fmt, va_list ap);

/* ============================================================================
 * FILE STRUCTURE & TRADITIONAL FILE I/O
 * ============================================================================ */

/* FILE structure for C standard library I/O
 *
 * On MEGA65/Commodore, this wraps the native Commodore file handle
 * and provides buffering. Can use either disk45 or KERNAL for backend.
 */
typedef struct {
    unsigned char handle;           /* Commodore file handle (0-255) */
    unsigned char mode;              /* File mode (READ, WRITE, APPEND) */
    unsigned char flags;             /* _IOREAD, _IOWRITE, _IOEOF, _IOERR, _IOMYBUF */
    unsigned long position;          /* Current position in file */
    unsigned long file_size;         /* Total file size (0 if unknown) */
    unsigned char *buffer;           /* I/O buffer (if buffered) */
    unsigned int buf_size;           /* Buffer size */
    unsigned int buf_pos;            /* Position in buffer */
    unsigned int buf_len;            /* Bytes in buffer */
    unsigned char backend;           /* 0=KERNAL, 1=disk45, 2=memory */
    unsigned char ungetc_char;       /* Character pushed back by ungetc() */
    unsigned char ungetc_pending;    /* 1 while ungetc_char is pending */
    char *name;                      /* the name given to fopen (malloc'd): fseek reopens, '+' streams switch channels */
    unsigned char cbm_type;          /* CBM_T_SEQ or CBM_T_USR ("b") */
    unsigned char dirty;             /* (not used) */
    unsigned char upd_chan;          /* '+' stream: what is open (_UPD_*); 0 other streams */
    unsigned char upd_tmp;           /*   a tmpfile: scratched by fclose */
    unsigned char *upd_app;          /* positioned (fseek): the bytes gathered to append */
    unsigned int upd_blk;            /*   the block held (its index in the chain) */
    unsigned char upd_napp;          /*   the bytes gathered */
    unsigned char upd_wch;           /*   the channel writing at the end (0: none) */
    unsigned char upd_t0, upd_s0;    /*   the file's first block (track 0: not on the disk yet) */
    unsigned char upd_t, upd_s;      /*   the block held */
    unsigned char upd_dirty;         /*   it changed */
} FILE;

/* A stream opened with '+' ("r+", "w+", "a+"). A Commodore sequential file
 * is open for reading or for writing, never both, so the stream reads through
 * one channel and writes through another, opened as it switches (FILE.upd_chan):
 *   _UPD_READ   reading from the start ("r+", "a+");
 *   _UPD_WRITE  writing at the end: "@0:NAME,S,W" for a file not on the disk
 *               yet ("w+"; "a+" of a missing file), else "0:NAME,S,A";
 *   _UPD_END    the file written: reads give EOF until fseek;
 *   _UPD_NEW    no file on the disk yet ("w+": made by the first write, or
 *               empty by fclose);
 *   _UPD_BLOCK  positioned (below).
 * A write on "r+" goes to the end only once the reads reached it; before
 * that it overwrites, which needs fseek linked (else ESPIPE).
 * fseek (and rewind, fsetpos) makes a '+' stream positioned: its blocks read,
 * changed and written back in place through a direct-access channel ("U1",
 * "B-P", "U2"; stdlib/stdio_update.c, linked by fseek alone; FILE.backend
 * _IOBACKEND_UPDATE).
 * Appending ("a", and a '+' stream reopened and written at the end) is the
 * DOS's ",A": ROM V920413's DOS fails with 71, DIR ERROR, on a file that
 * already has two blocks or more (over 254 bytes), and leaves it open on the
 * disk. A newer ROM is needed for that. */
#define _UPD_READ   1
#define _UPD_WRITE  2
#define _UPD_END    3
#define _UPD_NEW    4
#define _UPD_BLOCK  5
#define _IOBACKEND_UPDATE 2

/* File position type */
typedef unsigned long fpos_t;

/* File open modes */
#define _IOREAD     0x01             /* File opened for reading */
#define _IOWRITE    0x02             /* File opened for writing */
#define _IOAPPEND   0x04             /* File opened for appending */
#define _IOBINARY   0x08             /* Binary mode (vs text) */
#define _IOEOF      0x10             /* EOF reached */
#define _IOERR      0x20             /* Error occurred */
#define _IOMYBUF    0x40             /* Buffer allocated by FILE */
#define _IOTRUNC    0x80             /* Truncate file on open (for write mode) */

/* Standard file pointers */
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

/* File operation constants */
#define EOF         (-1)
#define SEEK_SET    0
#define SEEK_CUR    1
#define SEEK_END    2
#define BUFSIZ      256              /* Default buffer size */
#define FILENAME_MAX 16              /* Max filename length (Commodore) */
#define FOPEN_MAX   8                /* Max simultaneous open files */
#define L_tmpnam    32               /* Length of temp filename */
#define TMP_MAX     10000            /* tmpnam names: TMP0000-TMP9999 */

/* setvbuf modes */
#define _IOFBF      0                /* fully buffered */
#define _IOLBF      1                /* line buffered */
#define _IONBF      2                /* unbuffered */

/* Stream file operations */
__fastcall__ FILE *fopen(const __petscii char *restrict filename, const char *restrict mode);
FILE *freopen(const char *restrict filename, const char *restrict mode, FILE *restrict stream);
__fastcall__ int fclose(FILE *stream);
int fflush(FILE *stream);

/* Character I/O */
__fastcall__ int fgetc(FILE *stream);
__fastcall__ int fputc(int c, FILE *stream);
/* getc / putc: fgetc / fputc (macros, as C allows; also functions, for
 * their address or after #undef) */
int getc(FILE *stream);
int putc(int c, FILE *stream);
#define getc(stream) fgetc(stream)
#define putc(c, stream) fputc((c), (stream))
char *fgets(char *restrict str, int size, FILE *restrict stream);
/* A line from stdin without its '\n' (no bound: prefer gets_s or fgets);
 * NULL at EOF with nothing read */
char *gets(char *s);
/* C11's: at most n - 1 characters; a longer line is read to its end and
 * gives "" and NULL (as s NULL or n 0) */
char *gets_s(char *s, size_t n);
int fputs(const char *restrict str, FILE *restrict stream);
int ungetc(int c, FILE *stream);
void perror(const char *s);

/* Block I/O */
size_t fread(void *restrict ptr, size_t size, size_t nmemb, FILE *restrict stream);
size_t fwrite(const void *restrict ptr, size_t size, size_t nmemb, FILE *restrict stream);

/* Formatted I/O */
int fprintf(FILE *restrict stream, const char *restrict format, ...);
int vfprintf(FILE *restrict stream, const char *restrict format, va_list ap);
int fscanf(FILE *restrict stream, const char *restrict format, ...);
int vfscanf(FILE *stream, const char *format, va_list ap);
int scanf(const char *restrict format, ...);
int vscanf(const char *format, va_list ap);

/* File positioning */
int fseek(FILE *stream, long offset, int whence);
long ftell(FILE *stream);
void rewind(FILE *stream);
int fgetpos(FILE *restrict stream, fpos_t *restrict pos);
int fsetpos(FILE *stream, const fpos_t *pos);

/* File status */
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);
/* fileno(stream): a macro (below), no function */

/* Temporary files */
FILE *tmpfile(void);
char *tmpnam(char *str);
/* on the disk drive (unit 8): 0, else -1 and errno (ENOENT, EEXIST, EACCES, EIO, EINVAL; #763) */
int remove(const char *filename);
int rename(const char *oldname, const char *newname);

/* Buffer control */
int setvbuf(FILE *restrict stream, char *restrict buffer, int mode, size_t size);
void setbuf(FILE *restrict stream, char *restrict buffer);

/* ============================================================================
 * COMMODORE FILE HANDLE I/O (Unix-style, lightweight)
 * ============================================================================
 *
 * Lower-level file handle operations that directly map to Commodore
 * file operations. More efficient for embedded systems with limited
 * resources. Can be used alongside FILE operations.
 */

typedef signed int fd_t;             /* File descriptor (logical file number 3-14; -1 = error) */

/* Standard file descriptors */
#define STDIN_FILENO    0            /* Standard input (keyboard/serial) */
#define STDOUT_FILENO   1            /* Standard output (screen) */
#define STDERR_FILENO   2            /* Standard error (screen) */

/* Device types for file operations */
#define CBM_DEVICE_DISK     8        /* 1541/1571/1581 disk drive */
#define CBM_DEVICE_TAPE     1        /* Cassette tape */
#define CBM_DEVICE_SERIAL   0        /* Serial/Network (future) */
#define CBM_DEVICE_KERNAL   255      /* Use KERNAL routines */

/* File access modes (for open) */
#define O_RDONLY    0x00             /* Read only */
#define O_WRONLY    0x01             /* Write only */
#define O_RDWR      0x02             /* Read and write */
#define O_CREAT     0x04             /* Create if doesn't exist */
#define O_TRUNC     0x08             /* Truncate to zero length */
#define O_APPEND    0x10             /* Append mode */
#define O_BINARY    0x20             /* Binary mode */

/* File types (Commodore): the directory entry's type byte of a closed file
 * (cbm_readdir) */
#define CBM_T_DEL   0x80             /* Deleted */
#define CBM_T_SEQ   0x81             /* Sequential file */
#define CBM_T_PRG   0x82             /* Program file */
#define CBM_T_USR   0x83             /* User file */
#define CBM_T_REL   0x84             /* Relative file */
#define CBM_T_CBM   0x85             /* 1581 partition */
#define CBM_T_DIR   0x86             /* Subdirectory (CMD native partitions) */

/* File type masks and flags (directory entry byte 18) */
#define CBM_FILE_TYPE_MASK  0x0F     /* Mask for file type in lower nibble */
#define CBM_FILE_CLOSED     0x80     /* Bit 7: File closed properly (1=closed) */
#define CBM_FILE_LOCKED     0x40     /* Bit 6: File locked (1=locked) */
#define CBM_FILE_SPLAT      0x20     /* Bit 5: Splat/Scratched (1=marked for delete) */
#define CBM_FILE_NEWFILE    0x10     /* Bit 4: New file entry indicator (future use) */

/* File handle operations */
fd_t cbm_open(unsigned char device, const __petscii char *filename, unsigned char type);
__fastcall__ fd_t cbm_open_ext(unsigned char device, const char *filename, unsigned char type, unsigned char secondary);
__fastcall__ signed int cbm_close(fd_t fd);
/* The drive's status number (its command channel 15): 0 OK, 1 files
 * scratched, >= 20 an error (62 file not found, 63 file exists, ...); -1 if
 * the channel can't be opened */
__fastcall__ int cbm_drive_status(unsigned char device);
__fastcall__ signed int cbm_read(fd_t fd, void *buffer, unsigned int length);
__fastcall__ signed int cbm_write(fd_t fd, const void *buffer, unsigned int length);
int cbm_seek(fd_t fd, unsigned long position);
unsigned long cbm_tell(fd_t fd);
int cbm_eof(fd_t fd);
int cbm_status(fd_t fd);

/* Directory operations */
int cbm_opendir(unsigned char device);
int cbm_readdir(fd_t fd, char *filename, unsigned char *type, unsigned int *size);
int cbm_closedir(fd_t fd);

/* Directory entry flag helpers */
const char *cbm_dir_type_name(unsigned char type);      /* Get type name (handles flags) */
unsigned char cbm_dir_get_type(unsigned char type);     /* Extract pure type code */
int cbm_dir_is_locked(unsigned char type);              /* Check locked bit */
int cbm_dir_is_scratched(unsigned char type);           /* Check scratched/splat bit */
int cbm_dir_is_closed(unsigned char type);              /* Check closed bit */

/* Device operations */
/* DOS commands on the command channel: 0, or -1 (cbm_delete: -1 also when nothing was scratched) */
int cbm_format(unsigned char device, const char *name, const char *id);
int cbm_delete(unsigned char device, const char *filename);
int cbm_rename(unsigned char device, const char *old_name, const char *new_name);

/* REL (Relative) file operations — random-access record files */
int cbm_rel_open(unsigned char device, const char *filename,
                 unsigned char record_size, int mode);
int cbm_rel_read(int handle, unsigned int record_num, void *buffer, unsigned int size);
int cbm_rel_write(int handle, unsigned int record_num, const void *buffer, unsigned int size);
int cbm_rel_position(int handle, unsigned int record_num);
unsigned int cbm_rel_tell(int handle);
unsigned int cbm_rel_size(int handle);
int cbm_rel_close(int handle);
unsigned char cbm_rel_record_size(int handle);
int cbm_rel_is_open(int handle);

/* Phase 4d: Extended Record Operations */
int cbm_rel_append(int handle, const void *buffer, unsigned int size);
int cbm_rel_delete(int handle, unsigned int record_num);
int cbm_rel_truncate(int handle, unsigned int num_records);   /* copies the records kept: needs room on the disk (#764) */
int cbm_rel_update(int handle, unsigned int record_num, const void *buffer, unsigned int size);

#define CBM_REL_READ    0               /* Open for reading */
#define CBM_REL_WRITE   1               /* Open for writing */

/* Phase 4d: Record deletion marker */
#define CBM_REL_DELETED 0xFF            /* The DOS's empty record ($FF alone): a deleted one reads as 0 bytes */

/* Phase 4e: Error codes and recovery */
#define CBM_REL_ERR_NONE        0       /* No error */
#define CBM_REL_ERR_DEVICE      1       /* Device not present */
#define CBM_REL_ERR_NOTFOUND    2       /* File not found */
#define CBM_REL_ERR_FILEOPEN    3       /* File already open */
#define CBM_REL_ERR_DISKFULL    4       /* Disk full */
#define CBM_REL_ERR_WPROT       5       /* Write protected */
#define CBM_REL_ERR_CORRUPT     6       /* Data corruption detected */
#define CBM_REL_ERR_TIMEOUT     7       /* Operation timeout */
#define CBM_REL_ERR_INVALID     8       /* Invalid parameter */
#define CBM_REL_ERR_UNKNOWN     255     /* Unknown error */

int cbm_rel_lasterror(int handle);
const char *cbm_rel_strerror(int error);

/* Low-level Commodore KERNAL calls (advanced) */
unsigned char cbm_k_chkin(unsigned char fd);      /* Redirect input */
unsigned char cbm_k_chkout(unsigned char fd);     /* Redirect output */
unsigned char cbm_k_clrchn(void);                 /* Clear channels */
unsigned char cbm_k_readst(void);                 /* Read status byte */
unsigned char cbm_k_setlfs(unsigned char fd, unsigned char device, unsigned char secondary);
unsigned char cbm_k_setnam(const char *filename); /* Set filename */
unsigned char cbm_k_open(void);                   /* Open file */
unsigned char cbm_k_close(unsigned char fd);      /* Close file */
unsigned char cbm_k_chrin(void);                  /* Read a byte from the input channel */
void cbm_k_chrout(unsigned char c);               /* Write a byte to the output channel */

/* ============================================================================
 * CONVENIENCE MACROS
 * ============================================================================ */

/* Convert between FILE* and file descriptor */
#define fileno(stream)      ((stream)->handle)
#define fdopen(fd, mode)    ((FILE *)(fd))  /* Simple cast for advanced use */
