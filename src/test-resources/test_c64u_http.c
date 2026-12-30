// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64u_http.c - <http.h>'s http_get on a C64 Ultimate (#1241;
// stdlib/http_u64.c over the network target's sockets). -DPORT=n: the HTTP
// server test_c64u_net.sh starts on 127.0.0.1 port n: a redirect to a
// chunked body, a Content-Length body, a body ended by the close, a 404.
// Without it: https:// refused, a refused connection.
#include <http.h>
#include <errno.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)
#define S_(x) #x
#define S(x) S_(x)

static char got[32];
static unsigned int len;
static unsigned char lines, statusline;

static signed int collect(void *ctx, const unsigned char *data, unsigned int n) {
    (void)ctx;
    while (n-- && len < sizeof got) got[len++] = (char)*data++;
    return 0;
}

static void header(void *ctx, const char *line) {
    (void)ctx;
    if (!lines++) statusline = !memcmp(line, a"HTTP/1.", 7);
}

static unsigned char fetch(const char *url, signed int status, const char *body, unsigned int n) {
    len = 0;
    memset(got, 0, sizeof got);
    return http_get(url, collect, 0) == status && len == n && !memcmp(got, body, n);
}

int main(void) {
    const http_info_t *i;
    net_init();
    OUT[0] = http_get("https://example.com/", collect, 0) == -1 && errno == EPROTONOSUPPORT;
    OUT[1] = http_get("http://127.0.0.1:1/", collect, 0) == -1 && errno == ECONNREFUSED;
#ifdef PORT
    http_header = header;
    // (plain literals are PETSCII: "/redirect" is sent as ASCII)
    OUT[2] = fetch("127.0.0.1:" S(PORT) "/redirect", 200, a"hello, ultimate", 15) &&
             (i = http_info())->redirects == 1 && i->chunked && i->received == 15 && statusline;
    OUT[3] = fetch("http://127.0.0.1:" S(PORT) "/length", 200, a"0123456789", 10) &&
             (i = http_info())->length == 10 && !i->chunked && !i->redirects;
    OUT[4] = fetch("http://127.0.0.1:" S(PORT) "/close", 200, a"to the close", 12) && http_info()->length == -1;
    OUT[5] = fetch("http://127.0.0.1:" S(PORT) "/nothing", 404, a"no", 2);
#else
    OUT[2] = OUT[3] = OUT[4] = OUT[5] = 1;
#endif
    OUT[6] = 1;
    OUT[7] = 0xAA;
    return 0;
}
