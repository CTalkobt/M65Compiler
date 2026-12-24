/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* stdio_file.c — FILE I/O implementation for MEGA65 C Compiler
 *
 * Core FILE operations: fopen, fclose, freopen, fflush
 * Phase 1 of FILE I/O implementation
 */

/* Written for standard C signedness (int results compared with < 0) */
#pragma cc45 signed_default

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* ============================================================================
 * STATIC STATE
 * ============================================================================ */

/* Static buffer for stdin/stdout/stderr */
static unsigned char _stdin_buf[BUFSIZ];
static unsigned char _stdout_buf[BUFSIZ];
static unsigned char _stderr_buf[BUFSIZ];

/* Standard file pointers - allocated as globals */
FILE _stdin_file = {
    .handle = STDIN_FILENO,
    .mode = _IOREAD,
    .flags = _IOREAD,
    .position = 0,
    .file_size = 0,
    .buffer = _stdin_buf,
    .buf_size = BUFSIZ,
    .buf_pos = 0,
    .buf_len = 0,
    .backend = CBM_DEVICE_KERNAL
};

FILE _stdout_file = {
    .handle = STDOUT_FILENO,
    .mode = _IOWRITE,
    .flags = _IOWRITE,
    .position = 0,
    .file_size = 0,
    .buffer = _stdout_buf,
    .buf_size = BUFSIZ,
    .buf_pos = 0,
    .buf_len = 0,
    .backend = CBM_DEVICE_KERNAL
};

FILE _stderr_file = {
    .handle = STDERR_FILENO,
    .mode = _IOWRITE,
    .flags = _IOWRITE,
    .position = 0,
    .file_size = 0,
    .buffer = _stderr_buf,
    .buf_size = BUFSIZ,
    .buf_pos = 0,
    .buf_len = 0,
    .backend = CBM_DEVICE_KERNAL
};

FILE *stdin = &_stdin_file;
FILE *stdout = &_stdout_file;
FILE *stderr = &_stderr_file;

/* The open streams (fopen / fclose: lib/stdlib_asm/stdio_open.s45) */
FILE *__stdio_files[FOPEN_MAX] = {
    &_stdin_file, &_stdout_file, &_stderr_file,
    NULL, NULL, NULL, NULL, NULL
};

/* ============================================================================
 * INTERNAL HELPERS
 * ============================================================================ */

/**
 * Parse mode string and set FILE flags
 * Returns flags on success, 0 on error
 */
/* lib/stdlib_asm/cbm_parse_mode.s45 */
__fastcall__ unsigned char __cbm_parse_mode(const char *mode, unsigned char *cbm_type);
#define _parse_mode __cbm_parse_mode

/* Forward declarations from stdio_cbm.c */
extern __fastcall__ fd_t cbm_open_ext(unsigned char device, const char *filename, unsigned char type, unsigned char secondary);
__fastcall__ int cbm_drive_status(unsigned char device);
/* lib/stdlib_asm/cbm_dos_name.s45 */
__fastcall__ void __cbm_dos_name(char *dst, const char *name, unsigned char flags, unsigned char cbm_type);
extern __fastcall__ int cbm_read(fd_t fd, void *buffer, unsigned int length);
extern __fastcall__ int cbm_write(fd_t fd, const void *buffer, unsigned int length);
extern __fastcall__ int cbm_close(fd_t fd);

/* _kernal_open, _flush_write_buffer, _fill_read_buffer, fopen, fclose and
 * the stream helpers below: lib/stdlib_asm/stdio_open.s45 */
__fastcall__ int _kernal_open(const char *filename, unsigned char cbm_type, unsigned char flags);
__fastcall__ int _flush_write_buffer(FILE *stream);
__fastcall__ int _fill_read_buffer(FILE *stream);
__fastcall__ int __stdio_open_stream(FILE *fp, const char *filename, const char *mode);
__fastcall__ int __stdio_close_stream(FILE *fp);
__fastcall__ void __stdio_free_stream(FILE *fp);

/* ============================================================================
 * PUBLIC API
 * ============================================================================ */

/* the positioned '+' stream (stdio_update.c, linked by fseek; else
 * stdio_upd_weak.c's) */
__fastcall__ int __stdio_upd_overwrite(FILE *fp);
int __stdio_upd_flush(FILE *fp);
__fastcall__ int __stdio_upd_close(FILE *fp);

/* A '+' stream's channel switched for reading (want _UPD_READ) or writing
 * (_UPD_WRITE; FILE.upd_chan in <stdio.h>). 0, or -1: a read at the end
 * (EOF), an error. "r+" writing before its reads reached the end overwrites:
 * the stream positioned (__stdio_upd_overwrite; ESPIPE without fseek). */
__fastcall__ int __stdio_upd_seq(FILE *fp, unsigned char want) {
    unsigned char c = fp->upd_chan;
    int h;
    if (c == want) return 0;
    if (want == _UPD_READ) {
        if (c == _UPD_WRITE) {          /* written: the end, until fseek */
            if (_flush_write_buffer(fp) < 0) return -1;
            cbm_close(fp->handle);
            fp->upd_chan = _UPD_END;
        }
        fp->flags |= _IOEOF;
        return -1;
    }
    if (c == _UPD_READ) {
        if (!(fp->flags & (_IOAPPEND | _IOEOF))) {
            if (fp->buf_pos >= fp->buf_len) _fill_read_buffer(fp);
            if (fp->buf_pos < fp->buf_len) return __stdio_upd_overwrite(fp);
        }
        cbm_close(fp->handle);
    }
    h = _kernal_open(fp->name, fp->cbm_type, c == _UPD_NEW ? _IOWRITE | _IOTRUNC : _IOWRITE | _IOAPPEND);
    if (h < 0) {
        fp->upd_chan = c == _UPD_NEW ? _UPD_NEW : _UPD_END;
        fp->flags |= _IOERR;
        return -1;
    }
    fp->handle = (unsigned char)h;
    fp->upd_chan = _UPD_WRITE;
    fp->buf_pos = fp->buf_len = 0;
    return 0;
}

/**
 * freopen - Reopen a file
 */
FILE *freopen(const char *filename, const char *mode, FILE *stream) {
    if (!stream || !filename || !mode) {
        return NULL;
    }

    /* Close existing file (writing out what is still buffered) */
    if (stream != stdin && stream != stdout && stream != stderr) {
        __stdio_close_stream(stream);
    }

    if (__stdio_open_stream(stream, filename, mode) < 0) {
        __stdio_free_stream(stream);
        return NULL;
    }
    return stream;
}

/**
 * fflush - Flush stream buffer
 */
#pragma cc45 recurse     /* (fflush(NULL) calls itself for each open stream) */
int fflush(FILE *stream) {
    if (!stream) {
        /* Flush all open files */
        for (int i = 0; i < FOPEN_MAX; i++) {
            if (__stdio_files[i] && (__stdio_files[i]->flags & _IOWRITE)) {
                if (fflush(__stdio_files[i]) < 0) {
                    return EOF;
                }
            }
        }
        return 0;
    }

    /* Flush specific stream */
    if (stream->backend == _IOBACKEND_UPDATE) {
        return __stdio_upd_flush(stream);
    }
    if (stream->flags & _IOWRITE) {
        return _flush_write_buffer(stream);
    }

    return 0;
}

/* ============================================================================
 * STATUS FUNCTIONS
 * ============================================================================ */

/**
 * feof - Test end-of-file indicator
 */
int feof(FILE *stream) {
    if (!stream) return 0;
    return (stream->flags & _IOEOF) != 0;
}

/**
 * ferror - Test error indicator
 */
int ferror(FILE *stream) {
    if (!stream) return 0;
    return (stream->flags & _IOERR) != 0;
}

/**
 * clearerr - Clear error and EOF indicators
 */
void clearerr(FILE *stream) {
    if (!stream) return;
    stream->flags &= ~(_IOEOF | _IOERR);
}

/**
 * setvbuf - Set a stream's buffering (before its first read or write)
 *
 * _IONBF: every character goes to the file at once (a 1-byte buffer); _IOFBF
 * and _IOLBF: buffer (size bytes; NULL allocates it), text streams written
 * out at each newline either way. Returns 0, or -1 (an invalid mode, I/O
 * already done, no memory). A positioned '+' stream (fseek: its blocks)
 * keeps its 256-byte buffer: 0.
 */
int setvbuf(FILE *stream, char *buffer, int mode, size_t size) {
    if (!stream || mode < _IOFBF || mode > _IONBF) return -1;
    if (stream->backend == _IOBACKEND_UPDATE) return 0;
    if (stream->buf_len || stream->buf_pos || stream->position) return -1;
    if (mode == _IONBF) {
        if (!stream->buffer) return -1;
        stream->buf_size = 1;
        return 0;
    }
    if (size == 0) size = BUFSIZ;
    if (!buffer) {
        if ((stream->flags & _IOMYBUF) && stream->buffer && size <= stream->buf_size) {
            stream->buf_size = size;
            return 0;
        }
        buffer = (char *)malloc(size);
        if (!buffer) return -1;
        if ((stream->flags & _IOMYBUF) && stream->buffer) free(stream->buffer);
        stream->flags |= _IOMYBUF;
    } else {
        if ((stream->flags & _IOMYBUF) && stream->buffer) free(stream->buffer);
        stream->flags &= ~_IOMYBUF;
    }
    stream->buffer = (unsigned char *)buffer;
    stream->buf_size = size;
    return 0;
}

/**
 * setbuf - setvbuf(stream, buffer, buffer ? _IOFBF : _IONBF, BUFSIZ)
 */
void setbuf(FILE *stream, char *buffer) {
    setvbuf(stream, buffer, buffer ? _IOFBF : _IONBF, BUFSIZ);
}

/* tmpfile: tmpfile.c (a "w+b" file on the disk, scratched by fclose) */

/**
 * tmpnam - A file name ("TMP0000" to "TMP9999") that no file on the disk
 * has, in s (L_tmpnam bytes) or a static buffer. NULL when all are taken.
 */
char *tmpnam(char *s) {
    static char buf[L_tmpnam];
    static unsigned int next;
    unsigned int tries;
    int saved = errno;
    if (!s) s = buf;
    for (tries = 0; tries < TMP_MAX; tries++) {
        unsigned int n = next;
        FILE *fp;
        next = (next + 1) % TMP_MAX;
        s[0] = 'T'; s[1] = 'M'; s[2] = 'P';
        s[3] = (char)('0' + n / 1000); s[4] = (char)('0' + n / 100 % 10);
        s[5] = (char)('0' + n / 10 % 10); s[6] = (char)('0' + n % 10); s[7] = 0;
        fp = fopen(s, "r");
        if (!fp) { errno = saved; return s; }
        fclose(fp);
    }
    errno = saved;
    return NULL;
}

