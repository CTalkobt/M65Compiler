/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* http_tls.c — <http.h>'s https:// (#880): http.c's transport over <tls.h>.
 * Linked by HTTP_HTTPS (its .extern ___http_tls), and with it the TLS
 * client and its cryptography; without it http_weak.c's refuse. */
#include <tls.h>

unsigned char __http_tls;               /* (what HTTP_HTTPS names) */
static tls_t t;

__fastcall__ signed int __http_tls_connect(signed int s, const char *host) {
    return tls_connect(&t, s, host);
}

__fastcall__ signed int __http_tls_send(const void *data, unsigned int len) {
    return tls_send(&t, data, len);
}

__fastcall__ signed int __http_tls_recv(void *buf, unsigned int len) {
    return tls_recv(&t, buf, len);
}

__fastcall__ void __http_tls_close(void) {
    tls_close(&t);
}
