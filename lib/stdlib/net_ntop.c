/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_ntop.c — <net.h>'s inet_ntop: an IPv4 or IPv6 address as text (#889)
 *
 * AF_INET: "a.b.c.d". AF_INET6 as RFC 5952 recommends: the groups in lower
 * case hex without leading zeros, the longest run of two or more zero
 * groups written "::" (the first of two as long; a single zero group is
 * "0"), and an IPv4-mapped address (::ffff:0:0/96) "::ffff:a.b.c.d". The
 * text is built in a buffer of its own and copied to dst when it fits.
 * Letters are cc45's string literals' (PETSCII by default: 'a' is $41).
 */

#include <net.h>
#include <errno.h>
#include <string.h>

static char *put_dec(char *p, unsigned char v) {
    if (v >= 100) { *p++ = '0' + v / 100; v %= 100; *p++ = '0' + v / 10; v %= 10; }
    else if (v >= 10) { *p++ = '0' + v / 10; v %= 10; }
    *p++ = '0' + v;
    return p;
}

static char *put_v4(char *p, const unsigned char *a) {
    unsigned char i;
    for (i = 0; i < 4; ++i) {
        if (i) *p++ = '.';
        p = put_dec(p, a[i]);
    }
    return p;
}

static const char hexdig[] = "0123456789abcdef";

__fastcall__ const char *inet_ntop(signed int af, const void *src, char *dst, socklen_t size) {
    char buf[INET6_ADDRSTRLEN];
    const unsigned char *a = (const unsigned char *)src;
    char *p = buf;
    unsigned int w[8];
    unsigned char i, best = 8, bestlen = 0, run = 0, start = 0, shift, started;
    unsigned int len;

    if (af == AF_INET) {
        p = put_v4(p, a);
    } else if (af == AF_INET6) {
        for (i = 0; i < 8; ++i) {
            w[i] = ((unsigned int)a[2 * i] << 8) | a[2 * i + 1];
            if (w[i] == 0) {
                if (!run) start = i;
                if (++run > bestlen) { bestlen = run; best = start; }
            } else {
                run = 0;
            }
        }
        if (bestlen < 2) best = 8;                   /* one zero group is "0" */
        for (i = 0; i < 8; ++i) {
            if (i == best) {
                *p++ = ':';
                *p++ = ':';
                i += bestlen - 1;
                if (i == 4 && bestlen == 5 && w[5] == 0xFFFF) {   /* ::ffff:a.b.c.d */
                    *p++ = 'f'; *p++ = 'f'; *p++ = 'f'; *p++ = 'f'; *p++ = ':';
                    p = put_v4(p, a + 12);
                    break;
                }
                continue;
            }
            if (i && i != best + bestlen) *p++ = ':';   /* not right after "::" */
            started = 0;
            for (shift = 12; ; shift -= 4) {
                unsigned char d = (unsigned char)(w[i] >> shift) & 15;
                if (d || started || shift == 0) { *p++ = hexdig[d]; started = 1; }
                if (shift == 0) break;
            }
        }
    } else {
        errno = EAFNOSUPPORT;
        return 0;
    }
    *p++ = 0;
    len = (unsigned int)(p - buf);
    if (len > size) {
        errno = ENOSPC;
        return 0;
    }
    memcpy(dst, buf, len);
    return dst;
}
