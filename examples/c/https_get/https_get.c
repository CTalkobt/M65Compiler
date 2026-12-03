/* https_get.c — a page over HTTPS: <tls.h> (TLS 1.3) over <net.h>'s TCP
 *
 *     RUN "HTTPSGET" : REM EXAMPLE.COM/
 *     RUN "HTTPSGET" : REM WWW.EXAMPLE.ORG/INDEX.HTML
 *
 * The host and path come from the BASIC line after ":REM" (main's argc /
 * argv). It starts the network (DHCP), looks the host up (DNS), connects to
 * port 443, runs the TLS handshake (about 3.5 s: two X25519s), sends an
 * HTTP/1.0 GET (no chunked encoding to undo) and prints the response, the
 * headers then the page, until the server closes. The server's certificate
 * is not checked (see <tls.h>).
 *
 * Bank 0 is tight with the TLS client and the network stack: NET_FRAME_SIZE(590)
 * keeps <net.h>'s frame buffers small (1.8 KB less), and the program prints
 * with putchar and a small number routine instead of printf (whose
 * formatter is 1.8 KB).
 * -DHTTPS_LOG='"a.b.c.d"' also sends each line printed to that PC as a UDP
 * datagram to port 6666 (as net_log, without its formatter), and
 * -DHOST='"example.com"' gets a page when there is no BASIC line
 * (etherload -r).
 */
#include <net.h>
#include <tls.h>
#include <stdio.h>                      /* (putchar) */
#include <string.h>
#include <errno.h>
#include <time.h>

NET_FRAME_SIZE(590);

static char line[200];
static unsigned char nline;
static char req[260];
static unsigned char buf[256];
static tls_t t;

static void outs(const char *p) {
    while (*p) putchar(*p++);
}

static void outn(unsigned long v) {
    char d[11];
    unsigned char i = 10;
    d[10] = 0;
    do {
        d[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    outs(d + i);
}

/* errno, then a new line */
static void err(const char *what) {
    outs(what);
    outs(" (errno ");
    outn((unsigned long)errno);
    outs(")\n");
}

#ifdef HTTPS_LOG
static signed int log_s = -1;
static struct sockaddr_in log_to;
static char log_buf[200];
static char to_ascii(char c);

/* a line to the PC (UDP 6666), in ASCII */
static void log_line(const char *p) {
    unsigned char n = 0;
    if (log_s < 0) return;
    while (p[n] && n < sizeof log_buf - 1) {
        log_buf[n] = to_ascii(p[n]);
        n++;
    }
    log_buf[n++] = 10;
    sendto(log_s, log_buf, n, 0, (struct sockaddr *)&log_to, sizeof log_to);
}
#endif

/* the line so far printed (and logged); a new one begun */
static void flush(void) {
    line[nline] = 0;
    outs(line);
    putchar('\n');
#ifdef HTTPS_LOG
    log_line(line);
#endif
    nline = 0;
}

/* a PETSCII character in ASCII: letters swap case (PETSCII $41 is 'a') */
static char to_ascii(char c) {
    unsigned char u = (unsigned char)c;
    if (u >= 0x41 && u <= 0x5A) return (char)(u + 0x20);
    if (u >= 0xC1 && u <= 0xDA) return (char)(u - 0x80);
    return c;
}

/* an ASCII character in PETSCII, for the screen */
static char to_petscii(unsigned char u) {
    if (u >= 0x61 && u <= 0x7A) return (char)(u - 0x20);
    if (u >= 0x41 && u <= 0x5A) return (char)(u + 0x80);
    return (char)u;
}

static unsigned int put(unsigned int at, const char *s, unsigned char ascii) {
    while (*s && at < sizeof req - 1) req[at++] = ascii ? to_ascii(*s++) : *s++;
    return at;
}

int main(int argc, char **argv) {
    static char host[100];
    const char *url, *path;
    struct hostent *h;
    struct sockaddr_in a;
    signed int s, n, i;
    unsigned int k, len;
    unsigned long total = 0;
    clock_t t0;

    putchar(14);
    url = argc > 1 && argv[1][0] ? argv[1] : 0;
#ifdef HOST
    if (!url) url = HOST;
#endif
    if (!url) {
        outs("usage: RUN \"HTTPSGET\" : REM host/path\n");
        outs("  e.g. RUN \"HTTPSGET\" : REM EXAMPLE.COM/\n");
        return 1;
    }
    path = strchr(url, '/');
    len = path ? (unsigned int)(path - url) : strlen(url);
    if (len >= sizeof host) len = sizeof host - 1;
    memcpy(host, url, len);
    host[len] = 0;
    if (!path) path = "/";

    outs("dhcp...");
    if (net_init() || net_dhcp()) {
        err(" no network");
        return 1;
    }
#ifdef HTTPS_LOG
    log_s = socket(AF_INET, SOCK_DGRAM, 0);
    log_to.sin_family = AF_INET;
    log_to.sin_port = htons(6666);
    log_to.sin_addr.s_addr = inet_addr(HTTPS_LOG);
    log_line("--- HTTPS_GET");
#endif
    h = gethostbyname(host);
    if (!h) {
        err(" unknown host");
        return 1;
    }
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(443);
    memcpy(&a.sin_addr.s_addr, h->h_addr_list[0], 4);
    putchar(' ');
    outs(inet_ntoa(a.sin_addr));
    outs(", tls...");
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) {
        err(" no connection");
        return 1;
    }
    t0 = clock();
    if (tls_connect(&t, s, host)) {
        outs(" alert ");
        outn(t.alert);
        err(", handshake failed");
        closesocket(s);
        return 1;
    }
    putchar(' ');
    outn((clock() - t0) * 1000 / CLOCKS_PER_SEC);
    outs(" ms\n");

    k = put(0, (const char *)a"GET ", 0);   /* (the fixed text: ASCII bytes) */
    k = put(k, path, 1);
    k = put(k, (const char *)a" HTTP/1.0\r\nHost: ", 0);
    k = put(k, host, 1);
    k = put(k, (const char *)a"\r\nUser-Agent: MEGA65\r\nConnection: close\r\n\r\n", 0);
    if (tls_send(&t, req, k) < 0) {
        err("send failed");
        return 1;
    }
    while ((n = tls_recv(&t, buf, sizeof buf)) > 0) {
        total += (unsigned long)n;
        for (i = 0; i < n; i++) {
            if (buf[i] == 10 || nline >= sizeof line - 1) flush();
            if (buf[i] >= 32 && buf[i] < 127) line[nline++] = to_petscii(buf[i]);
        }
    }
    if (nline) flush();
    outs("-- ");
    outn(total);
    outs(n < 0 ? " bytes, then an error\n" : " bytes\n");
#ifdef HTTPS_LOG
    log_line(n < 0 ? "-- AN ERROR AT THE END --END--" : "-- CLOSED BY THE SERVER --END--");
#endif
    tls_close(&t);
    closesocket(s);
    return 0;
}
