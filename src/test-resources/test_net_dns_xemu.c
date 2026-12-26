/* test_net_dns_xemu.c — <net.h>'s DHCP, ARP and DNS additions (#899) on a
 * simulated network (the controller is this program's, as in
 * test_net_xemu.c): a router at 192.168.1.1 (02:00:00:00:00:01) is the DHCP
 * server and the second DNS server; the first DNS server, 8.8.4.4 (through
 * the router), never answers; 192.168.1.9 (02:00:00:00:00:09) answers ARP.
 * Built with NET_DHCP_PROBE.
 *   [0] net_dhcp: option 55 asks for 15; two DNS servers (option 6, 8
 *       bytes: net_info()->dns, dns2); the domain name (option 15) in
 *       PETSCII; the address probed (3 probes: sender 0) and announced (a
 *       gratuitous ARP: sender and target ours, target MAC 0, broadcast)
 *   [1] gethostbyname: the first server silent, the second try to the
 *       second server answered; net_dns_servers(0, gw): every try to it
 *   [2] 4 answers kept: example.com ([1]) and a, b, c.test, each asked
 *       once; a fifth (d.test) replaces one in turn (b's), asked again once
 *   [3] gethostbyaddr: the query (9.1.168.192.in-addr.arpa, type PTR), the
 *       name through a compression pointer, in PETSCII; h_addr, h_length;
 *       NXDOMAIN (ENOENT), a looping pointer (ENOENT), EINVAL, EAFNOSUPPORT
 *   [4] net_arp_probe: 192.168.1.9 answers (1), .200 nobody (0), .201
 *       another host probes for too (1); net_arp_announce after net_config
 *   [5] NET_DHCP_PROBE: offered .60 and .61, which another host has:
 *       DHCPDECLINE (option 50 the address, 54 the server), then .62 taken;
 *       every offer taken by another host: EADDRINUSE after 3 declines
 * Each check writes 1 at $C0C0 + i (0 when wrong); $AA after the last.
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_DHCP_PROBE;

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

static const unsigned char my_mac[6] = {0x02, 0x47, 0x53, 0x65, 0x65, 0x01};
static const unsigned char gw_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
static const unsigned char peer_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x09};
static const unsigned char other_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x0A};
static const unsigned char bmac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const unsigned char zmac[6] = {0, 0, 0, 0, 0, 0};
static const unsigned char gw_ip[4] = {192, 168, 1, 1};
static const unsigned char dead_ip[4] = {8, 8, 4, 4};
static const unsigned char peer_ip[4] = {192, 168, 1, 9};
static const unsigned char race_ip[4] = {192, 168, 1, 201};
static unsigned char me_ip[4] = {192, 168, 1, 50};

#define QN 6
#define FMAX 400
static unsigned char q[QN][FMAX];
static unsigned int qlen[QN];
static unsigned char qhead, qcount;
static unsigned char last[FMAX];
static unsigned int sent;

static unsigned char asked15;           /* DISCOVER's option 55 has 15 */
static unsigned char probes, probe_ok;  /* ARP probes seen, well formed (sender 0, target me_ip) */
static unsigned char announced;         /* gratuitous ARPs for me_ip */
static unsigned char q_dead, q_gw;      /* DNS queries to each server */
static unsigned char ptr_ok;            /* the PTR query as wanted */
static unsigned char declines, decline_ok;
static const unsigned char *offers;     /* the addresses offered in turn (the last octet) */
static unsigned char oi;
static unsigned char taken[4];          /* addresses another host answers ARP for */

static unsigned int g16(const unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }
static void p16(unsigned char *p, unsigned int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

static unsigned long sum16(const unsigned char *p, unsigned int n, unsigned long s) {
    while (n > 1) { s += g16(p); p += 2; n -= 2; }
    if (n) s += (unsigned int)p[0] << 8;
    return s;
}
static unsigned int fold(unsigned long s) {
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (unsigned int)~s;
}

static unsigned char *qnew(void) {
    unsigned char i = (unsigned char)((qhead + qcount) % QN);
    if (qcount == QN) return 0;
    qcount++;
    memset(q[i], 0, FMAX);
    qlen[i] = 0;
    return q[i];
}
static void qset(unsigned char *f, unsigned int len) {
    qlen[f == q[0] ? 0 : f == q[1] ? 1 : f == q[2] ? 2 : f == q[3] ? 3 : f == q[4] ? 4 : 5] = len;
}

/* a UDP datagram from sip:sport (smac) to dip:dport (dmac) queued */
static void put_udp(const unsigned char *smac, const unsigned char *dmac, const unsigned char *sip, unsigned int sport,
                    const unsigned char *dip, unsigned int dport, const unsigned char *data, unsigned int n) {
    unsigned char *f = qnew(), *ip, *u;
    unsigned long s;
    if (!f) return;
    memcpy(f, dmac, 6);
    memcpy(f + 6, smac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + 8 + n);
    ip[8] = 64;
    ip[9] = 17;
    memcpy(ip + 12, sip, 4);
    memcpy(ip + 16, dip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    u = ip + 20;
    p16(u, sport);
    p16(u + 2, dport);
    p16(u + 4, 8 + n);
    memcpy(u + 8, data, n);
    s = sum16(sip, 4, 0);
    s = sum16(dip, 4, s);
    s += 17 + 8 + n;
    p16(u + 6, fold(sum16(u, 8 + n, s)));
    qset(f, 14 + 20 + 8 + n);
}

static void put_arp(unsigned int op, const unsigned char *smac, const unsigned char *sip, const unsigned char *dmac,
                    const unsigned char *tmac, const unsigned char *tip) {
    unsigned char *f = qnew(), *a;
    if (!f) return;
    memcpy(f, dmac, 6);
    memcpy(f + 6, smac, 6);
    p16(f + 12, 0x0806);
    a = f + 14;
    p16(a, 1); p16(a + 2, 0x0800); a[4] = 6; a[5] = 4; p16(a + 6, op);
    memcpy(a + 8, smac, 6); memcpy(a + 14, sip, 4); memcpy(a + 18, tmac, 6); memcpy(a + 24, tip, 4);
    qset(f, 42);
}

/* a DHCP option's value in the message d (n bytes), or NULL */
static const unsigned char *dhcp_opt(const unsigned char *d, unsigned int n, unsigned char code) {
    const unsigned char *o = d + 240, *end = d + n;
    while (o < end && *o != 255) {
        if (*o == 0) { o++; continue; }
        if (*o == code) return o + 2;
        o += 2 + o[1];
    }
    return 0;
}

static int is_taken(const unsigned char *ip) {
    unsigned char i;
    if (ip[0] != 192 || ip[1] != 168 || ip[2] != 1) return 0;
    for (i = 0; i < 4; ++i)
        if (taken[i] && taken[i] == ip[3]) return 1;
    return 0;
}

/* the router's DHCP answer (type 2 OFFER, 5 ACK) to the request d */
static void dhcp_answer(const unsigned char *d, unsigned char type) {
    static unsigned char r[300];
    /* "home.Lan" in ASCII */
    static const unsigned char dom[8] = {0x68, 0x6F, 0x6D, 0x65, 0x2E, 0x4C, 0x61, 0x6E};
    unsigned char *o;
    memset(r, 0, sizeof r);
    r[0] = 2; r[1] = 1; r[2] = 6;
    memcpy(r + 4, d + 4, 4);
    me_ip[3] = offers[oi];
    memcpy(r + 16, me_ip, 4);
    memcpy(r + 28, d + 28, 16);
    r[236] = 99; r[237] = 130; r[238] = 83; r[239] = 99;
    o = r + 240;
    *o++ = 53; *o++ = 1; *o++ = type;
    *o++ = 54; *o++ = 4; memcpy(o, gw_ip, 4); o += 4;
    *o++ = 1; *o++ = 4; *o++ = 255; *o++ = 255; *o++ = 255; *o++ = 0;
    *o++ = 3; *o++ = 4; memcpy(o, gw_ip, 4); o += 4;
    *o++ = 6; *o++ = 8; memcpy(o, dead_ip, 4); memcpy(o + 4, gw_ip, 4); o += 8;
    *o++ = 15; *o++ = 8; memcpy(o, dom, 8); o += 8;
    *o++ = 51; *o++ = 4; *o++ = 0; *o++ = 0; *o++ = 0x02; *o++ = 0x58;
    *o++ = 255;
    put_udp(gw_mac, bmac, gw_ip, 67, bmac, 68, r, (unsigned int)(o - r));
}

/* a name of labels at d equal to the ASCII labels w (n bytes)? */
static int is_name(const unsigned char *d, const unsigned char *w, unsigned int n) { return !memcmp(d, w, n); }

/* the router's DNS answer to the query d (n bytes) */
static void dns_answer(const unsigned char *d, unsigned int n, const unsigned char *sip, unsigned int sport) {
    static unsigned char r[200];
    /* a.test - e.test, example.com (A); 9.1.168.192 / 66.1.168.192 .in-addr.arpa (PTR) */
    static const unsigned char xtest[7] = {1, 0x61, 4, 0x74, 0x65, 0x73, 0x74};
    static const unsigned char example[13] = {7, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 3, 0x63, 0x6F, 0x6D, 0};
    static const unsigned char ptr9[26] = {1, 0x39, 1, 0x31, 3, 0x31, 0x36, 0x38, 3, 0x31, 0x39, 0x32, 7, 0x69, 0x6E,
                                           0x2D, 0x61, 0x64, 0x64, 0x72, 4, 0x61, 0x72, 0x70, 0x61, 0};
    static const unsigned char ptr66[3] = {2, 0x36, 0x36};
    unsigned char *a = r + n, ok = 0;
    unsigned int qt;
    if (n < 17 || n > 150) return;
    memcpy(r, d, n);
    r[2] = 0x81;
    r[3] = 0x80;
    qt = g16(d + n - 4);
    a[0] = 0xC0; a[1] = 12;
    p16(a + 4, 1);
    a[6] = 0; a[7] = 0; a[8] = 0x0E; a[9] = 0x10;
    if (qt == 1 && ((n == 12 + 7 + 1 + 4 && d[12] == 1 && d[13] >= 0x61 && d[13] <= 0x65 && !memcmp(d + 14, xtest + 2, 5) &&
                     d[19] == 0) || is_name(d + 12, example, 13))) {
        p16(a + 2, 1);
        p16(a + 10, 4);
        a[12] = 10; a[13] = 0; a[14] = 0; a[15] = d[12] == 1 ? d[13] : 34;
        p16(r + 6, 1);
        put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n + 16);
        return;
    }
    if (qt == 12 && n == 12 + 26 + 4 && is_name(d + 12, ptr9, 26)) {
        ptr_ok = 1;
        p16(a + 2, 12);
        p16(a + 10, 7);                 /* "Peer" + a pointer to "in-addr.arpa" (offset 12 + 12) */
        a[12] = 4; a[13] = 0x50; a[14] = 0x65; a[15] = 0x65; a[16] = 0x72; a[17] = 0xC0; a[18] = 12 + 12;
        p16(r + 6, 1);
        put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n + 19);
        return;
    }
    if (qt == 12 && is_name(d + 12, ptr66, 3)) {
        p16(a + 2, 12);
        p16(a + 10, 2);                 /* a pointer to itself */
        a[12] = 0xC0; a[13] = (unsigned char)(n + 12);
        p16(r + 6, 1);
        put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n + 14);
        return;
    }
    (void)ok;
    r[3] = 0x83;                        /* NXDOMAIN */
    put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n);
}

/* ---- the controller ---- */

unsigned char __net_drv_init(unsigned char *mac) {
    memcpy(mac, my_mac, 6);
    return 0;
}

unsigned int __net_drv_recv(unsigned char *buf) {
    unsigned int n;
    if (!qcount) return 0;
    n = qlen[qhead];
    memcpy(buf, q[qhead], n);
    qhead = (unsigned char)((qhead + 1) % QN);
    qcount--;
    return n;
}

unsigned char __net_drv_send(const unsigned char *buf, unsigned int len) {
    const unsigned char *ip = buf + 14, *u, *a = buf + 14;
    memcpy(last, buf, len < FMAX ? len : FMAX);
    sent++;
    if (g16(buf + 12) == 0x0806) {
        if (g16(a + 6) != 1) return 1;
        if (!memcmp(a + 14, "\0\0\0\0", 4)) {          /* a probe */
            probes++;
            if (!memcmp(buf, bmac, 6) && !memcmp(a + 18, zmac, 6) && !memcmp(a + 8, my_mac, 6)) probe_ok++;
            if (is_taken(a + 24) || !memcmp(a + 24, peer_ip, 4))
                put_arp(2, peer_mac, a + 24, my_mac, my_mac, (const unsigned char *)"\0\0\0\0");
            else if (!memcmp(a + 24, race_ip, 4))
                put_arp(1, other_mac, (const unsigned char *)"\0\0\0\0", bmac, zmac, race_ip);
            return 1;
        }
        if (!memcmp(a + 14, a + 24, 4)) {               /* a gratuitous ARP */
            if (!memcmp(buf, bmac, 6) && !memcmp(a + 18, zmac, 6) && !memcmp(a + 14, me_ip, 4)) announced++;
            return 1;
        }
        if (!memcmp(a + 24, gw_ip, 4)) put_arp(2, gw_mac, gw_ip, buf + 6, buf + 22, buf + 28);
        return 1;
    }
    if (g16(buf + 12) != 0x0800 || ip[9] != 17) return 1;
    u = ip + 20;
    if (g16(u + 2) == 67) {
        const unsigned char *d = u + 8, *t, *l;
        unsigned int n = g16(u + 4) - 8;
        unsigned char i;
        t = dhcp_opt(d, n, 53);
        if (!t) return 1;
        if (*t == 1) {
            l = dhcp_opt(d, n, 55);
            if (l)
                for (i = 0; i < l[-1]; ++i)
                    if (l[i] == 15) asked15 = 1;
            dhcp_answer(d, 2);
        } else if (*t == 3) {
            dhcp_answer(d, 5);
        } else if (*t == 4) {
            const unsigned char *r = dhcp_opt(d, n, 50), *sv = dhcp_opt(d, n, 54);
            declines++;
            if (r && sv && !memcmp(r, me_ip, 4) && !memcmp(sv, gw_ip, 4) && !dhcp_opt(d, n, 55)) decline_ok++;
            if (offers[oi + 1]) oi++;
        }
        return 1;
    }
    if (g16(u + 2) == 53) {
        if (!memcmp(ip + 16, dead_ip, 4)) { q_dead++; return 1; }
        if (!memcmp(ip + 16, gw_ip, 4)) { q_gw++; dns_answer(u + 8, g16(u + 4) - 8, ip + 12, g16(u)); }
    }
    return 1;
}

static void drain(void) {
    unsigned char i;
    for (i = 0; i < 10; ++i) net_poll();
}

static const unsigned char offers1[2] = {50, 0};
static const unsigned char offers2[4] = {60, 61, 62, 0};
static const unsigned char offers3[4] = {60, 61, 60, 0};

int main(void) {
    const net_info_t *ni = net_info();
    struct hostent *h;
    unsigned char a[4];
    unsigned char ok, n0, i;
    static char nm[7] = "a.test";

    net_timeout(100);
    offers = offers1;
    oi = 0;
    ok = net_init() == 0 && net_dhcp() == 0;
    ok = ok && asked15 && !memcmp(&ni->ip, me_ip, 4) && !memcmp(&ni->dns, dead_ip, 4) && !memcmp(&ni->dns2, gw_ip, 4);
    ok = ok && ni->domain && !strcmp(ni->domain, "home.Lan");
    ok = ok && probes == 3 && probe_ok == 3 && announced == 1;
    RESULT(0) = ok;

    drain();
    h = gethostbyname("example.com");
    ok = h && (unsigned char)h->h_addr[3] == 34 && q_dead == 1 && q_gw == 1;
    net_dns_servers(0, *(const in_addr_t *)gw_ip);
    h = gethostbyname("nosuch.test");
    ok = ok && !h && errno == ENOENT && q_dead == 1 && q_gw == 2;
    RESULT(1) = ok;

    n0 = q_gw;                          /* kept: example.com ([1]), then a, b, c.test */
    for (i = 0; i < 3; ++i) {
        nm[0] = 'a' + i;
        h = gethostbyname(nm);
        ok = ok && h && (unsigned char)h->h_addr[3] == 0x61 + i;
    }
    ok = ok && q_gw == n0 + 3;
    for (i = 0; i < 4; ++i) {           /* all 4 kept: no query */
        nm[0] = 'a' + i;
        h = gethostbyname(i < 3 ? nm : "example.com");
        ok = ok && h;
    }
    ok = ok && q_gw == n0 + 3;
    nm[0] = 'd';                        /* a fifth: one replaced (in turn: b's) */
    h = gethostbyname(nm);
    ok = ok && h && (unsigned char)h->h_addr[3] == 0x64 && q_gw == n0 + 4;
    for (i = 0; i < 4; ++i) {           /* b asked again, the others kept */
        nm[0] = 'a' + i;
        h = gethostbyname(i < 3 ? nm : "example.com");
        ok = ok && h;
    }
    ok = ok && q_gw == n0 + 5;
    RESULT(2) = ok;

    memcpy(a, peer_ip, 4);
    h = gethostbyaddr(a, 4, AF_INET);
    ok = h && ptr_ok && !strcmp(h->h_name, "Peer.in-addr.arpa") && h->h_addrtype == AF_INET && h->h_length == 4 &&
         !memcmp(h->h_addr, peer_ip, 4) && !h->h_addr_list[1];
    a[3] = 77;
    ok = ok && !gethostbyaddr(a, 4, AF_INET) && errno == ENOENT;
    a[3] = 66;
    ok = ok && !gethostbyaddr(a, 4, AF_INET) && errno == ENOENT;
    ok = ok && !gethostbyaddr(a, 3, AF_INET) && errno == EINVAL;
    ok = ok && !gethostbyaddr(a, 4, 10) && errno == EAFNOSUPPORT;
    RESULT(3) = ok;

    probes = probe_ok = 0;
    ok = net_arp_probe(*(const in_addr_t *)peer_ip) == 1;
    a[3] = 200;
    ok = ok && net_arp_probe(*(const in_addr_t *)a) == 0 && probes == 4;
    ok = ok && net_arp_probe(*(const in_addr_t *)race_ip) == 1;
    me_ip[3] = 70;
    net_config(*(const in_addr_t *)me_ip, inet_addr("255.255.255.0"), *(const in_addr_t *)gw_ip, 0);
    ok = ok && !ni->dns2 && !ni->domain;
    announced = 0;
    net_arp_announce();
    ok = ok && announced == 1 && !memcmp(last + 38, me_ip, 4);
    RESULT(4) = ok;

    taken[0] = 60;
    taken[1] = 61;
    offers = offers2;
    oi = 0;
    declines = decline_ok = 0;
    ok = net_dhcp() == 0 && declines == 2 && decline_ok == 2 && ni->ip == *(const in_addr_t *)me_ip && me_ip[3] == 62;
    offers = offers3;
    oi = 0;
    declines = decline_ok = 0;
    errno = 0;
    ok = ok && net_dhcp() == -1 && errno == EADDRINUSE && declines == 3 && decline_ok == 3 && !ni->ip;
    RESULT(5) = ok;

    RESULT(6) = 0xAA;
    return 0;
}
