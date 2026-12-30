/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* http.h — an HTTP/1.1 client over <net.h>'s TCP, https:// over <tls.h> (#880)
 *
 *   static signed int page(void *ctx, const unsigned char *data, unsigned int len) {
 *       ... len bytes of the body ...
 *       return 0;                       (nonzero: stop)
 *   }
 *   net_init(); net_dhcp();
 *   status = http_get("http://wttr.in/london?format=3", page, 0);
 *
 * http_get(url, body, ctx): GET the URL ("http://host[:port]/path",
 * "https://...", or "host/path": http), with a Host, a User-Agent and
 * "Connection: close"; the status line and the headers read (each given to
 * http_header, when the program sets it), then the body handed to body(ctx,
 * data, len) a piece at a time as it comes, its chunked transfer coding
 * undone, until Content-Length's bytes, the last chunk or the server's
 * close. Redirects (301, 302, 303, 307, 308 with a Location) are followed,
 * 5 at most (then the last one's status is returned, its body given). It
 * returns the status code (200, 404, ...), or -1 and errno: EINVAL (not an
 * http or https URL; the host over 63 characters, the path over 199),
 * EPROTONOSUPPORT (https:// without HTTP_HTTPS), gethostbyname's and the
 * socket's errors, <tls.h>'s (EPROTO, EBADMSG, ENOMEM), and EPROTO for a
 * response that is not HTTP or a bad chunk. body may be NULL (the body read
 * and dropped). http_info() describes the last response.
 *
 * The URL is in PETSCII, as cc45's strings and BASIC's line are: letters
 * are sent as ASCII (unshifted PETSCII letters small, shifted capitals).
 * A Location from the server is taken as the ASCII it is. Header lines go
 * to http_header in ASCII, without their CR LF, 127 characters at most; the
 * body is given as it came (http_petscii turns an ASCII character into
 * PETSCII for the screen).
 *
 * HTTP_HTTPS; at file scope in one of the program's files links the TLS
 * client (about 15 KB with its cryptography: <tls.h>; bank 0 is tight with
 * it, see NET_FRAME_SIZE): without it https:// URLs fail with
 * EPROTONOSUPPORT, so a program fetching http:// only does not carry it.
 * The server's certificate is not checked (see <tls.h>).
 *
 * Library: stdlib_asm/http.s45 (assembly), http_bufs.s45; stdlib/http_call.c
 * (the program's functions called in its convention), http_tls.c
 * (HTTP_HTTPS), http_weak.c.
 *
 * A C64 Ultimate (cc45 --target=c64, #1241): stdlib/http_u64.c, the same
 * calls in C over its <net.h> (the Ultimate resolving the host); http://
 * only, https:// -1 EPROTONOSUPPORT (HTTP_HTTPS changes nothing there);
 * HTTP_BUFFERS_AT does nothing (the buffers are the library's BSS).
 */
#ifndef _HTTP_H
#define _HTTP_H

#include <net.h>

typedef struct {
    signed int status;                  /* the status code: 200, 404, ... */
    unsigned char redirects;            /* redirects followed */
    unsigned char chunked;              /* the body came chunked */
    signed long length;                 /* Content-Length, -1 when none came */
    unsigned long received;             /* the body's bytes handed over */
} http_info_t;

typedef signed int (*http_body_fn)(void *ctx, const unsigned char *data, unsigned int len);

__fastcall__ signed int http_get(const char *url, http_body_fn body, void *ctx);
__fastcall__ const http_info_t *http_info(void);

/* each header line of each response (the status line first), when set */
extern void (*http_header)(void *ctx, const char *line);

#define HTTP_HTTPS __asm__(".extern ___http_tls")

/* The client's buffers (648 bytes: the host, the path, a header line, what
 * is sent and received) are in the program's BSS; HTTP_BUFFERS_AT(addr) at
 * file scope (or #pragma cc45 http_buffers_at(addr)) puts them at addr
 * instead, e.g. 0x1AA0, after NET_FRAME_SIZE(590)'s frame buffers at
 * $1600 (to $1D27, below $1F00: see <net.h>) */
#define HTTP_BUFFERS_AT(addr) asm(".global ___http_bufs\n___http_bufs = " #addr "\n")

/* an ASCII character in PETSCII, for the screen */
static inline char http_petscii(unsigned char c) {
    if (c >= 0x61 && c <= 0x7A) return (char)(c - 0x20);
    if (c >= 0x41 && c <= 0x5A) return (char)(c + 0x80);
    return (char)c;
}

#endif
