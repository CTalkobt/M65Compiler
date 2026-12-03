/* tls_hw.c — <tls.h> on a real MEGA65, reported to the PC (#878)
 *
 * 1. A TLS 1.3 handshake with openssl s_server on the PC (its address the
 *    first argument, else -DPC_IP; port 4568), each secret logged as a
 *    key log line (compare with s_server -keylogfile), then GET / (s_server
 *    -www answers with a page) and its first lines.
 * 2. The same with a real site (example.com, port 443, or the second
 *    argument): its status line and how much came.
 * Every step's result and time go to the PC by net_log (UDP 6666).
 *
 *     openssl s_server -accept 4568 -www -tls1_3 -key k.pem -cert c.pem \
 *         -keylogfile keys.txt
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/tls_hw.c -o tlshw.prg
 *     etherload -5 -r tlshw.prg
 */
#include <net.h>
#include <tls.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#ifdef SMALL_FRAMES
NET_FRAME_SIZE(590);                    /* 590-byte frames: 1.8 KB less */
#endif

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static char hex[70];
static unsigned char buf[256];

static const char *tohex(const unsigned char *p, unsigned char n) {
    static const char digits[] = "0123456789abcdef";
    unsigned char i;
    for (i = 0; i < n; i++) {
        hex[2 * i] = digits[p[i] >> 4];
        hex[2 * i + 1] = digits[p[i] & 15];
    }
    hex[2 * n] = 0;
    return hex;
}

/* the library's labels are ASCII: shown as they are (net_log takes the text as PETSCII) */
static void keylog(const char *label, const unsigned char cr[32], const unsigned char secret[32]) {
    static char l[40];
    unsigned char i;
    for (i = 0; label[i] && i < 39; i++) l[i] = label[i];
    l[i] = 0;
    net_log("KEY %s", l);
    net_log("  CR %s", tohex(cr, 32));
    net_log("  S  %s", tohex(secret, 32));
}

/* a TLS connection to ip:port as host; the request sent, the answer's start logged */
static void fetch(in_addr_t ip, unsigned int port, const char *host, const unsigned char *req, unsigned int req_len) {
    struct sockaddr_in a;
    tls_t t;
    signed int s, r;
    unsigned long t0, total = 0;
    unsigned int i, lines = 0, start;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = ip;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(s, (struct sockaddr *)&a, sizeof a)) {
        net_log("TCP CONNECT FAILED, ERRNO %d", errno);
        closesocket(s);
        return;
    }
    t0 = clock_us();
    r = tls_connect(&t, s, host);
    net_log("TLS_CONNECT %d ERRNO %d ALERT %u IN %lu MS", r, r ? errno : 0, t.alert, (clock_us() - t0) / 1000);
    if (r) {
        closesocket(s);
        return;
    }
    r = tls_send(&t, req, req_len);
    net_log("TLS_SEND %d", r);
    t0 = clock_us();
    for (;;) {
        r = tls_recv(&t, buf, sizeof buf - 1);
        if (r <= 0) break;
        if (total == 0) net_log("FIRST DATA AFTER %lu MS", (clock_us() - t0) / 1000);
        total += (unsigned long)r;
        for (start = 0, i = 0; i < (unsigned int)r && lines < 6; i++) {  /* the first lines */
            if (buf[i] == 10) {
                buf[i] = 0;
                net_log("| %s", (char *)buf + start);
                start = i + 1;
                lines++;
            }
        }
    }
    net_log("TLS_RECV END %d ERRNO %d ALERT %u; %lu BYTES IN %lu MS", r, r < 0 ? errno : 0, t.alert, total,
            (clock_us() - t0) / 1000);
    net_log("TLS_CLOSE %d", tls_close(&t));
    closesocket(s);
}

int main(int argc, char **argv) {
    static const unsigned char get_pc[] = a"GET / HTTP/1.0\r\n\r\n";
    static const unsigned char get_site[] = a"GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
    in_addr_t pc;
    struct hostent *h;
    in_addr_t ip;
    printf("\nTLS TEST, RESULTS TO THE PC (UDP 6666)\n");
    if (net_init() || net_dhcp()) {
        printf("NO NETWORK\n");
        return 1;
    }
    pc = inet_addr(argc > 1 ? argv[1] : PC_IP);
    net_log_to(pc, 6666);
    net_log("--- TLS_HW");
    tls_keylog = keylog;
    net_log("1. OPENSSL S_SERVER ON THE PC, PORT 4568");
    fetch(pc, 4568, "m65test", get_pc, sizeof get_pc - 1);
    tls_keylog = 0;
    net_log("2. EXAMPLE.COM, PORT 443");
    h = gethostbyname(argc > 2 ? argv[2] : "example.com");
    if (!h) {
        net_log("DNS FAILED, ERRNO %d", errno);
    } else {
        memcpy(&ip, h->h_addr_list[0], 4);
        fetch(ip, 443, "example.com", get_site, sizeof get_site - 1);
    }
    net_log("--END--");
    printf("DONE\n");
    return 0;
}
