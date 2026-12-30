/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* c64u_dos.c — files on a C64 Ultimate's storage through its Command
 * Interface's DOS target (#1241; <c64u.h>'s udos_*)
 *
 * The DOS target (1541u-documentation uci/dos_target; the firmware's
 * dos.cc): $02 OPEN_FILE (the FatFs mode bits, the name), $03 CLOSE_FILE,
 * $04 READ_DATA (a length: the bytes, in 512-byte parts), $05 WRITE_DATA (2
 * bytes the firmware skips, then the data), $06 FILE_SEEK (4 bytes), $07
 * FILE_INFO / $08 FILE_STAT (size 4, date 2, time 2, extension 3, attribute,
 * name), $09 DELETE_FILE, $0A RENAME_FILE (old 0 new), $11 CHANGE_DIR, $12
 * GET_PATH, $13 OPEN_DIR, $14 READ_DIR (one part an entry: its attribute,
 * then its name), $16 CREATE_DIR. One file is open at a time (a second
 * udos_open closes the first). Success is "00,OK" (or nothing, on a data
 * part); failures are FatFs's text ("FILE DOESN'T EXIST") or "8x,...".
 */
#ifdef __C64__
#include <c64u.h>
#include <errno.h>
#include <string.h>

#define UCTRL (*(volatile unsigned char *)0xDF1C)
#define UCMD  (*(volatile unsigned char *)0xDF1D)
#define URESP (*(volatile unsigned char *)0xDF1E)
#define USTAT (*(volatile unsigned char *)0xDF1F)

#define CHUNK 240                        /* WRITE_DATA's data a command (a command is 255 bytes at most) */

static char status[40];
static unsigned char cmd[4 + CHUNK];

const char *udos_status(void) { return status; }

/* the status a failure? errno set from its text */
static unsigned char failed(void) {
    if (!status[0] || (status[0] == '0' && status[1] == '0')) return 0;
    if (strstr(status, a"DOESN'T EXIST") || strstr(status, a"NOT FOUND") || strstr(status, a"NO SUCH"))
        errno = ENOENT;
    else if (strstr(status, a"EXISTS")) errno = EEXIST;
    else if (strstr(status, a"DENIED") || strstr(status, a"PROTECTED")) errno = EACCES;
    else if (strstr(status, a"FULL")) errno = ENOSPC;
    else errno = EIO;
    return 1;
}

/* cmd[0..len) to the DOS target: the reply's length, -1 on a failure (errno) */
static signed int run(unsigned char len, void *resp, unsigned int max) {
    signed int n;
    cmd[0] = UCI_DOS1;
    n = uci_command(cmd, len, resp, max, status, sizeof status);
    if (n < 0) {
        errno = EIO;
        if (!status[0]) strcpy(status, a"NO COMMAND INTERFACE");
        return -1;
    }
    return failed() ? -1 : n;
}

/* the command byte and a name after it (ASCII, cut to 200 characters): the command's length */
static unsigned char named(unsigned char op, unsigned char at, const char *name) {
    unsigned char n = 0;
    cmd[1] = op;
    while (name[n] && n < 200) { cmd[at + n] = (unsigned char)name[n]; ++n; }
    return (unsigned char)(at + n);
}

signed int udos_open(const char *name, unsigned char mode) {
    unsigned char len = named(0x02, 3, name);
    cmd[2] = mode;
    return run(len, 0, 0) < 0 ? -1 : 0;
}

signed int udos_close(void) {
    cmd[1] = 0x03;
    return run(2, 0, 0) < 0 ? -1 : 0;
}

signed int udos_read(void *buf, unsigned int len) {
    cmd[1] = 0x04;
    cmd[2] = (unsigned char)len;
    cmd[3] = (unsigned char)(len >> 8);
    return run(4, buf, len);
}

signed int udos_write(const void *buf, unsigned int len) {
    const unsigned char *p = (const unsigned char *)buf;
    unsigned int done = 0, n;
    cmd[1] = 0x05;
    cmd[2] = cmd[3] = 0;
    while (done < len) {
        n = len - done;
        if (n > CHUNK) n = CHUNK;
        memcpy(cmd + 4, p + done, n);
        if (run((unsigned char)(4 + n), 0, 0) < 0) return done ? (signed int)done : -1;
        done += n;
    }
    return (signed int)done;
}

signed int udos_seek(unsigned long pos) {
    cmd[1] = 0x06;
    memcpy(cmd + 2, &pos, 4);
    return run(6, 0, 0) < 0 ? -1 : 0;
}

static signed int info(unsigned char len, udos_info_t *out) {
    unsigned char b[12 + 64];
    signed int n = run(len, b, sizeof b - 1);
    if (n < 12) {
        if (n >= 0) errno = EIO;
        return -1;
    }
    memcpy(&out->size, b, 4);
    out->date = b[4] | (b[5] << 8);
    out->time = b[6] | (b[7] << 8);
    out->attr = b[11];
    n -= 12;
    memcpy(out->name, b + 12, (unsigned int)n);
    out->name[n] = 0;
    return 0;
}

signed int udos_fstat(udos_info_t *out) {
    cmd[1] = 0x07;
    return info(2, out);
}

signed int udos_stat(const char *name, udos_info_t *out) {
    /* the firmware reads the name up to a 0 it does not put there itself (3.14) */
    unsigned char len = named(0x08, 2, name);
    cmd[len++] = 0;
    return info(len, out);
}

signed int udos_remove(const char *name) {
    return run(named(0x09, 2, name), 0, 0) < 0 ? -1 : 0;
}

signed int udos_rename(const char *from, const char *to) {
    unsigned char len = named(0x0A, 2, from), n = 0;
    cmd[len++] = 0;
    while (to[n] && len < sizeof cmd - 1 && n < 200) cmd[len++] = (unsigned char)to[n++];
    return run(len, 0, 0) < 0 ? -1 : 0;
}

signed int udos_mkdir(const char *name) {
    return run(named(0x16, 2, name), 0, 0) < 0 ? -1 : 0;
}

signed int udos_chdir(const char *path) {
    return run(named(0x11, 2, path), 0, 0) < 0 ? -1 : 0;
}

signed int udos_getcwd(char *buf, unsigned int max) {
    signed int n;
    if (!max) return -1;
    cmd[1] = 0x12;
    n = run(2, buf, max - 1);
    buf[n < 0 ? 0 : n] = 0;
    return n;
}

/* READ_DIR's entries one part at a time (uci_command joins parts) */
signed int udos_dir(udos_dir_fn fn, void *ctx) {
    char name[64];
    unsigned char st, b, attr, n, s;
    signed int count = 0;
    cmd[1] = 0x13;                       /* OPEN_DIR */
    if (run(2, 0, 0) < 0) return -1;
    if (status[0] == '0' && status[1] == '1') return 0;   /* "01,DIRECTORY EMPTY" */
    if (UCTRL & 0x30) {
        UCTRL = 0x04;
        while (UCTRL & 0x30) {}
    }
    if (UCTRL & 0x08) UCTRL = 0x08;
    UCMD = UCI_DOS1;
    UCMD = 0x14;                         /* READ_DIR */
    UCTRL = 0x01;
    for (;;) {
        do st = UCTRL; while ((st & 0x30) == 0x10);
        if (st & 0x08) {
            UCTRL = 0x08;
            errno = EIO;
            return -1;
        }
        if (!(st & 0x20)) break;
        n = 0;
        attr = 0;
        if (UCTRL & 0x80) attr = URESP;
        while (UCTRL & 0x80) {
            b = URESP;
            if (n < sizeof name - 1) name[n++] = (char)b;
        }
        name[n] = 0;
        s = 0;
        while (UCTRL & 0x40) {
            b = USTAT;
            if (s + 1 < sizeof status) status[s++] = (char)b;
        }
        status[s] = 0;
        UCTRL = 0x02;
        if (n || attr) {
            ++count;
            if (fn) fn(ctx, attr, name);
        }
        if ((st & 0x30) != 0x30) break;
    }
    return count;
}
#endif
