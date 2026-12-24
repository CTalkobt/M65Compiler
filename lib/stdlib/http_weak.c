/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* http_weak.c — <http.h>'s https:// when HTTP_HTTPS did not link http_tls.c
 * (#880): refused, EPROTONOSUPPORT, so a program fetching http:// only does
 * not carry the TLS client */
#include <errno.h>

/* (what http.c reads, so that this member is linked: then its weak
 * definitions are the ones used, unless HTTP_HTTPS's .extern makes
 * http_tls.c live. ln45 pulls the first member that defines a name; a
 * member pulled only for names it shares with a weak one is dropped again
 * when nothing live reaches it, #358) */
const unsigned char __http_weak = 0;

#pragma weak
__fastcall__ signed int __http_tls_connect(signed int s, const char *host) {
    (void)s;
    (void)host;
    errno = EPROTONOSUPPORT;
    return -1;
}

#pragma weak
__fastcall__ signed int __http_tls_send(const void *data, unsigned int len) {
    (void)data;
    (void)len;
    errno = EPROTONOSUPPORT;
    return -1;
}

#pragma weak
__fastcall__ signed int __http_tls_recv(void *buf, unsigned int len) {
    (void)buf;
    (void)len;
    errno = EPROTONOSUPPORT;
    return -1;
}

#pragma weak
__fastcall__ void __http_tls_close(void) {
}
