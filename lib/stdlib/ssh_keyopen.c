/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyopen.c — a key file opened for <ssh.h>'s ssh_key_load and
 * ssh_key_save (#938): "@0:file,s,w" or "0:file,s,r" (cc45's lower case:
 * the DOS's letters) on device; its fd, or -1 (errno EIO, ENOENT, EINVAL
 * for a name over 30 characters) */
#include <errno.h>
#include <string.h>
#include "ssh_keyint.h"

fd_t __ssh_key_open(const char *file, unsigned char device, unsigned char write) {
    static char name[40];
    fd_t fd;
    int st;
    unsigned int n = strlen(file);
    if (n > 30) {
        errno = EINVAL;
        return -1;
    }
    strcpy(name, write ? "@0:" : "0:");
    strcat(name, file);
    strcat(name, write ? ",s,w" : ",s,r");
    fd = cbm_open_ext(device, name, CBM_T_SEQ, 0xFF);
    if (fd < 0) {
        errno = EIO;
        return -1;
    }
    st = cbm_drive_status(device);
    if (st >= 20) {
        cbm_close(fd);
        errno = st == 62 ? ENOENT : EIO;
        return -1;
    }
    return fd;
}
