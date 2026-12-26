/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_dns6.c — <net.h>'s gethostbyname2 (#889 step 6): a name's IPv6
 * address by DNS (AAAA, RFC 3596)
 *
 * AF_INET is gethostbyname's (net_dns.s45: A). AF_INET6: an address
 * written as one (inet_pton) as it is; else an AAAA query (recursion
 * desired) from a UDP socket of its own to the DNS server: IPv6's
 * (net_info6()->dns) when there is one, else IPv4's (net_info()->dns),
 * sent 3 times, net_timeout apart (at least 2 s). The answer with our
 * query's id: NXDOMAIN is ENOENT; else its first AAAA record (names
 * compressed or not; CNAMEs before it passed over). The name's letters are
 * sent as ASCII lower case whether the program's strings are PETSCII or
 * ASCII. A static hostent (h_addrtype AF_INET6, h_length 16), the name as
 * given (up to 63 characters). NULL with errno EHOSTUNREACH (no DNS
 * server), ETIMEDOUT, ENOENT, EINVAL (a name too long), EAFNOSUPPORT.
 */

#include <net.h>
#include <errno.h>
#include <string.h>
#include <time.h>

__fastcall__ unsigned int __net_random(void);
extern unsigned int __net_wait;                  /* net_timeout's frames */

static unsigned char q[128];
static unsigned char r[512];
static char h_name6[64];
static unsigned char h_a[16];
static char *h_list[2];
static char *h_alias[1];
static struct hostent he;

/* a name (labels, or a pointer) passed over: its end, or 0 */
static unsigned int skip_name(unsigned int i, unsigned int n) {
    while (i < n) {
        if (!r[i]) return i + 1;
        if ((r[i] & 0xC0) == 0xC0) return i + 2;
        i += r[i] + 1;
    }
    return 0;
}

static struct hostent *found(const char *name) {
    strncpy(h_name6, name, sizeof h_name6 - 1);
    he.h_name = h_name6;
    he.h_aliases = h_alias;
    he.h_addrtype = AF_INET6;
    he.h_length = 16;
    h_list[0] = (char *)h_a;
    h_list[1] = 0;
    he.h_addr_list = h_list;
    return &he;
}

__fastcall__ struct hostent *gethostbyname2(const char *name, signed int af) {
    const net6_info_t *i6 = net_info6();
    const net_info_t *i4 = net_info();
    struct sockaddr_in6 to;
    unsigned int len, id, an, i, n, t, rl;
    unsigned char *p, *lab, c, tries;
    signed int s, got;
    clock_t t0;
    unsigned int wait;

    if (af == AF_INET) return gethostbyname(name);
    if (af != AF_INET6) {
        errno = EAFNOSUPPORT;
        return 0;
    }
    if (inet_pton(AF_INET6, name, h_a) == 1) return found(name);
    len = strlen(name);
    if (len > sizeof q - 18) {
        errno = EINVAL;
        return 0;
    }
    memset(&to, 0, sizeof to);
    to.sin6_family = AF_INET6;
    to.sin6_port = htons(53);
    if (!IN6_IS_ADDR_UNSPECIFIED(&i6->dns)) {
        to.sin6_addr = i6->dns;
    } else if (i4->dns) {
        to.sin6_addr.s6_addr[10] = to.sin6_addr.s6_addr[11] = 0xFF;   /* ::ffff:a.b.c.d: by IPv4 */
        memcpy(to.sin6_addr.s6_addr + 12, &i4->dns, 4);
    } else {
        errno = EHOSTUNREACH;
        return 0;
    }
    id = __net_random();
    memset(q, 0, 12);
    q[0] = (unsigned char)(id >> 8);
    q[1] = (unsigned char)id;
    q[2] = 0x01;                                 /* recursion desired */
    q[5] = 1;                                    /* one question */
    p = q + 12;
    lab = p++;
    for (i = 0;; ++i) {
        c = (unsigned char)name[i];
        if (c == '.' || !c) {
            *lab = (unsigned char)(p - lab - 1);
            if (!c) break;
            if (!*lab) {                         /* an empty label */
                errno = EINVAL;
                return 0;
            }
            lab = p++;
            continue;
        }
        if (c >= 0xC1 && c <= 0xDA) c -= 0x60;   /* PETSCII upper case to ASCII lower */
        else if (c >= 0x41 && c <= 0x5A) c += 0x20;   /* PETSCII lower / ASCII upper to ASCII lower */
        *p++ = c;
    }
    if (*lab) *p++ = 0;                          /* the root (a trailing '.' made it already) */
    *p++ = 0; *p++ = 28;                         /* AAAA */
    *p++ = 0; *p++ = 1;                          /* IN */
    len = (unsigned int)(p - q);

    s = socket(AF_INET6, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    net_nonblock(s, 1);
    wait = __net_wait < 100 ? 100 : __net_wait;
    got = -1;
    for (tries = 0; tries < 3 && got < 0; ++tries) {
        if (sendto(s, q, len, 0, (struct sockaddr *)&to, sizeof to) < 0 && errno != EAGAIN) break;
        t0 = clock();
        while (clock() - t0 < wait) {
            n = (unsigned int)recvfrom(s, r, sizeof r, 0, 0, 0);
            if ((signed int)n >= 12 && r[0] == q[0] && r[1] == q[1] && (r[2] & 0x80)) {
                got = (signed int)n;
                break;
            }
            if ((signed int)n < 0 && errno != EAGAIN) break;
        }
    }
    closesocket(s);
    if (got < 0) {
        errno = ETIMEDOUT;
        return 0;
    }
    n = (unsigned int)got;
    if ((r[3] & 15) == 3) {
        errno = ENOENT;
        return 0;
    }
    an = ((unsigned int)r[6] << 8) | r[7];
    i = skip_name(12, n);                        /* the question */
    if (!i) goto none;
    i += 4;
    while (an--) {
        i = skip_name(i, n);
        if (!i || i + 10 > n) break;
        t = ((unsigned int)r[i] << 8) | r[i + 1];
        rl = ((unsigned int)r[i + 8] << 8) | r[i + 9];
        i += 10;
        if (i + rl > n) break;
        if (t == 28 && !r[i - 8] && r[i - 7] == 1 && rl == 16) {
            memcpy(h_a, r + i, 16);
            return found(name);
        }
        i += rl;
    }
none:
    errno = ENOENT;
    return 0;
}
