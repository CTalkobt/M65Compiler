// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64u_dos.c - files on a C64 Ultimate through the DOS target (#1241;
// <c64u.h>'s udos_*). test_c64u_dos.sh runs it on mmemu's c64u, the
// Ultimate's /Usb0 a host directory holding hello.txt ("hello from the
// host"); afterwards the host directory has sub/, out.txt ("written by the
// c64") and no t.dat / u.dat. -DNOUCI: no interface: every call fails (EIO).
#include <c64u.h>
#include <errno.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char buf[600], back[600];
static unsigned char entries, sawsub, sawu;

static void entry(void *ctx, unsigned char attr, const char *name) {
    (void)ctx;
    ++entries;
    if (!strcmp(name, a"sub") && (attr & UDOS_DIR)) sawsub = 1;
    if (!strcmp(name, a"u.dat") && !(attr & UDOS_DIR)) sawu = 1;
}

int main(void) {
    udos_info_t in;
    char path[40];
    unsigned int i;
#ifdef NOUCI
    OUT[0] = udos_open(a"/Usb0/x", UDOS_READ) == -1 && errno == EIO;
    OUT[1] = udos_dir(entry, 0) == -1 && udos_getcwd(path, sizeof path) == -1 && path[0] == 0;
    OUT[2] = OUT[3] = OUT[4] = OUT[5] = OUT[6] = 1;
#else
    for (i = 0; i < sizeof buf; ++i) buf[i] = (unsigned char)(i * 7 + 3);
    // 600 bytes: three WRITE_DATA commands, two READ_DATA parts
    OUT[0] = udos_open(a"/Usb0/t.dat", UDOS_WRITE | UDOS_CREATE_ALWAYS) == 0 &&
             udos_write(buf, sizeof buf) == 600 && udos_fstat(&in) == 0 && in.size == 600 && udos_close() == 0 &&
             udos_open(a"/Usb0/t.dat", UDOS_READ) == 0 && udos_read(back, sizeof back) == 600 &&
             !memcmp(buf, back, sizeof buf) && udos_read(back, 10) == 0 &&
             udos_seek(500) == 0 && udos_read(back, 10) == 10 && !memcmp(back, buf + 500, 10) && udos_close() == 0;
    OUT[1] = udos_stat(a"/Usb0/t.dat", &in) == 0 && in.size == 600 && !(in.attr & UDOS_DIR) &&
             !strcmp(in.name, a"t.dat") && udos_rename(a"/Usb0/t.dat", a"/Usb0/u.dat") == 0 &&
             udos_stat(a"/Usb0/t.dat", &in) == -1 && errno == ENOENT;
    OUT[2] = udos_mkdir(a"/Usb0/sub") == 0 && udos_chdir(a"/Usb0/sub") == 0 &&
             udos_getcwd(path, sizeof path) > 0 && !memcmp(path, a"/Usb0/sub", 9) && udos_chdir(a"/Usb0") == 0 &&
             udos_mkdir(a"/Usb0/sub") == -1 && errno == EEXIST;
    // the directory: hello.txt, sub, u.dat
    OUT[3] = udos_dir(entry, 0) == 3 && entries == 3 && sawsub && sawu;
    memset(back, 0, sizeof back);
    OUT[4] = udos_open(a"hello.txt", UDOS_READ) == 0 && udos_read(back, 100) == 19 &&
             !memcmp(back, a"hello from the host", 19) && udos_close() == 0 &&
             udos_open(a"hello.txt", UDOS_WRITE | UDOS_CREATE_NEW) == -1 && errno == EEXIST;
    OUT[5] = udos_remove(a"/Usb0/u.dat") == 0 && udos_open(a"/Usb0/u.dat", UDOS_READ) == -1 && errno == ENOENT &&
             udos_status()[0] != 0;
    OUT[6] = udos_open(a"/Usb0/out.txt", UDOS_WRITE | UDOS_CREATE_NEW) == 0 &&
             udos_write(a"written by the c64", 18) == 18 && udos_close() == 0;
#endif
    OUT[7] = 0xAA;
    return 0;
}
