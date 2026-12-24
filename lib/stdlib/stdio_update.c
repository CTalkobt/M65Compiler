/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* stdio_update.c — positioned I/O on a '+' stream ("r+", "w+", "a+"):
 * fseek anywhere, reads and overwrites in place, on the disk block by block
 *
 * Linked by fseek (and so rewind / fsetpos), which calls __stdio_upd_enter:
 * a program that never positions a stream does not carry it (its '+'
 * streams are sequential: stdio_file.c). The hooks fgetc, fputc and the
 * like call (__stdio_upd_*) are stdio_upd_weak.c's otherwise.
 *
 * A Commodore sequential file can be open for reading or for writing, never
 * both, and the DOS cannot overwrite bytes in the middle of one. So once
 * positioned the stream works on the file's blocks through a direct-access
 * channel ("#"):
 *   - the file's first block is found in the directory (40/3 on a 1581 /
 *     D81, 18/1 on a 1541 / 1571; the disk's root directory) and its chain
 *     followed once for its length (each block links to the next in bytes
 *     0-1 and holds 254 bytes; the last has track 0 and its last byte's
 *     index);
 *   - reading and writing inside the file go through one block in memory:
 *     "U1" reads it, "B-P" points the drive's buffer at its start, its 256
 *     bytes written, "U2" writes it back (when changed; before another block
 *     is read, and by fflush / fclose); a byte at position p is in block
 *     p / 254 (followed from the one held, or from the first) at 2 + p % 254;
 *   - what is written at or past the end ("a+": every write) gathers in a
 *     254-byte buffer and goes to the disk through a channel kept open while
 *     the writes go on at the end: "@0:NAME,S,W" for a file not on the disk
 *     yet, else "0:NAME,S,A" (the DOS allocates the blocks and keeps the
 *     BAM); it is closed before a block is read, and by fclose. A gap left by
 *     an fseek past the end is zeros. (ROM V920413's DOS cannot append to a
 *     file of two blocks or more: 71, DIR ERROR, the file left open. A file
 *     written in one go uses no append; see <stdio.h>.)
 */

/* Written for standard C signedness (int results compared with < 0) */
#pragma cc45 signed_default

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

extern unsigned char cbm_k_chkin(unsigned char fd);
extern unsigned char cbm_k_chkout(unsigned char fd);
extern unsigned char cbm_k_clrchn(void);
extern unsigned char cbm_k_chrin(void);
extern void cbm_k_chrout(unsigned char c);
int __cbm_dos_cmd(unsigned char device, const char *cmd, unsigned char *count);
__fastcall__ int _kernal_open(const char *filename, unsigned char cbm_type, unsigned char flags);
__fastcall__ int _flush_write_buffer(FILE *stream);

#define DEV CBM_DEVICE_DISK
#define NONE 0xFFFF                     /* upd_blk: no block held */

/* "U1 ch 0 t s", "B-P ch 0": the command and its numbers (2 or 4) */
static char cmd[24];
static void put_num(unsigned char *at, unsigned char v) {
    if (v >= 100) cmd[(*at)++] = (char)('0' + v / 100);
    if (v >= 10) cmd[(*at)++] = (char)('0' + v / 10 % 10);
    cmd[(*at)++] = (char)('0' + v % 10);
}
static int dos(const char *what, unsigned char ch, unsigned char a, unsigned char b, unsigned char c, unsigned char n) {
    unsigned char at = 0;
    while (*what) cmd[at++] = *what++;
    cmd[at++] = ' ';
    put_num(&at, ch);
    cmd[at++] = ' ';
    put_num(&at, a);
    if (n > 2) {
        cmd[at++] = ' ';
        put_num(&at, b);
        cmd[at++] = ' ';
        put_num(&at, c);
    }
    cmd[at] = 0;
    return __cbm_dos_cmd(DEV, cmd, 0);
}

/* block t/s into buf: 0, or -1 */
static int read_block(unsigned char ch, unsigned char t, unsigned char s, unsigned char *buf) {
    unsigned int i;
    if (dos("u1", ch, 0, t, s, 4) != 0) return -1;
    if (cbm_k_chkin(ch)) { cbm_k_clrchn(); return -1; }
    for (i = 0; i < 256; i++) buf[i] = cbm_k_chrin();
    cbm_k_clrchn();
    return 0;
}

/* buf to block t/s: 0, or -1 */
static int write_block(unsigned char ch, unsigned char t, unsigned char s, const unsigned char *buf) {
    unsigned int i;
    if (dos("b-p", ch, 0, 0, 0, 2) != 0) return -1;         /* the buffer pointer to byte 0 */
    if (cbm_k_chkout(ch)) { cbm_k_clrchn(); return -1; }
    for (i = 0; i < 256; i++) cbm_k_chrout(buf[i]);
    cbm_k_clrchn();
    return dos("u2", ch, 0, t, s, 4) == 0 ? 0 : -1;
}

/* the block held written back if changed */
static int write_back(FILE *fp) {
    if (!fp->upd_dirty) return 0;
    fp->upd_dirty = 0;
    return write_block(fp->handle, fp->upd_t, fp->upd_s, fp->buffer);
}

/* the name (after a drive's "0:", to a ',') against a directory entry's 16 */
static unsigned char same_name(const char *n, const unsigned char *e) {
    const char *c = strchr(n, ':');
    unsigned char i;
    if (c) n = c + 1;
    for (i = 0; i < 16; i++) {
        char ch = *n;
        if (!ch || ch == ',') return e[i] == 0xA0;
        if ((unsigned char)ch != e[i]) return 0;
        n++;
    }
    return !*n || *n == ',';
}

/* the file's first block from the directory: 0, or -1 */
static int find(FILE *fp) {
    unsigned char t, s, i, *b = fp->buffer;
    fp->upd_blk = NONE;
    if (read_block(fp->handle, 40, 0, b) == 0 && b[2] == 0x44) {    /* 1581 / D81: DOS version 'D' */
        t = 40;
        s = 3;
    } else if (read_block(fp->handle, 18, 0, b) == 0) {             /* 1541 / 1571 */
        t = 18;
        s = 1;
    } else {
        return -1;
    }
    while (t) {
        if (read_block(fp->handle, t, s, b) < 0) return -1;
        for (i = 0; i < 8; i++) {
            unsigned char *e = b + i * 32;
            if ((e[2] & 0x80) && (e[2] & 7) && (e[2] & 7) != 4 && same_name(fp->name, e + 5)) {
                fp->upd_t0 = e[3];
                fp->upd_s0 = e[4];
                return 0;
            }
        }
        t = b[0];
        s = b[1];
    }
    return -1;
}

/* the channel at the end opened: "@0:NAME,S,W" for a file not on the disk
 * yet, else "0:NAME,S,A" */
static int open_end(FILE *fp) {
    int h;
    if (fp->upd_wch) return 0;
    if (write_back(fp) < 0) return -1;
    h = _kernal_open(fp->name, fp->cbm_type, fp->upd_t0 ? _IOWRITE | _IOAPPEND : _IOWRITE | _IOTRUNC);
    if (h < 0) {
        fp->flags |= _IOERR;
        return -1;
    }
    fp->upd_wch = (unsigned char)h;
    return 0;
}

/* the gathered bytes written and the channel at the end closed (the file
 * complete on the disk, found if it is new) */
static int end_close(FILE *fp) {
    int r = 0;
    if (fp->upd_napp && open_end(fp) < 0) return -1;
    if (fp->upd_napp) {
        if (cbm_write(fp->upd_wch, fp->upd_app, fp->upd_napp) != fp->upd_napp) r = -1;
        fp->file_size += fp->upd_napp;
        fp->upd_napp = 0;
    }
    if (fp->upd_wch) {
        cbm_close(fp->upd_wch);
        fp->upd_wch = 0;
        fp->upd_blk = NONE;                 /* (the last block has changed) */
        if (!fp->upd_t0 && find(fp) < 0) r = -1;
    }
    if (r < 0) fp->flags |= _IOERR;
    return r;
}

/* block k of the chain held (the channel at the end closed first) */
static int hold(FILE *fp, unsigned int k) {
    if (fp->upd_blk == k) return 0;
    if (fp->upd_wch && end_close(fp) < 0) return -1;
    if (write_back(fp) < 0) return -1;
    if (fp->upd_blk == NONE || k < fp->upd_blk) {   /* from the first */
        fp->upd_blk = 0;
        fp->upd_t = fp->upd_t0;
        fp->upd_s = fp->upd_s0;
        if (read_block(fp->handle, fp->upd_t, fp->upd_s, fp->buffer) < 0) goto bad;
    }
    while (fp->upd_blk < k) {                       /* forward along the links */
        if (!fp->buffer[0]) goto bad;               /* (past the last block) */
        fp->upd_t = fp->buffer[0];
        fp->upd_s = fp->buffer[1];
        if (read_block(fp->handle, fp->upd_t, fp->upd_s, fp->buffer) < 0) goto bad;
        fp->upd_blk++;
    }
    return 0;
bad:
    fp->upd_blk = NONE;
    fp->flags |= _IOERR;
    return -1;
}

/* one byte to the end: gathered, written to the channel at the end (opened
 * for it: "@0:...,S,W" for a file not on the disk yet, else ",A") */
static int append(FILE *fp, unsigned char c) {
    if (fp->upd_napp == 254) {
        if (open_end(fp) < 0) return -1;
        if (cbm_write(fp->upd_wch, fp->upd_app, 254) != 254) { fp->flags |= _IOERR; return -1; }
        fp->file_size += 254;
        fp->upd_napp = 0;
    }
    fp->upd_app[fp->upd_napp++] = c;
    return 0;
}

/* fseek's: the stream made positioned (once: its sequential channel closed,
 * the direct-access channel opened, the file found and its length taken).
 * 0, or -1 */
int __stdio_upd_enter(FILE *fp) {
    int h;
    unsigned int k;
    unsigned char was = fp->upd_chan;
    if (fp->backend == _IOBACKEND_UPDATE) return 0;
    if (was == _UPD_WRITE && _flush_write_buffer(fp) < 0) return -1;
    if (was == _UPD_READ || was == _UPD_WRITE) cbm_close(fp->handle);
    fp->upd_chan = _UPD_BLOCK;
    fp->upd_app = (unsigned char *)malloc(254);
    if (!fp->upd_app) { errno = ENOMEM; return -1; }
    if (fp->buf_size < 256) {                       /* (setvbuf's): a block's room */
        unsigned char *b = (unsigned char *)malloc(256);
        if (!b) { errno = ENOMEM; return -1; }
        if (fp->flags & _IOMYBUF) free(fp->buffer);
        fp->buffer = b;
        fp->buf_size = 256;
        fp->flags |= _IOMYBUF;
    }
    h = cbm_open_ext(DEV, "#", fp->cbm_type, 0xFF);
    if (h < 0) return -1;
    fp->handle = (unsigned char)h;
    fp->backend = _IOBACKEND_UPDATE;
    fp->upd_napp = 0;
    fp->upd_dirty = 0;
    fp->upd_wch = 0;
    fp->upd_t0 = 0;
    fp->file_size = 0;
    fp->buf_pos = fp->buf_len = 0;
    if (was == _UPD_NEW) return 0;                  /* not on the disk yet: empty */
    if (find(fp) < 0) { errno = ENOENT; fp->flags |= _IOERR; return -1; }
    for (k = 0;; k++) {                             /* the length: along the chain */
        if (hold(fp, k) < 0) return -1;
        if (!fp->buffer[0]) {
            fp->file_size += fp->buffer[1] > 1 ? fp->buffer[1] - 1 : 0;
            break;
        }
        fp->file_size += 254;
    }
    return 0;
}

/* "r+" writing before its reads reached the end: overwrites, so positioned */
__fastcall__ int __stdio_upd_overwrite(FILE *fp) {
    unsigned long p = fp->position;
    if (__stdio_upd_enter(fp) < 0) return -1;
    fp->position = p;
    return 0;
}

__fastcall__ int __stdio_upd_getc(FILE *fp) {
    unsigned long p = fp->position;
    if (fp->upd_napp || fp->upd_wch) {
        if (end_close(fp) < 0) return EOF;
    }
    if (p >= fp->file_size) {
        fp->flags |= _IOEOF;
        return EOF;
    }
    if (hold(fp, (unsigned int)(p / 254)) < 0) return EOF;
    fp->position++;
    return fp->buffer[2 + (unsigned int)(p % 254)];
}

__fastcall__ int __stdio_upd_put(FILE *fp, const unsigned char *src, unsigned int n) {
    unsigned int done;
    for (done = 0; done < n; done++) {
        unsigned long end = fp->file_size + fp->upd_napp;
        unsigned long p = (fp->flags & _IOAPPEND) ? end : fp->position;
        if (p < fp->file_size) {                    /* inside: the block */
            if (hold(fp, (unsigned int)(p / 254)) < 0) return -1;
            fp->buffer[2 + (unsigned int)(p % 254)] = src[done];
            fp->upd_dirty = 1;
        } else if (p < end) {                       /* in the gathered bytes */
            fp->upd_app[(unsigned int)(p - fp->file_size)] = src[done];
        } else {
            while (end < p) {                       /* a gap: zeros */
                if (append(fp, 0) < 0) return -1;
                end++;
            }
            if (append(fp, src[done]) < 0) return -1;
        }
        fp->position = p + 1;
    }
    return (int)n;
}

/* fflush: the block held to the disk (the gathered bytes stay for the open
 * channel; a file not on the disk yet is made) */
int __stdio_upd_flush(FILE *fp) {
    if (write_back(fp) < 0) return EOF;
    if (!fp->upd_t0 && !fp->upd_wch && end_close(fp) < 0) return EOF;
    return 0;
}

/* fclose: everything to the disk, the channels closed; a file never made
 * (nothing written) made empty, as fopen's "w+" would */
__fastcall__ int __stdio_upd_close(FILE *fp) {
    int r = write_back(fp) < 0 ? EOF : 0;
    if (end_close(fp) < 0) r = EOF;
    if (!fp->upd_t0) {
        int h = _kernal_open(fp->name, fp->cbm_type, _IOWRITE | _IOTRUNC);
        if (h >= 0) cbm_close(h);
        else r = EOF;
    }
    cbm_close(fp->handle);
    free(fp->upd_app);
    fp->upd_app = 0;
    return r;
}

/* the length, the bytes gathered included (fseek's SEEK_END) */
unsigned long __stdio_upd_size(FILE *fp) {
    return fp->file_size + fp->upd_napp;
}
