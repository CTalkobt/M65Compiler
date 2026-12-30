/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* http_u64.c — <http.h>'s http_get on a C64 Ultimate (#1241): HTTP/1.1
 * over net_u64.c's sockets, the Ultimate resolving the host
 * (net_connect_host). The MEGA65's client (http.s45) is 45GS02 assembly;
 * this is the same calls in C: the URL in PETSCII (or a Location's ASCII),
 * a Host, a User-Agent and "Connection: close", each header line to
 * http_header, the body to body(ctx, data, len) as it comes (chunked coding
 * undone; Content-Length's bytes, or to the close), 5 redirects at most.
 * http:// only: https:// is -1 EPROTONOSUPPORT (no TLS client on the C64;
 * HTTP_HTTPS links, and changes nothing). It replaces http.s45, http_bufs.s45
 * and the C glue they need in the C64 library.
 */
#ifdef __C64__
#include <http.h>
#include <errno.h>
#include <string.h>

#define HOST_MAX 63
#define PATH_MAX_ 199
#define LINE_MAX_ 127

void (*http_header)(void *ctx, const char *line);
unsigned char __http_tls;               /* (HTTP_HTTPS names it: https:// is refused all the same) */

static http_info_t info;
static char host[HOST_MAX + 1];
static char path[PATH_MAX_ + 1];
static char line[LINE_MAX_ + 1];
static char location[PATH_MAX_ + 1 + 8 + HOST_MAX];
static unsigned char rbuf[240];
static unsigned int rpos, rlen;
static signed int sock;
static unsigned char closed;

/* a PETSCII character as ASCII (letters swapped; the rest as it is) */
static char ascii(unsigned char c) {
    if (c >= 0x41 && c <= 0x5A) return (char)(c + 0x20);
    if (c >= 0xC1 && c <= 0xDA) return (char)(c - 0x80);
    return (char)c;
}

static unsigned char lower(unsigned char c) {
    return c >= 0x41 && c <= 0x5A ? (unsigned char)(c + 0x20) : c;      /* (ASCII) */
}

/* a and b (ASCII) the same, case ignored, for n characters */
static unsigned char same(const char *a, const char *b, unsigned char n) {
    while (n--) {
        if (lower((unsigned char)*a) != lower((unsigned char)*b)) return 0;
        ++a;
        ++b;
    }
    return 1;
}

/* the next byte of the response, -1 at its end (the close, or an error: errno) */
static signed int next(void) {
    signed int n;
    if (rpos == rlen) {
        if (closed) return -1;
        n = recv(sock, rbuf, sizeof rbuf, 0);
        if (n <= 0) {
            closed = 1;
            return -1;
        }
        rlen = (unsigned int)n;
        rpos = 0;
    }
    return rbuf[rpos++];
}

/* a line without its CR LF into line[] (cut to LINE_MAX_): its length, -1 at the end */
static signed int getline_(void) {
    unsigned char n = 0;
    signed int c;
    for (;;) {
        c = next();
        if (c < 0) {
            if (!n) return -1;
            break;
        }
        if (c == 0x0A) break;                       /* (ASCII LF: cc45's '\n' is PETSCII's $0D) */
        if (c != 0x0D && n < LINE_MAX_) line[n++] = (char)c;
    }
    line[n] = 0;
    return n;
}

static unsigned long number(const char *p, unsigned char base) {
    unsigned long v = 0;
    unsigned char d;
    while (*p == ' ') ++p;
    for (;; ++p) {
        d = (unsigned char)*p;
        if (d >= '0' && d <= '9') d -= '0';
        else if (base == 16 && lower(d) >= 0x61 && lower(d) <= 0x66) d = (unsigned char)(lower(d) - 0x61 + 10);
        else break;
        v = v * base + d;
    }
    return v;
}

/* url (ASCII) into host, port and path: 0, -1 EINVAL / EPROTONOSUPPORT */
static signed int split(const char *url, unsigned int *port) {
    const char *p = url;
    unsigned char n = 0;
    unsigned int k = 0;
    if (same(p, "\x68\x74\x74\x70\x73\x3a\x2f\x2f", 8)) {          /* "https://" */
        errno = EPROTONOSUPPORT;
        return -1;
    }
    if (same(p, "\x68\x74\x74\x70\x3a\x2f\x2f", 7)) p += 7;         /* "http://" */
    else {
        const char *q = p;
        while (*q && *q != '/' && *q != ':') ++q;
        if (*q == ':' && q[1] == '/' && q[2] == '/') {             /* another scheme */
            errno = EINVAL;
            return -1;
        }
    }
    while (*p && *p != '/' && *p != ':') {
        if (n == HOST_MAX) { errno = EINVAL; return -1; }
        host[n++] = *p++;
    }
    host[n] = 0;
    if (!n) { errno = EINVAL; return -1; }
    *port = 80;
    if (*p == ':') {
        *port = (unsigned int)number(++p, 10);
        while (*p >= '0' && *p <= '9') ++p;
    }
    if (*p != '/') path[k++] = '/';
    while (*p) {
        if (k == PATH_MAX_) { errno = EINVAL; return -1; }
        path[k++] = *p++;
    }
    path[k] = 0;
    return 0;
}

/* the request, sent in one piece */
static char req[4 + PATH_MAX_ + 17 + HOST_MAX + 41 + 1];
static unsigned int reqlen;

static void add(const char *s) {
    while (*s) req[reqlen++] = *s++;
}

/* the body, as the headers said: 0, nonzero when body() stopped it */
static signed int deliver(http_body_fn body, void *ctx, unsigned long want, unsigned char toclose) {
    unsigned int n;
    signed int r;
    while (toclose || want) {
        if (rpos == rlen) {
            if (next() < 0) break;                    /* the close */
            --rpos;                                   /* (more read: its first byte put back) */
        }
        n = rlen - rpos;
        if (!toclose && n > want) n = (unsigned int)want;
        info.received += n;
        r = body ? body(ctx, rbuf + rpos, n) : 0;
        rpos += n;
        if (!toclose) want -= n;
        if (r) return r;
    }
    return 0;
}

__fastcall__ signed int http_get(const char *url, http_body_fn body, void *ctx) {
    unsigned int port, i;
    signed int r;
    unsigned char redirect;
    unsigned int k;
    unsigned long size;
    /* the URL in ASCII */
    for (i = 0; url[i] && i < sizeof location - 1; ++i) location[i] = ascii((unsigned char)url[i]);
    location[i] = 0;
    memset(&info, 0, sizeof info);
    for (;;) {
        if (split(location, &port) < 0) return -1;
        info.status = 0;
        info.chunked = 0;
        info.length = -1;
        info.received = 0;
        sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock < 0) return -1;
        rpos = rlen = 0;
        closed = 0;
        if (net_connect_host(sock, host, port) < 0) {
            r = errno;
            closesocket(sock);
            errno = r;
            return -1;
        }
        /* "GET <path> HTTP/1.1", "Host: ", "User-Agent: cc45", "Connection: close" (ASCII) */
        reqlen = 0;
        add("\x47\x45\x54\x20");
        add(path);
        add("\x20\x48\x54\x54\x50\x2f\x31\x2e\x31\x0d\x0a\x48\x6f\x73\x74\x3a\x20");
        add(host);
        add("\x0d\x0a\x55\x73\x65\x72\x2d\x41\x67\x65\x6e\x74\x3a\x20\x63\x63\x34\x35\x0d\x0a"
            "\x43\x6f\x6e\x6e\x65\x63\x74\x69\x6f\x6e\x3a\x20\x63\x6c\x6f\x73\x65\x0d\x0a\x0d\x0a");
        if (send(sock, req, reqlen, 0) != (signed int)reqlen) {
            closesocket(sock);
            errno = EIO;
            return -1;
        }
        /* the status line: "HTTP/1.x nnn ..." */
        if (getline_() < 12 || !same(line, "\x48\x54\x54\x50\x2f", 5) || line[8] != ' ') {
            closesocket(sock);
            errno = EPROTO;
            return -1;
        }
        info.status = (signed int)number(line + 9, 10);
        if (http_header) http_header(ctx, line);
        location[0] = 0;
        while ((r = getline_()) > 0) {
            if (http_header) http_header(ctx, line);
            if (same(line, "\x63\x6f\x6e\x74\x65\x6e\x74\x2d\x6c\x65\x6e\x67\x74\x68\x3a", 15))   /* content-length: */
                info.length = (signed long)number(line + 15, 10);
            else if (same(line, "\x74\x72\x61\x6e\x73\x66\x65\x72\x2d\x65\x6e\x63\x6f\x64\x69\x6e\x67\x3a", 18) &&
                     strstr(line, "\x63\x68\x75\x6e\x6b\x65\x64"))                                    /* transfer-encoding: chunked */
                info.chunked = 1;
            else if (same(line, "\x6c\x6f\x63\x61\x74\x69\x6f\x6e\x3a", 9)) {                        /* location: */
                const char *v = line + 9;
                while (*v == ' ') ++v;
                k = 0;
                if (*v == '/') {                      /* (a path: the same host) */
                    for (i = 0; host[i]; ++i) location[k++] = host[i];
                    if (port != 80) {
                        char d[6];
                        unsigned char m = 0;
                        location[k++] = ':';
                        for (i = port; i; i /= 10) d[m++] = (char)('0' + i % 10);
                        while (m) location[k++] = d[--m];
                    }
                }
                while (*v && k < sizeof location - 1) location[k++] = *v++;
                location[k] = 0;
            }
        }
        redirect = (info.status == 301 || info.status == 302 || info.status == 303 ||
                    info.status == 307 || info.status == 308) && location[0] && info.redirects < 5;
        if (redirect) {
            closesocket(sock);
            ++info.redirects;
            continue;
        }
        if (info.chunked) {
            for (;;) {
                if (getline_() < 0) break;
                size = number(line, 16);
                if (!size) {
                    while (getline_() > 0) {}       /* (the trailer) */
                    break;
                }
                if (deliver(body, ctx, size, 0)) break;
                getline_();                         /* (the chunk's CR LF) */
            }
        } else if (info.length >= 0) {
            deliver(body, ctx, (unsigned long)info.length, 0);
        } else {
            deliver(body, ctx, 0, 1);
        }
        closesocket(sock);
        return info.status;
    }
}

__fastcall__ const http_info_t *http_info(void) { return &info; }
#endif
