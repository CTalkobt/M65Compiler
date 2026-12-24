/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* cbm_seek.c — cbm_seek, and what it needs to reopen a file: its device,
 * secondary address and name, kept by stdio_cbm.c's open through
 * __lfn_keep (a weak no-op there, so a program without cbm_seek keeps
 * none: 390 bytes of BSS) */

/* Written for standard C signedness (int results compared with < 0) */
#pragma cc45 signed_default

#include <string.h>
#include <stdio.h>

extern unsigned char cbm_k_setnam(const char *filename);
extern unsigned char cbm_k_setlfs(unsigned char fd, unsigned char device, unsigned char secondary);
extern unsigned char cbm_k_open(void);
extern unsigned char cbm_k_close(unsigned char fd);
unsigned char __lfn_used_get(unsigned char fd);
void __lfn_used_clear(unsigned char fd);
extern unsigned char __lfn_eof[15];
extern unsigned long __lfn_pos[15];
extern unsigned char __lfn_wrote[15];

/* a name that does not fit can't be reopened */
#define LFN_NAME_MAX 24
static unsigned char lfn_dev[15];
static unsigned char lfn_sa[15];
static char lfn_name[15][LFN_NAME_MAX];

void __lfn_keep(unsigned char fd, const char *filename, unsigned char device, unsigned char sa) {
    lfn_dev[fd] = device;
    lfn_sa[fd] = sa;
    if (strlen(filename) < LFN_NAME_MAX) strcpy(lfn_name[fd], filename);
    else lfn_name[fd][0] = 0;
}

/**
 * cbm_seek - Move a file opened for reading to byte position
 *
 * Forward by reading, backward by reopening the file (same device,
 * secondary address and name) and reading from the start. A file that was
 * written can only stay where it is. Returns 0, or -1 when the position
 * can't be reached (past the end: the file is then at its end).
 */
int cbm_seek(fd_t fd, unsigned long position) {
    unsigned char c;
    if (fd < 3 || fd > 14 || !__lfn_used_get((unsigned char)fd)) {
        return -1;
    }
    if (position == __lfn_pos[fd]) return 0;
    if (__lfn_wrote[fd]) return -1;
    if (position < __lfn_pos[fd]) {
        if (!lfn_name[fd][0]) return -1;
        cbm_k_close((unsigned char)fd);
        cbm_k_setnam(lfn_name[fd]);
        cbm_k_setlfs((unsigned char)fd, lfn_dev[fd], lfn_sa[fd]);
        if (cbm_k_open() != 0) {
            __lfn_used_clear((unsigned char)fd);
            return -1;
        }
        __lfn_pos[fd] = 0;
        __lfn_eof[fd] = 0;
    }
    while (__lfn_pos[fd] < position) {
        if (cbm_read(fd, &c, 1) != 1) return -1;
    }
    return 0;
}

