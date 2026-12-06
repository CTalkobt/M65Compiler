/* ssh_keyfile.c — <ssh.h>'s key files on a drive (#938): the private key
 * (ssh_key_format's text) and the public key's line, sequential files of
 * ASCII; read back by ssh_key_load (a key ssh-keygen made on a PC too). */
#include <errno.h>
#include <ssh.h>
#include <stdio.h>
#include <string.h>

/* the text of a key file: ssh_key_format's longest (a 128-character comment)
 * and a little room for a PC's line ends */
static char text[640];
static char name[40];

/* "@0:file,s,w" or "0:file,s,r" (cc45's lower case: the DOS's letters) opened on device; its fd, or -1 (errno EIO,
 * ENOENT, EINVAL for a name over 30 characters) */
static fd_t open_seq(const char *file, unsigned char device, unsigned char write) {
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

static signed int write_text(const char *file, unsigned char device, signed int n) {
    fd_t fd;
    signed int r = -1;
    if (n >= 0 && (fd = open_seq(file, device, 1)) >= 0) {
        r = cbm_write(fd, text, n) == n ? 0 : -1;
        cbm_close(fd);
        if (r || cbm_drive_status(device) >= 20) {
            errno = EIO;
            r = -1;
        }
    }
    memset(text, 0, sizeof text);
    return r;
}

signed int ssh_key_save(const ssh_key_t *k, const char *comment, const char *file, unsigned char device) {
    return write_text(file, device, ssh_key_format(text, sizeof text, k, comment));
}

signed int ssh_key_save_public(const unsigned char pub[32], const char *comment, const char *file,
                               unsigned char device) {
    signed int n = ssh_key_public_line(text, sizeof text - 1, pub, comment);
    if (n >= 0) text[n++] = 0x0A;
    return write_text(file, device, n);
}

signed int ssh_key_load(ssh_key_t *k, char *comment, unsigned int csize, const char *file, unsigned char device) {
    fd_t fd = open_seq(file, device, 0);
    signed int n, r;
    char extra;
    if (fd < 0) return -1;
    n = cbm_read(fd, text, sizeof text);
    r = n == (signed int)sizeof text ? cbm_read(fd, &extra, 1) : 0;
    cbm_close(fd);
    if (n < 0 || r < 0) {
        errno = EIO;
        return -1;
    }
    if (r > 0) {
        memset(text, 0, sizeof text);
        errno = EMSGSIZE;
        return -1;
    }
    return ssh_key_parse(k, text, n, comment, csize);
}
