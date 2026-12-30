/* test_http_xemu.c — <http.h>'s http_get (#880) against tcp_sim.h's HTTP
 * server (TCP_SIM_HTTP): the router 192.168.1.1 answers each path with a
 * canned response, 60 bytes a segment, then closes. (Real servers, HTTPS
 * and redirects to them: on a MEGA65, examples/mega65/c/wget.)
 *   0 Content-Length: the body (bytes after it ignored), the headers to
 *     http_header, the request's lines
 *   1 chunked: a chunk extension, a trailer
 *   2 no length: the body to the server's close
 *   3 redirects: 301 to a path, 302 to another port (Host with it)
 *   4 a redirect loop: stopped after 5, the 302 returned
 *   5 the body callback stopping it
 *   6 a 300-byte body over several segments and reads
 *   7 not HTTP: EPROTO
 *   8 bad URLs: EINVAL
 *   9 https:// without HTTP_HTTPS: EPROTONOSUPPORT
 *  10 a 404 and its body
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#define TCP_SIM_HTTP
#include "tcp_sim.h"
#include <http.h>

#pragma encoding ascii

static char big[360];
static unsigned char got[400];
static unsigned int ngot;
static unsigned char stop_after;
static unsigned char hdrs;
static char first[40];

static const char *http_sim_answer(const char *path, unsigned int port) {
    (void)port;
    if (!strcmp(path, "/len")) return "HTTP/1.1 200 OK\r\nContent-Length: 10\r\nX-Other: y\r\n\r\n0123456789EXTRA";
    if (!strcmp(path, "/chunk"))
        return "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;ext=1\r\nhello\r\n1A\r\n "
               "abcdefghijklmnopqrstuvwxy\r\n0\r\nTrailer-X: x\r\n\r\n";
    if (!strcmp(path, "/close")) return "HTTP/1.0 200 OK\r\n\r\nuntil the close";
    if (!strcmp(path, "/r1")) return "HTTP/1.1 301 Moved\r\nLocation: /r2\r\nContent-Length: 3\r\n\r\nxyz";
    if (!strcmp(path, "/r2")) return "HTTP/1.1 302 Found\r\nLocation: http://192.168.1.1:8080/len\r\n\r\n";
    if (!strcmp(path, "/loop")) return "HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 0\r\n\r\n";
    if (!strcmp(path, "/big")) return big;
    if (!strcmp(path, "/junk")) return "SSH-2.0-nothing\r\n\r\n";
    if (!strcmp(path, "/404")) return "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\nnope";
    return "HTTP/1.1 500 Unknown\r\nContent-Length: 0\r\n\r\n";
}

static signed int body(void *ctx, const unsigned char *d, unsigned int n) {
    (void)ctx;
    while (n && ngot < sizeof got) {
        got[ngot++] = *d++;
        n--;
    }
    return stop_after;
}

static void header(void *ctx, const char *line) {
    (void)ctx;
    if (!hdrs) strncpy(first, line, sizeof first - 1);
    hdrs++;
}

static signed int get(const char *url) {
    ngot = 0;
    hdrs = 0;
    first[0] = 0;
    return http_get(url, body, 0);
}

static unsigned char body_is(const char *s) {
    unsigned int n = strlen(s);
    return ngot == n && !memcmp(got, s, n);
}

int main(void) {
    unsigned char i, ok;
    unsigned int k;
    const http_info_t *in = http_info();
    for (i = 0; i < 12; i++) RESULT(i) = 0;
    strcpy(big, "HTTP/1.1 200 OK\r\nContent-Length: 300\r\n\r\n");
    k = strlen(big);
    for (i = 0; i < 150; i++) {
        big[k++] = (char)('a' + i % 26);
        big[k++] = (char)('0' + i % 10);
    }
    big[k] = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);
    http_header = header;

    /* [0] */
    ok = get("http://192.168.1.1/len") == 200 && body_is("0123456789") && in->length == 10 && in->received == 10 &&
         !in->chunked && !in->redirects && hdrs == 4 && !strcmp(first, "HTTP/1.1 200 OK") &&
         !memcmp(http_req, "GET /len HTTP/1.1\r\nHost: 192.168.1.1\r\n", 38) &&
         strstr(http_req, "\r\nConnection: close\r\n") && strstr(http_req, "\r\nUser-Agent: ");
    RESULT(0) = ok;

    /* [1] */
    ok = get("192.168.1.1/chunk") == 200 && body_is("hello abcdefghijklmnopqrstuvwxy") && in->chunked &&
         in->received == 31 && in->length == -1;
    RESULT(1) = ok;

    /* [2] */
    ok = get("http://192.168.1.1/close") == 200 && body_is("until the close") && in->length == -1;
    RESULT(2) = ok;

    /* [3] */
    ok = get("http://192.168.1.1/r1") == 200 && in->redirects == 2 && body_is("0123456789") &&
         !memcmp(http_req, "GET /len HTTP/1.1\r\nHost: 192.168.1.1:8080\r\n", 43) && pr.port == 8080;
    RESULT(3) = ok;

    /* [4] */
    ok = get("http://192.168.1.1/loop") == 302 && in->redirects == 5;
    RESULT(4) = ok;

    /* [5] */
    stop_after = 1;
    ok = get("http://192.168.1.1/big") == 200 && ngot > 0 && ngot < 300 && in->received == ngot;
    stop_after = 0;
    RESULT(5) = ok;

    /* [6] */
    ok = get("http://192.168.1.1/big") == 200 && ngot == 300 && in->received == 300;
    for (k = 0; k < 150 && ok; k++)
        if (got[2 * k] != (unsigned char)('a' + k % 26) || got[2 * k + 1] != (unsigned char)('0' + k % 10)) ok = 0;
    RESULT(6) = ok;

    /* [7] */
    errno = 0;
    ok = get("http://192.168.1.1/junk") == -1 && errno == EPROTO;
    RESULT(7) = ok;

    /* [8] */
    errno = 0;
    ok = get("http:///nohost") == -1 && errno == EINVAL;
    errno = 0;
    ok = ok && get("http://192.168.1.1:0/") == -1 && errno == EINVAL;
    errno = 0;
    ok = ok && get("http://a234567890123456789012345678901234567890123456789012345678901234567890/") == -1 &&
         errno == EINVAL;
    RESULT(8) = ok;

    /* [9] */
    errno = 0;
    ok = get("https://192.168.1.1/len") == -1 && errno == EPROTONOSUPPORT;
    RESULT(9) = ok;

    /* [10] */
    ok = get("http://192.168.1.1/404") == 404 && body_is("nope");
    RESULT(10) = ok;

    RESULT(11) = 0xAA;
    return 0;
}
