/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* tls.h — a TLS 1.3 client over a connected TCP socket (#878)
 *
 *   s = socket(AF_INET, SOCK_STREAM, 0);  connect(s, ...);
 *   tls_t t;
 *   if (tls_connect(&t, s, "example.com") == 0) {
 *       tls_send(&t, "GET / HTTP/1.1\r\n...", n);
 *       while ((n = tls_recv(&t, buf, sizeof buf)) > 0) ...
 *       tls_close(&t);
 *   }
 *   closesocket(s);
 *
 * TLS 1.3 (RFC 8446) only, one cipher suite: TLS_CHACHA20_POLY1305_SHA256,
 * key exchange X25519 (<crypto.h>). The server's certificate is NOT
 * checked: the connection is encrypted against someone listening, not
 * against someone in the middle who answers in the server's place.
 *
 * tls_connect sends the ClientHello (with the host as SNI) and runs the
 * handshake: about 3.5 s on a MEGA65 (two X25519s). Records up to 16 KB
 * arrive into a buffer in far memory (bank 5, else 4: far_malloc, 16640
 * bytes, freed by tls_close), each authenticated before it is decrypted.
 * tls_send sends records of up to 256 bytes; tls_recv returns what has come
 * (0 once the server has closed: close_notify). They return -1 and errno:
 * EPROTO (an alert: tls_t's alert has its description; a message not as
 * the protocol says; the server chose something not offered), EBADMSG (a
 * record that fails its authentication), ENOMEM (no far memory), and the
 * socket's errors.
 *
 * tls_keylog, when set, is called with each secret the connection derives,
 * as NSS's key log (SSLKEYLOGFILE) lines: its label (CLIENT_HANDSHAKE_
 * TRAFFIC_SECRET, SERVER_HANDSHAKE_TRAFFIC_SECRET, CLIENT_TRAFFIC_SECRET_0,
 * SERVER_TRAFFIC_SECRET_0), the ClientHello's random and the secret, so a
 * capture can be decrypted (Wireshark) and the keys compared with a
 * server's (openssl s_server -keylogfile).
 *
 * Library: stdlib_asm/tls_core.s45 (assembly, 4.8 KB; tls_keylog is called
 * through stdlib/tls_keylog.c).
 */
#ifndef _TLS_H
#define _TLS_H

#include <far_ptr.h>

typedef struct {
    signed int s;                       /* the TCP socket */
    unsigned char state;                /* 0 closed, 1 handshake, 2 open, 3 closed by the server */
    unsigned char alert;                /* the last alert's description from the server */
    unsigned char renc;                 /* records in are encrypted */
    unsigned char rkey[32], riv[12];    /* the keys records in and out use */
    unsigned char wkey[32], wiv[12];
    unsigned long rseq, wseq;
    far_ptr_t buf;                      /* the record buffer (far memory) */
    unsigned long rec;                  /* its linear address */
    unsigned int rlen, rpos;            /* the record's plaintext, and how much is read */
} tls_t;

signed int tls_connect(tls_t *t, signed int s, const char *host);
signed int tls_send(tls_t *t, const void *data, unsigned int len);
signed int tls_recv(tls_t *t, void *buf, unsigned int len);
signed int tls_close(tls_t *t);

extern void (*tls_keylog)(const char *label, const unsigned char client_random[32], const unsigned char secret[32]);

/* The 256-byte buffer in bank 0 that records come in through is in the
 * program's BSS; TLS_BUFFER_AT(addr) at file scope (or #pragma cc45
 * tls_buffer_at(addr)) puts it at addr instead, e.g. in $1600-$1EFF after
 * <net.h>'s and <http.h>'s buffers (examples/mega65/c/wget) */
#define TLS_BUFFER_AT(addr) asm(".global ___tls_chunk\n___tls_chunk = " #addr "\n")

#endif
