/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_pton.c — <net.h>'s inet_pton: text to an IPv4 or IPv6 address (#889)
 *
 * AF_INET: "a.b.c.d", four decimal parts of 0-255 without leading zeros
 * (as glibc's: "01.2.3.4" is not one), nothing after. AF_INET6 (RFC 4291
 * 2.2): up to eight groups of 1-4 hex digits separated by ':', one "::"
 * standing for one or more zero groups, the last two groups may be written
 * "a.b.c.d". Hex letters are taken in either case, PETSCII or ASCII. The
 * address is built in a buffer of its own and copied to dst only when the
 * whole text is one.
 */

#include <net.h>
#include <errno.h>
#include <string.h>

/* "a.b.c.d" to 4 bytes at dst: 1, or 0 when src is not one */
static unsigned char pton4(const char *src, unsigned char *dst) {
    unsigned char parts = 0, digits = 0;
    unsigned int val = 0;
    unsigned char c;
    while ((c = (unsigned char)*src++) != 0) {
        if (c >= '0' && c <= '9') {
            if (digits && val == 0) return 0;        /* a leading zero */
            val = val * 10 + (c - '0');
            if (val > 255) return 0;
            ++digits;
        } else if (c == '.' && digits && parts < 3) {
            dst[parts++] = (unsigned char)val;
            val = 0;
            digits = 0;
        } else {
            return 0;
        }
    }
    if (parts != 3 || !digits) return 0;
    dst[3] = (unsigned char)val;
    return 1;
}

/* A hex digit's value (either case, PETSCII or ASCII), or 16 */
static unsigned char hexval(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 0xC1) c -= 0x80;                        /* PETSCII upper case: $C1-$C6 */
    else if (c >= 0x61) c -= 0x20;                   /* ASCII lower case: $61-$66 */
    if (c >= 0x41 && c <= 0x46) return c - 0x41 + 10; /* PETSCII lower / ASCII upper */
    return 16;
}

static unsigned char pton6(const char *src, unsigned char *dst) {
    unsigned char buf[16];
    unsigned char *tp = buf, *gap = 0;
    const unsigned char *s = (const unsigned char *)src;
    const unsigned char *group;
    unsigned char c, d, digits = 0, n, i;
    unsigned int val = 0;

    memset(buf, 0, 16);
    if (*s == ':' && *++s != ':') return 0;          /* ":" alone at the start */
    group = s;
    while ((c = *s++) != 0) {
        d = hexval(c);
        if (d < 16) {
            if (++digits > 4) return 0;
            val = (val << 4) | d;
            continue;
        }
        if (c == ':') {
            group = s;
            if (!digits) {                           /* "::" */
                if (gap) return 0;
                gap = tp;
                continue;
            }
            if (*s == 0) return 0;                   /* a ':' at the end */
            if (tp > buf + 14) return 0;
            *tp++ = (unsigned char)(val >> 8);
            *tp++ = (unsigned char)val;
            digits = 0;
            val = 0;
            continue;
        }
        if (c == '.' && tp <= buf + 12 && pton4((const char *)group, tp)) {
            tp += 4;                                 /* "a.b.c.d" ends the text */
            digits = 0;
            break;
        }
        return 0;
    }
    if (digits) {
        if (tp > buf + 14) return 0;
        *tp++ = (unsigned char)(val >> 8);
        *tp++ = (unsigned char)val;
    }
    if (gap) {
        if (tp == buf + 16) return 0;                /* "::" standing for nothing */
        n = (unsigned char)(tp - gap);               /* the groups after it, to the end */
        for (i = 1; i <= n; ++i) {
            buf[16 - i] = gap[n - i];
            gap[n - i] = 0;
        }
        tp = buf + 16;
    }
    if (tp != buf + 16) return 0;
    memcpy(dst, buf, 16);
    return 1;
}

__fastcall__ signed int inet_pton(signed int af, const char *src, void *dst) {
    unsigned char a[4];
    if (af == AF_INET) {
        if (!pton4(src, a)) return 0;
        memcpy(dst, a, 4);
        return 1;
    }
    if (af == AF_INET6) return pton6(src, (unsigned char *)dst);
    errno = EAFNOSUPPORT;
    return -1;
}
