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
/* a passphrase's (#941): the header's salt and rounds (big-endian), the
 * key set (ssh_keydec.s45), cleared */
extern unsigned char __ssh_kd_salt[16], __ssh_kd_rounds[4];
__fastcall__ void __ssh_kd_key(const unsigned char key[48]);
__fastcall__ void __ssh_kd_unkey(void);

/* ssh_keykdf.c: bcrypt_pbkdf's 48 bytes from a passphrase (cc45's string,
 * its letters to ASCII; at most SSH_KEY_PASS_MAX characters, else EINVAL) */
#define SSH_KEY_PASS_MAX 128
signed int __ssh_key_kdf(const char *pass, const unsigned char salt[16], unsigned int rounds, unsigned char key[48]);
/* ssh_keypass.c: after a first pass's EACCES, the key from pass set: 0, or -1 */
signed int __ssh_key_setkey(const char *pass);

/* ssh_key.c: a private key file's bytes (__ssh_key_build: kdf NULL, or the
 * salt and rounds of a passphrase's; its length, or 0 and EINVAL), the
 * private part from __ssh_key_bin + __ssh_key_priv; the text from them
 * (__ssh_key_text: its length, or -1 EMSGSIZE; the bytes cleared), the
 * size it needs (__ssh_key_text_size) */
extern unsigned char __ssh_key_bin[];
extern unsigned int __ssh_key_priv;
unsigned int __ssh_key_build(const ssh_key_t *k, const char *comment, const unsigned char *kdf);
unsigned int __ssh_key_text_size(unsigned int n);
signed int __ssh_key_text(char *out, unsigned int size, unsigned int n);

/* ssh_keyfile.c: text (n bytes, or -1: nothing written) to a sequential file */
signed int __ssh_key_write(const char *file, unsigned char device, char *text, signed int n);

/* ssh_keyopen.c: "@0:file,s,w" or "0:file,s,r" opened on device */
fd_t __ssh_key_open(const char *file, unsigned char device, unsigned char write);
#endif
