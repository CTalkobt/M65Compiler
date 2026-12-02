/* net_dns.c — <net.h>'s gethostbyname (#855): a name's IPv4 address by DNS
 * (RFC 1035), or "a.b.c.d" as it is
 *
 * A query (recursion desired) for the name's A record goes to the
 * configured DNS server, port 53, from a socket of its own; 3 tries of
 * net_timeout each (at least 2 s). In the answer (the ID ours, a response,
 * RCODE 0) the first A record of class IN is taken (a CNAME chain's records
 * come before it); names in it may be compressed (pointers). RCODE 3 (no
 * such name): errno ENOENT. The hostent is static (the next call overwrites
 * it).
 */

#include "net_int.h"
#include <string.h>
#include <errno.h>
#include <time.h>

#define DNS_MAX 512

static unsigned char msg[DNS_MAX];
static char hname[64];
static in_addr_t haddr;
static char *haddrs[2];
static char *noalias[1];
static struct hostent he;

static struct hostent *answer(const char *name) {
    unsigned char i;
    for (i = 0; i < sizeof hname - 1 && name[i]; i++) hname[i] = name[i];
    hname[i] = 0;
    haddrs[0] = (char *)&haddr;
    haddrs[1] = 0;
    noalias[0] = 0;
    he.h_name = hname;
    he.h_aliases = noalias;
    he.h_addrtype = AF_INET;
    he.h_length = 4;
    he.h_addr_list = haddrs;
    return &he;
}

/* the query for name into msg: its length, 0 when the name is no good */
static unsigned int query(const char *name, unsigned int id) {
    unsigned char *p = msg + 12, *len;
    memset(msg, 0, 12);
    __net_put16(msg, id);
    msg[2] = 0x01;                      /* RD */
    msg[5] = 1;                         /* one question */
    while (*name) {
        len = p++;
        *len = 0;
        while (*name && *name != '.') {
            char c = *name++;
            if (p >= msg + DNS_MAX - 6 || *len == 63) return 0;
            /* (PETSCII letters to ASCII: a DNS name is ASCII, any case) */
            if ((unsigned char)c >= 0xC1 && (unsigned char)c <= 0xDA) c = (char)(c - 0x80);
            else if ((unsigned char)c >= 0x41 && (unsigned char)c <= 0x5A) c = (char)(c + 0x20);
            *p++ = (unsigned char)c;
            (*len)++;
        }
        if (!*len) return 0;            /* an empty label */
        if (*name == '.') name++;
    }
    *p++ = 0;
    __net_put16(p, 1);                  /* type A */
    __net_put16(p + 2, 1);              /* class IN */
    return (unsigned int)(p + 4 - msg);
}

/* past the name at p (labels, or a pointer that ends it); NULL past end */
static const unsigned char *skip_name(const unsigned char *p, const unsigned char *end) {
    while (p < end) {
        if (*p == 0) return p + 1;
        if ((*p & 0xC0) == 0xC0) return p + 2 <= end ? p + 2 : 0;
        p += 1 + *p;
    }
    return 0;
}

/* the answer of n bytes to query id: 1 and haddr, 0 no A record, -1 no such name / an error */
static signed char parse(unsigned int n, unsigned int id) {
    const unsigned char *p = msg + 12, *end = msg + n;
    unsigned int qd, an, i;
    if (n < 12 || __net_get16(msg) != id || !(msg[2] & 0x80)) return 0;
    if ((msg[3] & 0x0F) == 3) return -1;
    if (msg[3] & 0x0F) return -1;
    qd = __net_get16(msg + 4);
    an = __net_get16(msg + 6);
    for (i = 0; i < qd; i++) {
        p = skip_name(p, end);
        if (!p || p + 4 > end) return 0;
        p += 4;
    }
    for (i = 0; i < an; i++) {
        unsigned int type, cls, rdl;
        p = skip_name(p, end);
        if (!p || p + 10 > end) return 0;
        type = __net_get16(p);
        cls = __net_get16(p + 2);
        rdl = __net_get16(p + 8);
        p += 10;
        if (p + rdl > end) return 0;
        if (type == 1 && cls == 1 && rdl == 4) {
            memcpy(&haddr, p, 4);
            return 1;
        }
        p += rdl;
    }
    return 0;
}

struct hostent *gethostbyname(const char *name) {
    struct sockaddr_in to;
    signed int s, n;
    unsigned char tries;
    unsigned int id, ql, saved = __net_wait;
    in_addr_t a;
    if (!name || !*name) {
        errno = EINVAL;
        return 0;
    }
    a = inet_addr(name);
    if (a != INADDR_NONE) {
        haddr = a;
        return answer(name);
    }
    if (!__net_cfg.dns) {
        errno = EHOSTUNREACH;
        return 0;
    }
    id = __net_random();
    ql = query(name, id);
    if (!ql) {
        errno = EINVAL;
        return 0;
    }
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = __net_cfg.dns;
    if (__net_wait && __net_wait < 2 * (unsigned int)CLOCKS_PER_SEC) __net_wait = 2 * (unsigned int)CLOCKS_PER_SEC;
    errno = ETIMEDOUT;
    for (tries = 0; tries < 3; tries++) {
        query(name, id);
        if (sendto(s, msg, ql, 0, (struct sockaddr *)&to, sizeof to) < 0) continue;
        for (;;) {
            n = recvfrom(s, msg, DNS_MAX, 0, 0, 0);
            if (n < 0) break;           /* timed out: again */
            {
                signed char r = parse((unsigned int)n, id);
                if (r > 0) {
                    __net_wait = saved;
                    closesocket(s);
                    return answer(name);
                }
                if (r < 0) {
                    __net_wait = saved;
                    closesocket(s);
                    errno = ENOENT;
                    return 0;
                }
            }
        }
    }
    __net_wait = saved;
    closesocket(s);
    return 0;
}
