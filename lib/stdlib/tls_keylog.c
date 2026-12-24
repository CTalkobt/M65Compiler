/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tls_keylog.c — <tls.h>'s key log hook (#878): tls_core.s45 calls
 * __tls_keylog with each secret; the program's tls_keylog (a pointer, in the
 * program's calling convention) is called from here, with the ClientHello's
 * random. */

#include <tls.h>

extern unsigned char __tls_cr[32];

void (*tls_keylog)(const char *label, const unsigned char client_random[32], const unsigned char secret[32]);

__fastcall__ void __tls_keylog(const char *label, const unsigned char *secret) {
    if (tls_keylog) tls_keylog(label, __tls_cr, secret);
}
