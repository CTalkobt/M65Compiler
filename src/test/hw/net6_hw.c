/* net6_hw.c — <net.h>'s IPv6 (#889) against a real network: helper6.py on
 * the PC (UDP 4567 and TCP 4568 over IPv6: echoes and requests; UDP 6666
 * over IPv4: this program's log). DHCP first (for the log), then:
 *   -DPART=1: net_slaac (the configuration logged); net_ping6 to the router,
 *     the PC and 2001:4860:4860::8888, and the PC pinging us (ICMPv6 echo
 *     answered; also to ff02::1); a traceroute (net_ping6_hops);
 *     gethostbyname2 (example.com, ipv6.google.com); UDP echo with the PC
 *     (1, 500 and 1000 bytes); net_join6: the PC's datagram to the group
 *     taken, not after net_leave6.
 *   -DPART=2: net_slaac; TCP over IPv6: 3000 bytes echoed by the PC; HEAD /
 *     to example.com's AAAA, the status line; listen on [::]:4601 and the
 *     PC connects (100 bytes each way).
 * -DPC_IP (IPv4, the log) and -DPC_IP6 (the PC's global IPv6 address):
 * run_net6_hw.sh finds both, starts helper6.py and runs the two parts.
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#if !defined(PC_IP) || !defined(PC_IP6)
#error "build with -DPC_IP=\"a.b.c.d\" -DPC_IP6=\"the PC's global IPv6 address\" (run_net6_hw.sh does)"
#endif
#ifndef PART
#define PART 1
#endif

#if PART == 1
static unsigned char buf[1100];
#else
static unsigned char buf[520];
#define CHUNK 500
#endif
static char txt[INET6_ADDRSTRLEN];
static struct sockaddr_in6 pc6;
static signed int u;
static unsigned int fails;

static const char *a6(const void *a) { return inet_ntop(AF_INET6, a, txt, sizeof txt); }

static void verdict(const char *what, int ok) {
    if (!ok) fails++;
    net_log("%s %s", ok ? "PASS" : "FAIL", what);
}

/* a request to the helper: D6 <what> [args] */
static void ask(unsigned char what, const void *arg, unsigned int n) {
    buf[0] = 0xD6;
    buf[1] = what;
    if (n) memcpy(buf + 2, arg, n);
    pc6.sin6_port = htons(4567);
    sendto(u, buf, 2 + n, 0, (struct sockaddr *)&pc6, sizeof pc6);
}

static signed int wait_datagram(signed int s, unsigned int frames) {
    clock_t t0 = clock();
    signed int n;
    while (clock() - t0 < frames) {
        n = recv(s, buf, sizeof buf, 0);
        if (n > 0) return n;
        net_poll();
    }
    return -1;
}

static void setup(void) {
    const net6_info_t *i;
    signed int r;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- NET6_HW PART %d", PART);
    r = net_slaac();
    i = net_info6();
    net_log("SLAAC %d ERRNO %d", r, r ? errno : 0);
    net_log(" LL %s", a6(&i->ll));
    net_log(" ADDR %s/%d", a6(&i->addr), i->prefix_len);
    net_log(" GW %s", a6(&i->gw));
    net_log(" DNS %s", a6(&i->dns));
    net_log(" MTU %u HOPS %d", i->mtu, i->hop_limit);
    verdict("SLAAC: A GLOBAL ADDRESS AND A ROUTER", r == 0 && !IN6_IS_ADDR_UNSPECIFIED(&i->addr) &&
                                                   !IN6_IS_ADDR_UNSPECIFIED(&i->gw));
    memset(&pc6, 0, sizeof pc6);
    pc6.sin6_family = AF_INET6;
    inet_pton(AF_INET6, PC_IP6, &pc6.sin6_addr);
    u = socket(AF_INET6, SOCK_DGRAM, 0);
    net_nonblock(u, 1);
}

#if PART == 1
static int ping(const char *what, const struct in6_addr *to) {
    net_ping6_reply_t r;
    signed long us;
    unsigned char i, ok = 0;
    for (i = 0; i < 3; ++i) {
        us = net_ping6(to, 56, &r);
        if (us >= 0)
            net_log(" %s: %ld US TYPE %d FROM %s HOPS %d", what, us, r.type, a6(&r.from), r.hops);
        else
            net_log(" %s: ERRNO %d", what, errno);
        if (us >= 0 && r.type == NET_ICMP6_ECHO_REPLY) ok++;
    }
    return ok >= 2;
}

int main(void) {
    struct in6_addr g8, grp;
    struct sockaddr_in6 from, a;
    socklen_t fl;
    struct hostent *h;
    net_ping6_reply_t r;
    signed long us;
    signed int n, s, j;
    unsigned int k, sizes[3] = { 1, 500, 1000 };
    unsigned char hop;
    if (net_init()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- NET6_HW START (BEFORE DHCP)");
    if (net_dhcp()) { net_log("DHCP FAILED, ERRNO %d", errno); net_log("--END--"); return 1; }
    setup();
    inet_pton(AF_INET6, "2001:4860:4860::8888", &g8);
    verdict("PING6 THE ROUTER", ping("ROUTER", &net_info6()->gw));
    verdict("PING6 THE PC", ping("PC", &pc6.sin6_addr));
    verdict("PING6 2001:4860:4860::8888", ping("GOOGLE", &g8));

    /* the PC pings our addresses and ff02::1, and says how many answered */
    ask(1, &net_info6()->addr, 16);
    ask(2, &net_info6()->ll, 16);
    for (k = 0; k < 2; ++k) {
        n = wait_datagram(u, 600);
        net_log(" PC PING %d: %d", n > 2 ? buf[1] : -1, n > 2 ? buf[2] : -1);
        verdict("THE PC'S PING ANSWERED", n > 2 && buf[2] >= 2);
    }

    net_log("TRACEROUTE 2001:4860:4860::8888");
    for (hop = 1; hop <= 12; ++hop) {
        net_ping6_hops(hop);
        us = net_ping6(&g8, 32, &r);
        if (us < 0) { net_log(" %d *", hop); continue; }
        net_log(" %d %s %ld US TYPE %d", hop, a6(&r.from), us, r.type);
        if (r.type == NET_ICMP6_ECHO_REPLY) break;
    }
    net_ping6_hops(0);
    verdict("TRACEROUTE REACHES IT", hop <= 12);

    h = gethostbyname2("example.com", AF_INET6);
    net_log("EXAMPLE.COM: %s (ERRNO %d)", h ? a6(h->h_addr) : "-", h ? 0 : errno);
    verdict("GETHOSTBYNAME2 EXAMPLE.COM", h != 0);
    h = gethostbyname2("ipv6.google.com", AF_INET6);
    net_log("IPV6.GOOGLE.COM: %s (ERRNO %d)", h ? a6(h->h_addr) : "-", h ? 0 : errno);
    verdict("GETHOSTBYNAME2 IPV6.GOOGLE.COM (A CNAME)", h != 0);

    for (k = 0; k < 3; ++k) {
        unsigned int z = sizes[k], m;
        for (m = 0; m < z; ++m) buf[m] = (unsigned char)(m * 7 + k);
        buf[0] = 0xE6;
        pc6.sin6_port = htons(4567);
        n = sendto(u, buf, z, 0, (struct sockaddr *)&pc6, sizeof pc6);
        memset(buf, 0, z);
        fl = sizeof from;
        {
            clock_t t0 = clock();
            do { net_poll(); n = recvfrom(u, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl); }
            while (n < 0 && clock() - t0 < 200);
        }
        for (m = 1; m < z && n == (signed int)z; ++m)
            if (buf[m] != (unsigned char)(m * 7 + k)) n = -2;
        net_log(" UDP6 ECHO %u: %d FROM %s", z, n, a6(&from.sin6_addr));
        verdict("UDP6 ECHO", n == (signed int)z && from.sin6_family == AF_INET6);
    }

    inet_pton(AF_INET6, "ff02::4d36", &grp);
    s = socket(AF_INET6, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin6_family = AF_INET6;
    a.sin6_port = htons(4602);
    bind(s, (struct sockaddr *)&a, sizeof a);
    net_nonblock(s, 1);
    j = net_join6(&grp);
    ask(3, 0, 0);
    n = wait_datagram(s, 150);
    net_log(" JOIN6 %d: %d BYTES FROM THE GROUP (12 WANTED)", j, n);
    verdict("NET_JOIN6: THE GROUP'S DATAGRAM", j == 0 && n == 12);
    j = net_leave6(&grp);
    ask(3, 0, 0);
    n = wait_datagram(s, 150);
    net_log(" LEAVE6 %d: %d BYTES (NONE WANTED)", j, n);
    verdict("NET_LEAVE6: NONE AFTER", j == 0 && n < 0);
    closesocket(s);

    net_log("%u FAILED", fails);
    net_log("--END--");
    return 0;
}
#else
static signed int recv_all(signed int s, unsigned char *b, unsigned int n) {
    unsigned int got = 0;
    signed int r;
    while (got < n) {
        r = recv(s, b + got, n - got, 0);
        if (r <= 0) return got ? (signed int)got : r;
        got += r;
    }
    return got;
}

int main(void) {
    struct sockaddr_in6 a, from;
    socklen_t fl;
    struct hostent *h;
    signed int s, l, c, n;
    unsigned int k, bad;
    /* in ASCII: cc45's string literals are PETSCII */
    static const unsigned char head[] = { 0x48, 0x45, 0x41, 0x44, 0x20, 0x2F, 0x20, 0x48, 0x54, 0x54, 0x50, 0x2F, 0x31, 0x2E, 0x30, 0x0D, 0x0A, 0x48, 0x6F, 0x73, 0x74, 0x3A, 0x20, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 0x2E, 0x63, 0x6F, 0x6D, 0x0D, 0x0A, 0x0D, 0x0A };
    static const unsigned char http1[7] = { 0x48, 0x54, 0x54, 0x50, 0x2F, 0x31, 0x2E };   /* "HTTP/1." */
    if (net_init()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- NET6_HW START (BEFORE DHCP)");
    if (net_dhcp()) { net_log("DHCP FAILED, ERRNO %d", errno); net_log("--END--"); return 1; }
    setup();

    s = socket(AF_INET6, SOCK_STREAM, 0);
    pc6.sin6_port = htons(4568);
    n = connect(s, (struct sockaddr *)&pc6, sizeof pc6);
    net_log("TCP6 CONNECT TO THE PC: %d ERRNO %d", n, n ? errno : 0);
    for (k = 0, bad = 0; k < 3000 && n == 0; k += CHUNK) {
        unsigned int m;
        for (m = 0; m < CHUNK; ++m) buf[m] = (unsigned char)(k + m * 3);
        if (send(s, buf, CHUNK, 0) != CHUNK) { bad++; break; }
        memset(buf, 0, CHUNK);
        if (recv_all(s, buf, CHUNK) != CHUNK) { bad++; break; }
        for (m = 0; m < CHUNK; ++m) if (buf[m] != (unsigned char)(k + m * 3)) { bad++; break; }
    }
    closesocket(s);
    verdict("TCP6: 3000 BYTES ECHOED BY THE PC", n == 0 && !bad);

    h = gethostbyname2("example.com", AF_INET6);
    s = socket(AF_INET6, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin6_family = AF_INET6;
    a.sin6_port = htons(80);
    if (h) memcpy(&a.sin6_addr, h->h_addr, 16);
    n = h ? connect(s, (struct sockaddr *)&a, sizeof a) : -1;
    net_log("EXAMPLE.COM [%s]:80 CONNECT %d ERRNO %d", h ? a6(h->h_addr) : "-", n, n ? errno : 0);
    if (n == 0) {
        send(s, head, sizeof head, 0);
        n = recv_all(s, buf, 12);
        net_log(" %d BYTES: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X", n, buf[0], buf[1], buf[2],
                buf[3], buf[4], buf[5], buf[6], buf[7], buf[8], buf[9], buf[10], buf[11]);
    }
    closesocket(s);
    verdict("HTTP OVER IPV6: HTTP/1.x STATUS", n == 12 && !memcmp(buf, http1, 7));

    l = socket(AF_INET6, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin6_family = AF_INET6;
    a.sin6_port = htons(4601);
    n = bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1);
    ask(4, &net_info6()->addr, 16);
    fl = sizeof from;
    c = n ? -1 : accept(l, (struct sockaddr *)&from, &fl);
    net_log("ACCEPT %d FROM [%s]:%u", c, c >= 0 ? a6(&from.sin6_addr) : "-", c >= 0 ? ntohs(from.sin6_port) : 0);
    n = c >= 0 ? recv_all(c, buf, 100) : -1;
    for (k = 0, bad = 0; k < 100 && n == 100; ++k) if (buf[k] != (unsigned char)k) bad++;
    if (c >= 0) send(c, buf, 100, 0);
    if (c >= 0) closesocket(c);
    closesocket(l);
    verdict("LISTEN / ACCEPT OVER IPV6: 100 BYTES IN (THE PC CHECKS THE ECHO)", n == 100 && !bad);
    {
        signed int m = wait_datagram(u, 300);
        net_log(" THE PC: %s", m > 2 && buf[2] ? "ECHO OK" : "NO ECHO");
    }

    net_log("%u FAILED", fails);
    net_log("--END--");
    return 0;
}
#endif
