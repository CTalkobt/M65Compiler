/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh_keyint.h — the library's own parts of <ssh.h>'s key files (#938, #1019) */
#ifndef SSH_KEYINT_H
#define SSH_KEYINT_H
#include <ssh.h>
#include <stdio.h>

/* stdlib_asm/ssh_keyrd.s45: the private key decoded as its text comes */
__fastcall__ void __ssh_kd_begin(ssh_key_t *k, char *comment, unsigned int csize);
__fastcall__ void __ssh_kd_feed(const char *text, unsigned int n);
__fastcall__ signed int __ssh_kd_end(void);

/* ssh_keyopen.c: "@0:file,s,w" or "0:file,s,r" opened on device */
fd_t __ssh_key_open(const char *file, unsigned char device, unsigned char write);
#endif
