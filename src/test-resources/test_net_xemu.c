/* test_net_xemu.c — <net.h> (#855) on a simulated network
 *
 * The controller is this program's (__net_drv_init / _recv / _send defined
 * here, so the library's net_drv.c is not linked): frames the stack sends
 * are kept and answered by a router at 192.168.1.1 (02:00:00:00:00:01),
 * which is also the DHCP server (offering 192.168.1.50, mask /24, lease 600 s)
 * and the DNS server (example.com is 93.184.216.34; nosuch.test does not
 * exist), and echoes UDP on port 7; frames for the stack are queued here.
 * Checksums are made and checked with this program's own code.
 *   [0] net_init: the MAC; inet_addr, inet_ntoa, htons, htonl
 *   [1] net_dhcp: DISCOVER, OFFER, REQUEST (the offered address, the
 *       server's id), ACK: the address, mask, gateway, DNS, lease
 *   [2] ARP: a request for our address answered; one for another ignored
 *   [3] ICMP: an echo request answered (data, id, sequence, checksums)
 *   [4] UDP: sendto the router's echo port (ARP for it first), recvfrom
 *       the answer and its sender; the sent datagram's checksums
 *   [5] UDP to a bound port; a connected socket takes only its peer's
 *   [6] non-blocking EAGAIN; a blocking recv's ETIMEDOUT (net_timeout)
 *   [7] gethostbyname: example.com, "10.1.2.3", nosuch.test (ENOENT)
 *   [8] an address off our network goes to the gateway's MAC
 *   [9] frames dropped: a bad IP checksum, a fragment, another MAC's
 *  [10] NET_MAX_SOCKETS sockets, then EMFILE (the last one's ring: an echo);
 *       TCP not linked; EBADF; a port in use. Run again with -DTEST_NSK=12
 *       -DTEST_NBUF=1024: NET_SOCKETS (#883)
 *  [11] net_sntp (#879): DHCP's NTP server (option 42) asked by default; the
 *       request (version 4, client); an answer for another request and an
 *       unsynchronized one ignored; the time as time_t (since 2000) and
 *       nanoseconds; NTP's era 1 (after 2036); ETIMEDOUT, the request sent again
 *  [12] ICMP errors (#881): port unreachable for a connected UDP socket
 *       (ECONNREFUSED once, then EAGAIN; an unconnected one passes it over),
 *       net_icmp_error's arguments; net_ping_ttl(1): time exceeded from the
 *       router; TTL 64 again: the echo reply; host unreachable for a ping
 *  [13] (#884) net_hostname's option 12 in DISCOVER and REQUEST ([1] set it);
 *       DNS: answers kept (the same name in another case, no query),
 *       each for its TTL (1 s: asked again after it; 4 kept, #899); net_release: DHCPRELEASE
 *       to the server (ciaddr ours, the server id), the address dropped, EINVAL
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E AA
 */
#ifdef TEST_NSK                         /* (#883: run again with other sizes) */
#define NET_MAX_SOCKETS TEST_NSK
#define NET_SOCK_BUF TEST_NBUF
#endif
#include <net.h>
#ifdef TEST_NSK
NET_SOCKETS(TEST_NSK, TEST_NBUF);
#endif
#include <string.h>
#include <errno.h>
#include <time.h>

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

static const unsigned char my_mac[6] = {0x02, 0x47, 0x53, 0x65, 0x65, 0x01};
static const unsigned char gw_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
static const unsigned char gw_ip[4] = {192, 168, 1, 1};
static const unsigned char me_ip[4] = {192, 168, 1, 50};
static const unsigned char peer_ip[4] = {192, 168, 1, 9};
static const unsigned char peer_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x09};
static const unsigned char bmac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/* ---- the frames ---- */
static unsigned int g16(const unsigned char *p);

#define QN 6
#define FMAX 400
static unsigned char q[QN][FMAX];
static unsigned int qlen[QN];
static unsigned char qhead, qcount;
static unsigned char last[FMAX];        /* the last frame the stack sent */
static unsigned int lastlen, sent;
static unsigned char dhcp_seen[4];      /* DISCOVER, REQUEST counts; the request's option 50 ok, 54 ok */
static unsigned char host_seen;         /* DISCOVER and REQUEST with option 12 "mega65" (bits 0, 1) */
static unsigned char release_seen;      /* DHCPRELEASEs, ciaddr ours and the server id */
static unsigned char dns_reqs;          /* DNS queries */
static unsigned char dns_ttl = 1;       /* one.test's TTL (s) */
static unsigned char quiet;             /* the router answers nothing */
static unsigned long ntp_sec;
static const unsigned char far_ip[4] = {8, 8, 8, 8};     /* off our network: through the router */
static const unsigned char gone_ip[4] = {10, 9, 9, 9};   /* the router cannot reach it */
/* net_icmp_error's last call (#881) */
static unsigned char ie_calls, ie_type, ie_code, ie_proto;
static unsigned int ie_dport, ie_len;
static in_addr_t ie_from;

__fastcall__ void net_icmp_error(in_addr_t from, unsigned char type, unsigned char code,
                                 const unsigned char *orig, unsigned int len) {
    ie_calls++;
    ie_from = from;
    ie_type = type;
    ie_code = code;
    ie_proto = orig[9];
    ie_dport = g16(orig + 20 + 2);
    ie_len = len;
}           /* the router's NTP time (seconds since 1900) */
static unsigned char ntp_reqs, ntp_req_ok;   /* requests the router saw, well formed */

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

/* an IPv4 datagram of protocol proto from sip (the router's MAC) to us queued */
static void put_ip(const unsigned char *sip, unsigned char proto, const unsigned char *data, unsigned int n) {
    unsigned char *f = qnew(), *ip;
    if (!f) return;
    memcpy(f, my_mac, 6);
    memcpy(f + 6, gw_mac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + n);
    ip[8] = 60;
    ip[9] = proto;
    memcpy(ip + 12, sip, 4);
    memcpy(ip + 16, me_ip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    memcpy(ip + 20, data, n);
    qset(f, 14 + 20 + n);
}

/* the router's ICMP error (type, code) for the datagram orig the stack sent:
   its header and 8 bytes of its data */
static void put_icmp_err(unsigned char type, unsigned char code, const unsigned char *orig) {
    static unsigned char m[36];
    memset(m, 0, 8);
    m[0] = type;
    m[1] = code;
    memcpy(m + 8, orig, 28);
    p16(m + 2, fold(sum16(m, 36, 0)));
    put_ip(gw_ip, 1, m, 36);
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

/* the router's DHCP answer (type 2 OFFER, 5 ACK) to the request d */
static void dhcp_answer(const unsigned char *d, unsigned char type) {
    static unsigned char r[300];
    unsigned char *o;
    memset(r, 0, sizeof r);
    r[0] = 2; r[1] = 1; r[2] = 6;
    memcpy(r + 4, d + 4, 4);            /* xid */
    memcpy(r + 16, me_ip, 4);           /* yiaddr */
    memcpy(r + 28, d + 28, 16);
    r[236] = 99; r[237] = 130; r[238] = 83; r[239] = 99;
    o = r + 240;
    *o++ = 53; *o++ = 1; *o++ = type;
    *o++ = 54; *o++ = 4; memcpy(o, gw_ip, 4); o += 4;
    *o++ = 1; *o++ = 4; *o++ = 255; *o++ = 255; *o++ = 255; *o++ = 0;
    *o++ = 3; *o++ = 4; memcpy(o, gw_ip, 4); o += 4;
    *o++ = 6; *o++ = 4; memcpy(o, gw_ip, 4); o += 4;
    *o++ = 42; *o++ = 8; memcpy(o, gw_ip, 4); memcpy(o + 4, peer_ip, 4); o += 8;  /* NTP: the first taken */
    *o++ = 51; *o++ = 4; *o++ = 0; *o++ = 0; *o++ = 0x02; *o++ = 0x58;     /* 600 s */
    *o++ = 255;
    put_udp(gw_mac, bmac, gw_ip, 67, (const unsigned char *)"\xFF\xFF\xFF\xFF", 68, r, (unsigned int)(o - r));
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

/* the DNS answer to the query d (n bytes) */
static void dns_answer(const unsigned char *d, unsigned int n, const unsigned char *sip, unsigned int sport) {
    static unsigned char r[200];
    /* "example.com" as DNS puts it: ASCII (cc45's string literals are PETSCII) */
    static const unsigned char want[] = {7, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 3, 0x63, 0x6F, 0x6D, 0};
    /* "one.test" (#884: TTL dns_ttl, 10.0.0.1) */
    static const unsigned char one[] = {3, 0x6F, 0x6E, 0x65, 4, 0x74, 0x65, 0x73, 0x74, 0};
    unsigned char is_one;
    if (n > 150) return;
    dns_reqs++;
    memcpy(r, d, n);
    r[2] = 0x81;                        /* a response, RD */
    is_one = n >= 12 + sizeof one && !memcmp(d + 12, one, sizeof one);
    if (is_one || (n >= 12 + sizeof want && !memcmp(d + 12, want, sizeof want))) {
        unsigned char *a = r + n;
        r[3] = 0x80;                    /* RA, no error */
        p16(r + 6, 1);
        a[0] = 0xC0; a[1] = 12;         /* the question's name */
        p16(a + 2, 1); p16(a + 4, 1);
        a[6] = 0; a[7] = 0; a[8] = 0x0E; a[9] = 0x10;
        if (is_one) { a[8] = 0; a[9] = dns_ttl; }
        p16(a + 10, 4);
        a[12] = 93; a[13] = 184; a[14] = 216; a[15] = 34;
        if (is_one) { a[12] = 10; a[13] = 0; a[14] = 0; a[15] = 1; }
        put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n + 16);
    } else {
        r[3] = 0x83;                    /* NXDOMAIN */
        put_udp(gw_mac, my_mac, gw_ip, 53, sip, sport, r, n);
    }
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
    const unsigned char *ip = buf + 14, *u;
    memcpy(last, buf, len < FMAX ? len : FMAX);
    lastlen = len;
    sent++;
    if (quiet) return 1;
    if (g16(buf + 12) == 0x0806) {      /* ARP: the router answers for itself */
        if (g16(buf + 20) == 1 && !memcmp(buf + 38, gw_ip, 4))
            put_arp(2, gw_mac, gw_ip, buf + 6, buf + 22, buf + 28);
        return 1;
    }
    if (g16(buf + 12) == 0x0800 && ip[9] == 1 && ip[20] == 8 && memcmp(ip + 16, me_ip, 4)) {
        /* an echo request through the router: its TTL run out here, the
           address unreachable, or the reply from far away */
        if (ip[8] == 1) {
            put_icmp_err(11, 0, ip);
        } else if (!memcmp(ip + 16, gone_ip, 4)) {
            put_icmp_err(3, 1, ip);
        } else {
            static unsigned char e[64];
            unsigned int n = g16(ip + 2) - 20;
            if (n > sizeof e) return 1;
            memcpy(e, ip + 20, n);
            e[0] = 0;
            e[2] = e[3] = 0;
            p16(e + 2, fold(sum16(e, n, 0)));
            put_ip(ip + 16, 1, e, n);
        }
        return 1;
    }
    if (g16(buf + 12) != 0x0800 || ip[9] != 17) return 1;
    u = ip + 20;
    if (!memcmp(ip + 16, gw_ip, 4) && g16(u + 2) == 9) {     /* a closed port */
        put_icmp_err(3, 3, ip);
        return 1;
    }
    if (g16(u + 2) == 67) {             /* DHCP */
        const unsigned char *d = u + 8, *t;
        unsigned int n = g16(u + 4) - 8;
        t = dhcp_opt(d, n, 53);
        {
            /* "mega65" as ASCII (cc45's literals are PETSCII) */
            static const unsigned char name[] = {6, 0x6D, 0x65, 0x67, 0x61, 0x36, 0x35};
            const unsigned char *h = dhcp_opt(d, n, 12);
            if (t && h && !memcmp(h - 1, name, 7)) host_seen |= *t == 1 ? 1 : *t == 3 ? 2 : 4;
        }
        if (t && *t == 7) {
            const unsigned char *o54 = dhcp_opt(d, n, 54);
            if (!memcmp(d + 12, me_ip, 4) && o54 && !memcmp(o54, gw_ip, 4) && !dhcp_opt(d, n, 50) &&
                !memcmp(ip + 16, gw_ip, 4))
                release_seen++;
        } else if (t && *t == 1) {
            dhcp_seen[0]++;
            dhcp_answer(d, 2);
        } else if (t && *t == 3) {
            const unsigned char *o50 = dhcp_opt(d, n, 50), *o54 = dhcp_opt(d, n, 54);
            dhcp_seen[1]++;
            if (o50 && !memcmp(o50, me_ip, 4)) dhcp_seen[2] = 1;
            if (o54 && !memcmp(o54, gw_ip, 4)) dhcp_seen[3] = 1;
            dhcp_answer(d, 5);
        }
    } else if (!memcmp(ip + 16, gw_ip, 4) && g16(u + 2) == 53) {
        dns_answer(u + 8, g16(u + 4) - 8, ip + 12, g16(u));
    } else if (!memcmp(ip + 16, gw_ip, 4) && g16(u + 2) == 123) {
        /* NTP: an answer for another request, an unsynchronized one, then ours */
        static unsigned char r[48];
        const unsigned char *d = u + 8;
        ntp_reqs++;
        if (g16(u + 4) == 8 + 48 && d[0] == 0x23) ntp_req_ok++;
        memset(r, 0, 48);
        r[0] = 0x24;                    /* LI 0, version 4, mode 4 (server) */
        r[1] = 2;                       /* stratum */
        memcpy(r + 24, d + 40, 8);      /* originate: the request's transmit time */
        r[40] = (unsigned char)(ntp_sec >> 24); r[41] = (unsigned char)(ntp_sec >> 16);
        r[42] = (unsigned char)(ntp_sec >> 8); r[43] = (unsigned char)ntp_sec;
        r[44] = 0x80;                   /* + 0.5 s */
        r[24] ^= 1;
        put_udp(gw_mac, my_mac, gw_ip, 123, ip + 12, g16(u), r, 48);
        r[24] ^= 1;
        r[1] = 0;                       /* a kiss-o'-death */
        put_udp(gw_mac, my_mac, gw_ip, 123, ip + 12, g16(u), r, 48);
        r[1] = 2;
        put_udp(gw_mac, my_mac, gw_ip, 123, ip + 12, g16(u), r, 48);
    } else if (!memcmp(ip + 16, gw_ip, 4) && g16(u + 2) == 7) {
        put_udp(gw_mac, my_mac, gw_ip, 7, ip + 12, g16(u), u + 8, g16(u + 4) - 8);
    }
    return 1;
}

/* ---- checks ---- */

static unsigned char ip_ok(const unsigned char *f) {
    return f[14] == 0x45 && !fold(sum16(f + 14, 20, 0));
}

static unsigned char udp_ok(const unsigned char *f) {
    const unsigned char *ip = f + 14, *u = ip + 20;
    unsigned int n = g16(u + 4);
    unsigned long s = sum16(ip + 12, 8, 0) + 17 + n;
    return !fold(sum16(u, n, s));
}

static void drain(void) {
    unsigned char i;
    for (i = 0; i < 4; i++) net_poll();
}

int main(void) {
    unsigned char i, ok, buf[64];
    signed int s, s2, n, socks[NET_MAX_SOCKETS];
    struct sockaddr_in a, from;
    socklen_t fl;
    struct hostent *h;
    const net_info_t *ni;
    for (i = 0; i < 15; i++) RESULT(i) = 0;

    /* [0] */
    ok = net_init() == 0;
    ni = net_info();
    ok = ok && !memcmp(ni->mac, my_mac, 6) && ni->ip == 0;
    {
        struct in_addr x;
        x.s_addr = inet_addr("192.168.1.50");
        ok = ok && !memcmp(&x.s_addr, me_ip, 4) && !strcmp(inet_ntoa(x), "192.168.1.50") &&
             inet_addr("1.2.3") == INADDR_NONE && inet_addr("1.2.3.256") == INADDR_NONE &&
             htons(0x1234) == 0x3412 && htonl(0x11223344UL) == 0x44332211UL;
    }
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    net_hostname("MEGA65");             /* (checked in [13]) */
    ok = net_dhcp() == 0;
    ok = ok && !memcmp(&ni->ip, me_ip, 4) && !memcmp(&ni->gateway, gw_ip, 4) && !memcmp(&ni->dns, gw_ip, 4) &&
         ni->mask == inet_addr("255.255.255.0") && dhcp_seen[0] == 1 && dhcp_seen[1] == 1 && dhcp_seen[2] && dhcp_seen[3];
    net_poll();
    ok = ok && ni->lease > 590 && ni->lease <= 600;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    sent = 0;
    put_arp(1, peer_mac, peer_ip, bmac, (const unsigned char *)"\0\0\0\0\0\0", me_ip);
    drain();
    ok = sent == 1 && g16(last + 12) == 0x0806 && g16(last + 20) == 2 && !memcmp(last, peer_mac, 6) &&
         !memcmp(last + 22, my_mac, 6) && !memcmp(last + 28, me_ip, 4) && !memcmp(last + 32, peer_mac, 6) &&
         !memcmp(last + 38, peer_ip, 4);
    sent = 0;
    put_arp(1, peer_mac, peer_ip, bmac, (const unsigned char *)"\0\0\0\0\0\0", gw_ip);
    drain();
    ok = ok && sent == 0;
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    {
        unsigned char *f = qnew(), *ip, *c;
        memcpy(f, my_mac, 6); memcpy(f + 6, peer_mac, 6); p16(f + 12, 0x0800);
        ip = f + 14;
        ip[0] = 0x45; p16(ip + 2, 20 + 8 + 4); ip[8] = 64; ip[9] = 1;
        memcpy(ip + 12, peer_ip, 4); memcpy(ip + 16, me_ip, 4);
        p16(ip + 10, fold(sum16(ip, 20, 0)));
        c = ip + 20;
        c[0] = 8; p16(c + 4, 0x1234); p16(c + 6, 7); c[8] = 'p'; c[9] = 'i'; c[10] = 'n'; c[11] = 'g';
        p16(c + 2, fold(sum16(c, 12, 0)));
        qset(f, 14 + 32);
        sent = 0;
        drain();
        c = last + 34;
        ok = sent == 1 && ip_ok(last) && last[23] == 1 && !memcmp(last + 30, peer_ip, 4) && !memcmp(last, peer_mac, 6) &&
             c[0] == 0 && g16(c + 4) == 0x1234 && g16(c + 6) == 7 && !memcmp(c + 8, "ping", 4) && !fold(sum16(c, 12, 0));
    }
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(7);
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    n = sendto(s, "hello", 5, 0, (struct sockaddr *)&a, sizeof a);
    ok = s >= 0 && n == 5 && ip_ok(last) && udp_ok(last) && !memcmp(last, gw_mac, 6) && g16(last + 36) == 7;
    fl = sizeof from;
    memset(buf, 0, sizeof buf);
    n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
    ok = ok && n == 5 && !memcmp(buf, "hello", 5) && from.sin_port == htons(7) && !memcmp(&from.sin_addr.s_addr, gw_ip, 4);
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    s2 = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(5000);
    ok = bind(s2, (struct sockaddr *)&a, sizeof a) == 0;
    put_udp(peer_mac, my_mac, peer_ip, 1234, me_ip, 5000, (const unsigned char *)"abc", 3);
    fl = sizeof from;
    n = recvfrom(s2, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
    ok = ok && n == 3 && !memcmp(buf, "abc", 3) && from.sin_port == htons(1234) && !memcmp(&from.sin_addr.s_addr, peer_ip, 4);
    /* connected to the router's port 7: the peer's datagram is not taken */
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    a.sin_port = htons(7);
    ok = ok && connect(s2, (struct sockaddr *)&a, sizeof a) == 0;
    net_nonblock(s2, 1);
    put_udp(peer_mac, my_mac, peer_ip, 1234, me_ip, 5000, (const unsigned char *)"xyz", 3);
    ok = ok && recv(s2, buf, sizeof buf, 0) < 0 && errno == EAGAIN;
    ok = ok && send(s2, "ok", 2, 0) == 2;
    n = recv(s2, buf, sizeof buf, 0);
    ok = ok && n == 2 && !memcmp(buf, "ok", 2);
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    net_nonblock(s, 1);
    ok = recvfrom(s, buf, sizeof buf, 0, 0, 0) < 0 && errno == EAGAIN;
    net_nonblock(s, 0);
    net_timeout(10);
    ok = ok && recvfrom(s, buf, sizeof buf, 0, 0, 0) < 0 && errno == ETIMEDOUT;
    net_timeout(250);
    RESULT(6) = ok ? 7 : 0;

    /* [7] */
    h = gethostbyname("example.com");
    ok = h && h->h_length == 4 && (unsigned char)h->h_addr[0] == 93 && (unsigned char)h->h_addr[3] == 34;
    h = gethostbyname("10.1.2.3");
    ok = ok && h && (unsigned char)h->h_addr[0] == 10 && (unsigned char)h->h_addr[3] == 3;
    h = gethostbyname("nosuch.test");
    ok = ok && !h && errno == ENOENT;
    RESULT(7) = ok ? 8 : 0;

    /* [8] */
    quiet = 1;
    a.sin_port = htons(53);
    a.sin_addr.s_addr = inet_addr("8.8.8.8");
    n = sendto(s, "q", 1, 0, (struct sockaddr *)&a, sizeof a);
    ok = n == 1 && !memcmp(last, gw_mac, 6) && last[30] == 8 && last[33] == 8;
    quiet = 0;
    RESULT(8) = ok ? 9 : 0;

    /* [9] */
    {
        unsigned char *f;
        sent = 0;
        put_udp(peer_mac, my_mac, peer_ip, 1, me_ip, 5000, (const unsigned char *)"x", 1);
        f = q[(qhead + qcount - 1) % QN];
        f[14 + 10] ^= 0x55;             /* a bad IP checksum */
        put_udp(peer_mac, my_mac, peer_ip, 1, me_ip, 5000, (const unsigned char *)"y", 1);
        f = q[(qhead + qcount - 1) % QN];
        f[14 + 6] = 0x20;               /* MF: a fragment */
        f[14 + 10] = f[14 + 11] = 0;
        p16(f + 14 + 10, fold(sum16(f + 14, 20, 0)));
        put_udp(peer_mac, peer_mac, peer_ip, 1, me_ip, 5000, (const unsigned char *)"z", 1);  /* another MAC */
        net_nonblock(s2, 1);
        drain();
        ok = recv(s2, buf, sizeof buf, 0) < 0 && sent == 0;
    }
    RESULT(9) = ok ? 10 : 0;

    /* [10] */
    {
        signed int extra[NET_MAX_SOCKETS];
        unsigned char k = 0;
        for (i = 2; i < NET_MAX_SOCKETS; i++) extra[k++] = socket(AF_INET, SOCK_DGRAM, 0);
        ok = socket(AF_INET, SOCK_DGRAM, 0) < 0 && errno == EMFILE;
        if (k) {                        /* the last socket's ring (the top of the block): an echo */
            memset(&a, 0, sizeof a);
            a.sin_family = AF_INET;
            a.sin_port = htons(7);
            memcpy(&a.sin_addr.s_addr, gw_ip, 4);
            ok = ok && extra[k - 1] == NET_MAX_SOCKETS - 1 &&
                 sendto(extra[k - 1], "top", 3, 0, (struct sockaddr *)&a, sizeof a) == 3 &&
                 recvfrom(extra[k - 1], buf, sizeof buf, 0, 0, 0) == 3 && !memcmp(buf, "top", 3);
        }
        ok = ok && socket(AF_INET, 1, 0) < 0;      /* (SOCK_STREAM's value: naming it would link TCP) */
        while (k) ok = ok && closesocket(extra[--k]) == 0;
        ok = ok && closesocket(s) == 0 && closesocket(s) < 0 && errno == EBADF;
        s = socket(AF_INET, SOCK_DGRAM, 0);
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(5000);           /* s2's */
        ok = ok && s >= 0 && bind(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == EADDRINUSE;
        closesocket(s);
        closesocket(s2);
    }
    RESULT(10) = ok ? 11 : 0;

    /* [11] */
    {
        struct timespec ts;
        ok = !memcmp(&ni->ntp, gw_ip, 4);
        ntp_sec = 3155673600UL + 849700000UL;       /* 2026-12-04, time_t 849700000 */
        ok = ok && net_sntp(0, &ts) == 0 && ntp_reqs == 1 && ntp_req_ok == 1 &&
             ts.tv_sec == 849700000L && ts.tv_nsec >= 500000000L && ts.tv_nsec < 600000000L;
        ntp_sec = 0x1000;                           /* 2036's wrap past: era 1 */
        ok = ok && net_sntp("192.168.1.1", &ts) == 0 && ts.tv_sec == (time_t)(0x1000UL - 3155673600UL) &&
             ts.tv_sec > 1139000000L;
        quiet = 1;
        sent = 0;
        net_timeout(80);                            /* 1.6 s: sent twice */
        ok = ok && net_sntp("192.168.1.1", &ts) < 0 && errno == ETIMEDOUT && sent == 2 && last[14 + 20 + 3] == 123;
        quiet = 0;
        net_timeout(250);
        /* (every socket closed again) */
        for (i = 0; i < NET_MAX_SOCKETS; i++) socks[i] = socket(AF_INET, SOCK_DGRAM, 0);
        ok = ok && socks[NET_MAX_SOCKETS - 1] >= 0;
        for (i = 0; i < NET_MAX_SOCKETS; i++) closesocket(socks[i]);
    }
    RESULT(11) = ok ? 12 : 0;

    /* [12] */
    {
        signed long rtt;
        net_ping_reply_t rep;
        s = socket(AF_INET, SOCK_DGRAM, 0);
        s2 = socket(AF_INET, SOCK_DGRAM, 0);
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(9);
        memcpy(&a.sin_addr.s_addr, gw_ip, 4);
        ok = connect(s, (struct sockaddr *)&a, sizeof a) == 0 && send(s, "x", 1, 0) == 1;
        net_nonblock(s, 1);
        ok = ok && recv(s, buf, sizeof buf, 0) < 0 && errno == ECONNREFUSED;
        ok = ok && recv(s, buf, sizeof buf, 0) < 0 && errno == EAGAIN;
        ok = ok && ie_calls == 1 && !memcmp(&ie_from, gw_ip, 4) && ie_type == 3 && ie_code == 3 && ie_proto == 17 &&
             ie_dport == 9 && ie_len == 28;
        /* unconnected: the error is not its */
        net_nonblock(s2, 1);
        ok = ok && sendto(s2, "y", 1, 0, (struct sockaddr *)&a, sizeof a) == 1;
        ok = ok && recv(s2, buf, sizeof buf, 0) < 0 && errno == EAGAIN && ie_calls == 2;
        closesocket(s);
        closesocket(s2);
        RESULT(12) = ok ? 1 : 0;        /* (in parts: a value per step while it runs) */

        net_ping_ttl(1);
        rtt = net_ping(*(const in_addr_t *)far_ip, 8, &rep);
        ok = ok && rtt >= 0 && rep.type == NET_ICMP_TIME_EXCEEDED && rep.code == 0 &&
             !memcmp(&rep.from, gw_ip, 4) && rep.size == 0 && last[14 + 8] == 1 && ie_calls == 3 && ie_proto == 1;
        RESULT(12) = ok ? 2 : 0;
        net_ping_ttl(0);
        rtt = net_ping(*(const in_addr_t *)far_ip, 8, &rep);
        ok = ok && rtt >= 0 && rep.type == NET_ICMP_ECHO_REPLY && !memcmp(&rep.from, far_ip, 4) && rep.size == 8 &&
             last[14 + 8] == 64;
        RESULT(12) = ok ? 3 : 0;
        rtt = net_ping(*(const in_addr_t *)gone_ip, 8, &rep);
        ok = ok && rtt >= 0 && rep.type == NET_ICMP_UNREACH && rep.code == NET_UNREACH_HOST && !memcmp(&rep.from, gw_ip, 4);
    }
    RESULT(12) = ok ? 13 : 0;

    /* [13] */
    ok = (host_seen & 3) == 3;
    dns_reqs = 0;
    h = gethostbyname("example.com");   /* kept from [7] (3600 s): no query */
    ok = ok && h && (unsigned char)h->h_addr[0] == 93 && dns_reqs == 0;
    h = gethostbyname("EXAMPLE.COM");
    ok = ok && h && (unsigned char)h->h_addr[3] == 34 && dns_reqs == 0;
    RESULT(13) = ok ? 1 : 0;
    h = gethostbyname("one.test");      /* TTL 1 s */
    ok = ok && h && (unsigned char)h->h_addr[0] == 10 && (unsigned char)h->h_addr[3] == 1 && dns_reqs == 1;
    h = gethostbyname("one.test");
    ok = ok && h && (unsigned char)h->h_addr[3] == 1 && dns_reqs == 1;
    h = gethostbyname("nosuch.test");   /* (not kept: the last answer stays) */
    ok = ok && !h && dns_reqs == 2;
    h = gethostbyname("one.test");
    ok = ok && h && dns_reqs == 2;
    RESULT(13) = ok ? 2 : 0;
    {
        clock_t t0 = clock();
        while (clock() - t0 < CLOCKS_PER_SEC + 10) {
        }
    }
    h = gethostbyname("one.test");      /* past its TTL: asked again */
    ok = ok && h && (unsigned char)h->h_addr[3] == 1 && dns_reqs == 3;
    h = gethostbyname("example.com");   /* (still kept: 4 answers are, #899) */
    ok = ok && h && (unsigned char)h->h_addr[0] == 93 && dns_reqs == 3;
    RESULT(13) = ok ? 3 : 0;
    ok = ok && net_release() == 0 && release_seen == 1 && ni->ip == 0 && ni->lease == 0;
    ok = ok && net_release() < 0 && errno == EINVAL && release_seen == 1;
    RESULT(13) = ok ? 14 : 0;

    RESULT(14) = 0xAA;
    return 0;
}
