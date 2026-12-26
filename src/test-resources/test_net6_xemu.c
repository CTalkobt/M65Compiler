/* test_net6_xemu.c — <net.h>'s IPv6 core (#889 step 2) on a simulated network
 *
 * The controller is this program's (__net_drv_init / _recv / _send): frames
 * the stack sends are checked (every ICMPv6 checksum) and answered by a
 * router, fe80::1 (02:00:00:00:00:01), which advertises the prefix
 * 2001:db8:1::/64, a DNS server and an MTU, and answers solicitations for
 * itself; 2001:db8:1::bad is another host's (its DAD answered);
 * 2001:db8:1::9 (02:00:00:00:00:09) answers when asked; frames for the stack
 * are queued here. Results at $C0C0 (01 = pass):
 *   [0] net_slaac: DAD for the link-local address (an NS from ::, hop
 *       limit 255, to its solicited-node group), an MLDv2 report (router
 *       alert, hop limit 1), a router solicitation with our MAC; then the
 *       global address from the prefix, the router, DNS, MTU, hop limit
 *   [1] an NS for our address answered (solicited, override, our MAC, to
 *       the router's MAC); one with hop limit 64, and one for another
 *       address, not answered
 *   [2] echo requests answered: to the global address from off the link
 *       (through the router's MAC), to the link-local one; the data kept
 *   [3] dropped: a bad checksum, another destination, a fragment, a
 *       multicast source, a payload longer than the frame; a hop-by-hop
 *       header passed over (answered)
 *   [4] sending: to a neighbor not known (an NS with our MAC; 0 until its
 *       NA, then 1 to its MAC), off the link through the router (learnt from
 *       the advertisement), to a group (33:33:...), too long (EMSGSIZE)
 *   [5] net_config6: an address another host has (EADDRINUSE); a fixed
 *       address, router and DNS (the link-local address kept)
 *   [6] an MLD query answered with a report
 *   [7] net_ping6 (step 3): a reply from off the link (its data, hop limit,
 *       sequence); time exceeded with net_ping6_hops(1); address
 *       unreachable; packet too big; a silent address (ETIMEDOUT); EMSGSIZE
 *   [8] UDP over IPv6 (step 4): sendto the router's echo port and recvfrom
 *       its answer (a sockaddr_in6: family, port, address; 28); a short
 *       sockaddr (EINVAL); too long (EMSGSIZE); bound to [::]:5000, a
 *       datagram taken with its sender, one without a checksum dropped;
 *       connected: its peer's only; ::ffff:a.b.c.d goes by IPv4 (ARP)
 *   [9] $AA sentinel
 */
#include <net.h>
#include <errno.h>
#include <string.h>
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)

/* the core's sender (net6_int.h), tested directly: no sockets yet */
__fastcall__ signed char __net6_out(unsigned char *f, const unsigned char *dst, unsigned char nh,
                                    unsigned int len, const unsigned char *mac);
extern unsigned char __net_tx[];

#define QN 6
#define FMAX 200
static const unsigned char my_mac[6] = { 0x02, 0x47, 0x53, 0x65, 0x65, 0x01 };
static const unsigned char r_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
static const unsigned char p_mac[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x09 };
static unsigned char r_ll[16], my_ll[16], my_ga[16], far6[16], peer[16], taken[16], allnodes[16], prefix_dns[16];
static unsigned char gone6[16], quiet6[16];

static unsigned char q[QN][FMAX];
static unsigned int qlen[QN];
static unsigned char qhead, qcount;
static unsigned char last[FMAX];                /* the last frame the stack sent */
static unsigned int lastlen, sent;
static unsigned char dad_ns, mld, rs, rs_ok, bad_sum, peer_on, ns_peer;
static unsigned char last_na[FMAX];
static unsigned char udp_n;
static unsigned char na_n;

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
/* an upper-layer checksum over IPv6's pseudo-header */
static unsigned int csum6(const unsigned char *ip, const unsigned char *u, unsigned int n, unsigned char nh) {
    return fold(sum16(u, n, sum16(ip + 8, 32, 0) + n + nh));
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
    unsigned char i;
    for (i = 0; i < QN; ++i)
        if (f == q[i]) qlen[i] = len;
}

/* an IPv6 frame queued: n bytes of payload p (nh), checksum made when ck */
static unsigned char *put6(const unsigned char *smac, const unsigned char *dmac, const unsigned char *src,
                           const unsigned char *dst, unsigned char nh, unsigned char hops, const unsigned char *p,
                           unsigned int n, unsigned char ck) {
    unsigned char *f = qnew(), *ip;
    if (!f) return 0;
    memcpy(f, dmac, 6);
    memcpy(f + 6, smac, 6);
    f[12] = 0x86;
    f[13] = 0xDD;
    ip = f + 14;
    ip[0] = 0x60;
    p16(ip + 4, n);
    ip[6] = nh;
    ip[7] = hops;
    memcpy(ip + 8, src, 16);
    memcpy(ip + 24, dst, 16);
    memcpy(ip + 40, p, n);
    if (ck) { ip[42] = ip[43] = 0; p16(ip + 42, csum6(ip, ip + 40, n, 58)); }
    qset(f, 54 + n);
    return f;
}

static void snm(unsigned char *g, const unsigned char *a) {
    memset(g, 0, 16);
    g[0] = 0xFF; g[1] = 0x02; g[11] = 1; g[12] = 0xFF;
    g[13] = a[13]; g[14] = a[14]; g[15] = a[15];
}

/* an NA from mac for target (flags) to dst */
static void put_na(const unsigned char *mac, const unsigned char *src, const unsigned char *dst, const unsigned char *dmac,
                   const unsigned char *target, unsigned char flags) {
    unsigned char m[32];
    memset(m, 0, 32);
    m[0] = 136;
    m[4] = flags;
    memcpy(m + 8, target, 16);
    m[24] = 2; m[25] = 1;
    memcpy(m + 26, mac, 6);
    put6(mac, dmac, src, dst, 58, 255, m, 32, 1);
}

static void put_ra(void) {
    unsigned char m[16 + 8 + 32 + 8 + 24];
    unsigned char *o = m + 16;
    memset(m, 0, sizeof m);
    m[0] = 134;
    m[4] = 63;                          /* hop limit */
    p16(m + 6, 1800);                   /* router lifetime */
    o[0] = 1; o[1] = 1; memcpy(o + 2, r_mac, 6); o += 8;
    o[0] = 3; o[1] = 4; o[2] = 64; o[3] = 0xC0;          /* prefix: on-link, autonomous */
    o[6] = 0x0E; o[7] = 0x10; o[10] = 0x0E; o[11] = 0x10; /* valid, preferred: 3600 s */
    memcpy(o + 16, my_ga, 8); o += 32;
    o[0] = 5; o[1] = 1; p16(o + 6, 1480); o += 8;
    o[0] = 25; o[1] = 3; o[7] = 0x60; memcpy(o + 8, prefix_dns, 16);
    put6(r_mac, my_mac, r_ll, allnodes, 58, 255, m, sizeof m, 1);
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
    const unsigned char *ip = buf + 14, *u = ip + 40, *src = ip + 8, *dst = ip + 24;
    unsigned int n = g16(ip + 4);
    unsigned char nh = ip[6];
    memcpy(last, buf, len < FMAX ? len : FMAX);
    lastlen = len;
    sent++;
    if (g16(buf + 12) != 0x86DD || memcmp(buf + 6, my_mac, 6)) return 1;
    if (nh == 0) {                      /* MLD: router alert, hop limit 1, to ff02::16 */
        if (u[0] == 58 && u[2] == 5 && u[3] == 2 && ip[7] == 1 && dst[15] == 0x16 && u[8] == 143 &&
            !csum6(ip, u + 8, n - 8, 58) && buf[0] == 0x33 && buf[5] == 0x16)
            mld++;
        return 1;
    }
    if (nh == 17) {                             /* UDP: the router's echo port */
        if (csum6(ip, u, n, 17) || !(u[6] | u[7])) { bad_sum++; return 1; }
        udp_n++;
        if (g16(u + 2) == 7 && !memcmp(buf, r_mac, 6) && n <= 120) {
            static unsigned char e[128];
            unsigned char *f;
            memcpy(e, u, n);
            p16(e, 7);
            p16(e + 2, g16(u));
            e[6] = e[7] = 0;
            f = put6(r_mac, my_mac, dst, src, 17, 60, e, n, 0);
            if (f) p16(f + 60, csum6(f + 14, f + 54, n, 17));
        }
        return 1;
    }
    if (nh != 58) return 1;
    if (csum6(ip, u, n, 58)) { bad_sum++; return 1; }
    if (u[0] == 135 && ip[7] == 255) {          /* NS */
        unsigned char g[16];
        snm(g, u + 8);
        if (memcmp(dst, g, 16) || buf[0] != 0x33 || buf[2] != 0xFF) return 1;
        if (IN6_IS_ADDR_UNSPECIFIED((struct in6_addr *)src)) {
            dad_ns++;
            if (!memcmp(u + 8, taken, 16)) put_na(p_mac, taken, allnodes, my_mac, taken, 0x20);
        } else if (n == 32 && u[24] == 1 && !memcmp(u + 26, my_mac, 6)) {
            if (!memcmp(u + 8, r_ll, 16)) put_na(r_mac, r_ll, src, my_mac, r_ll, 0xE0);
            if (!memcmp(u + 8, peer, 16)) { ns_peer++; if (peer_on) put_na(p_mac, peer, src, my_mac, peer, 0x60); }
        }
    } else if (u[0] == 133 && ip[7] == 255) {   /* RS */
        rs++;
        if (n == 16 && u[8] == 1 && u[9] == 1 && !memcmp(u + 10, my_mac, 6) && !memcmp(src, my_ll, 16) &&
            dst[0] == 0xFF && dst[15] == 2)
            rs_ok++;
        put_ra();
    } else if (u[0] == 136) {
        memcpy(last_na, buf, len < FMAX ? len : FMAX);
        na_n++;
    } else if (u[0] == 128 && !memcmp(buf, r_mac, 6) && memcmp(dst, quiet6, 16)) {
        /* a ping through the router: time exceeded at hop limit 1, address
           unreachable, too big (over 1280), or the reply (hop limit 60) */
        static unsigned char e[8 + 120];
        unsigned int k = n > 72 ? 72 : n;
        if (ip[7] == 1 || !memcmp(dst, gone6, 16) || n > 1232) {
            memset(e, 0, 8);
            e[0] = ip[7] == 1 ? 3 : n > 1232 ? 2 : 1;
            e[1] = e[0] == 1 ? 3 : 0;
            if (e[0] == 2) p16(e + 6, 1280);
            memcpy(e + 8, ip, 40 + k);
            put6(r_mac, my_mac, r_ll, src, 58, 64, e, 48 + k, 1);
        } else if (n <= 120) {
            memcpy(e, u, n);
            e[0] = 129;
            put6(r_mac, my_mac, dst, src, 58, 60, e, n, 1);
        }
    }
    return 1;
}

/* ---- the checks ---- */

static void addrs(void) {
    static const unsigned char ll[16] = { 0xFE, 0x80, 0, 0, 0, 0, 0, 0, 0x00, 0x47, 0x53, 0xFF, 0xFE, 0x65, 0x65, 0x01 };
    memcpy(my_ll, ll, 16);
    memcpy(my_ga, ll, 16);
    my_ga[0] = 0x20; my_ga[1] = 0x01; my_ga[2] = 0x0D; my_ga[3] = 0xB8; my_ga[5] = 0x01;
    inet_pton(AF_INET6, "fe80::1", r_ll);
    inet_pton(AF_INET6, "2001:db8:2::9", far6);
    inet_pton(AF_INET6, "2001:db8:1::9", peer);
    inet_pton(AF_INET6, "2001:db8:1::bad", taken);
    inet_pton(AF_INET6, "ff02::1", allnodes);
    inet_pton(AF_INET6, "2001:db8:1::53", prefix_dns);
    inet_pton(AF_INET6, "2001:db8:9::9", gone6);
    inet_pton(AF_INET6, "2001:db8:7::7", quiet6);
}

static int t_slaac(void) {
    const net6_info_t *i = net_info6();
    if (net_init() != 0 || net_slaac() != 0) return 0;
    return dad_ns >= 2 && mld >= 2 && rs >= 1 && rs_ok == rs && !bad_sum &&
           !memcmp(&i->ll, my_ll, 16) && !memcmp(&i->addr, my_ga, 16) && i->prefix_len == 64 &&
           !memcmp(&i->gw, r_ll, 16) && !memcmp(&i->dns, prefix_dns, 16) && i->mtu == 1480 && i->hop_limit == 63;
}

static void put_ns(const unsigned char *target, unsigned char hops) {
    unsigned char m[32], g[16];
    memset(m, 0, 32);
    m[0] = 135;
    memcpy(m + 8, target, 16);
    m[24] = 1; m[25] = 1; memcpy(m + 26, r_mac, 6);
    snm(g, target);
    put6(r_mac, my_mac, r_ll, g, 58, hops, m, 32, 1);
}

static int t_ns(void) {
    const unsigned char *ip = last_na + 14, *u = ip + 40;
    unsigned char n0;
    put_ns(my_ll, 255);
    net_poll();
    if (na_n != 1 || memcmp(last_na, r_mac, 6) || memcmp(ip + 24, r_ll, 16) || memcmp(ip + 8, my_ll, 16) ||
        ip[7] != 255 || u[4] != 0x60 || memcmp(u + 8, my_ll, 16) || u[24] != 2 || memcmp(u + 26, my_mac, 6))
        return 0;
    n0 = na_n;
    put_ns(my_ll, 64);
    put_ns(peer, 255);
    net_poll();
    return na_n == n0 && !bad_sum;
}

static unsigned char echo[40];
static void put_echo(const unsigned char *smac, const unsigned char *src, const unsigned char *dst, unsigned char ck) {
    unsigned char i;
    for (i = 0; i < 40; ++i) echo[i] = i * 3;
    echo[0] = 128; echo[1] = 0; echo[2] = echo[3] = 0;
    echo[4] = 0x12; echo[5] = 0x34; echo[6] = 0; echo[7] = 7;
    put6(smac, my_mac, src, dst, 58, 64, echo, 40, ck);
}
/* the last frame sent is the reply to put_echo from src to us (via mac) */
static int is_reply(const unsigned char *mac, const unsigned char *src, const unsigned char *us) {
    const unsigned char *ip = last + 14, *u = ip + 40;
    return lastlen == 94 && !memcmp(last, mac, 6) && !memcmp(ip + 24, src, 16) && !memcmp(ip + 8, us, 16) &&
           u[0] == 129 && !memcmp(u + 4, echo + 4, 36) && ip[6] == 58 && ip[7] == 63;
}

static int t_echo(void) {
    static const unsigned char ll9[16] = { 0xFE, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9 };
    put_echo(r_mac, far6, my_ga, 1);
    net_poll();
    if (!is_reply(r_mac, far6, my_ga)) return 0;
    put_echo(p_mac, ll9, my_ll, 1);
    net_poll();
    return is_reply(p_mac, ll9, my_ll) && !bad_sum;
}

static int t_drop(void) {
    static const unsigned char other[16] = { 0x20, 0x01, 0x0D, 0xB8, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x77 };
    static const unsigned char mcsrc[16] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    unsigned char m[48], *f;
    unsigned int s0 = sent;
    put_echo(r_mac, far6, my_ga, 0);            /* no checksum */
    put_echo(r_mac, far6, other, 1);            /* not ours */
    put_echo(r_mac, mcsrc, my_ga, 1);           /* a multicast source */
    net_poll();
    memset(m, 0, 48);                           /* a fragment header, then the echo */
    m[0] = 58;
    memcpy(m + 8, echo, 40);
    put6(r_mac, my_mac, far6, my_ga, 44, 64, m, 48, 0);
    f = put6(r_mac, my_mac, far6, my_ga, 58, 64, echo, 40, 1);   /* a payload longer than the frame */
    p16(f + 18, 41);
    net_poll();
    if (sent != s0) return 0;
    m[0] = 58; m[1] = 0; m[2] = 1; m[3] = 4;    /* a hop-by-hop header (PadN): passed over */
    memset(m + 4, 0, 4);
    memcpy(m + 8, echo, 40);
    m[8] = 128;
    f = put6(r_mac, my_mac, far6, my_ga, 0, 64, m, 48, 0);
    p16(f + 14 + 40 + 8 + 2, csum6(f + 14, f + 14 + 48, 40, 58));
    net_poll();
    return sent == s0 + 1 && is_reply(r_mac, far6, my_ga);
}

static int t_send(void) {
    static const unsigned char g[16] = { 0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFB };
    unsigned char *u = __net_tx + 54;
    clock_t t;
    memset(u, 0, 8);
    u[0] = 128;
    if (__net6_out(__net_tx, peer, 58, 8, 0) != 0 || ns_peer != 1) return 0;   /* asked */
    if (__net6_out(__net_tx, peer, 58, 8, 0) != 0 || ns_peer != 1) return 0;   /* not asked again within a second */
    peer_on = 1;
    t = clock();
    while (ns_peer < 2 && clock() - t < 3 * CLOCKS_PER_SEC) {   /* asked again after a second: answered */
        net_poll();
        __net6_out(__net_tx, peer, 58, 8, 0);
    }
    net_poll();
    if (__net6_out(__net_tx, peer, 58, 8, 0) != 1 || memcmp(last, p_mac, 6) || memcmp(last + 38, peer, 16) ||
        memcmp(last + 22, my_ga, 16))
        return 0;
    if (__net6_out(__net_tx, far6, 58, 8, 0) != 1 || memcmp(last, r_mac, 6) || memcmp(last + 38, far6, 16)) return 0;
    if (__net6_out(__net_tx, g, 58, 8, 0) != 1 || last[0] != 0x33 || last[1] != 0x33 || last[5] != 0xFB ||
        memcmp(last + 22, my_ll, 16))
        return 0;
    errno = 0;
    return __net6_out(__net_tx, far6, 58, 1461, 0) == -1 && errno == EMSGSIZE && !bad_sum;
}

static int t_config(void) {
    const net6_info_t *i = net_info6();
    struct in6_addr a, gw, dns;
    errno = 0;
    if (net_config6((const struct in6_addr *)taken, 64, 0, 0) != -1 || errno != EADDRINUSE) return 0;
    inet_pton(AF_INET6, "2001:db8:5::5", &a);
    inet_pton(AF_INET6, "fe80::1", &gw);
    inet_pton(AF_INET6, "2001:4860:4860::8888", &dns);
    return net_config6(&a, 48, &gw, &dns) == 0 && !memcmp(&i->addr, &a, 16) && i->prefix_len == 48 &&
           !memcmp(&i->gw, &gw, 16) && !memcmp(&i->dns, &dns, 16) && !memcmp(&i->ll, my_ll, 16);
}

static int t_mld(void) {
    unsigned char m[8 + 28], mc[16];
    unsigned char *f;
    unsigned char m0 = mld;
    memset(m, 0, sizeof m);
    m[0] = 58; m[2] = 5; m[3] = 2; m[6] = 1;   /* router alert */
    m[8] = 130;                                 /* a general query */
    inet_pton(AF_INET6, "ff02::1", mc);
    f = put6(r_mac, my_mac, r_ll, mc, 0, 1, m, sizeof m, 0);
    p16(f + 14 + 40 + 8 + 2, csum6(f + 14, f + 14 + 48, 28, 58));
    net_poll();
    return mld == m0 + 1;
}

static int t_ping(void) {
    net_ping6_reply_t r;
    signed long us;
    us = net_ping6((const struct in6_addr *)far6, 32, &r);
    if (us < 0 || r.type != NET_ICMP6_ECHO_REPLY || memcmp(&r.from, far6, 16) || r.size != 32 || r.hops != 60) return 0;
    net_ping6_hops(1);
    if (net_ping6((const struct in6_addr *)far6, 16, &r) < 0 || r.type != NET_ICMP6_TIME_EXCEEDED ||
        memcmp(&r.from, r_ll, 16) || r.size != 0)
        return 0;
    net_ping6_hops(0);
    if (net_ping6((const struct in6_addr *)far6, 16, &r) < 0 || r.type != NET_ICMP6_ECHO_REPLY) return 0;
    if (net_ping6((const struct in6_addr *)gone6, 16, &r) < 0 || r.type != NET_ICMP6_UNREACH ||
        r.code != NET_UNREACH6_ADDR)
        return 0;
    if (net_ping6((const struct in6_addr *)far6, 1300, &r) < 0 || r.type != NET_ICMP6_TOO_BIG) return 0;
    errno = 0;
    if (net_ping6((const struct in6_addr *)quiet6, 16, &r) != -1 || errno != ETIMEDOUT) return 0;
    errno = 0;
    return net_ping6((const struct in6_addr *)far6, NET_PING6_MAX + 1, &r) == -1 && errno == EMSGSIZE && !bad_sum;
}

/* a UDP datagram from src:sport (through the router) to dst:dport */
static void put_udp6(const unsigned char *src, unsigned int sport, const unsigned char *dst, unsigned int dport,
                     const char *d, unsigned int n, unsigned char ck) {
    unsigned char u[40];
    unsigned char *f;
    p16(u, sport);
    p16(u + 2, dport);
    p16(u + 4, n + 8);
    u[6] = u[7] = 0;
    memcpy(u + 8, d, n);
    f = put6(r_mac, my_mac, src, dst, 17, 60, u, n + 8, 0);
    if (f && ck) p16(f + 60, csum6(f + 14, f + 54, n + 8, 17));
}

static void sa6(struct sockaddr_in6 *a, const unsigned char *addr, unsigned int port) {
    memset(a, 0, sizeof *a);
    a->sin6_family = AF_INET6;
    a->sin6_port = htons(port);
    memcpy(&a->sin6_addr, addr, 16);
}

static unsigned char big[1453];

static int t_udp(void) {
    struct sockaddr_in6 to, from;
    socklen_t fl;
    unsigned char b[64], m[16];
    signed int s, s2, s3, n;
    s = socket(AF_INET6, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    sa6(&to, far6, 7);
    if (sendto(s, "hello, ipv6", 11, 0, (struct sockaddr *)&to, sizeof to) != 11) return 0;
    fl = sizeof from;
    n = recvfrom(s, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
    if (n != 11 || memcmp(b, "hello, ipv6", 11) || fl != 28 || from.sin6_family != AF_INET6 ||
        from.sin6_port != htons(7) || memcmp(&from.sin6_addr, far6, 16))
        return 0;
    errno = 0;
    if (sendto(s, "x", 1, 0, (struct sockaddr *)&to, 16) != -1 || errno != EINVAL) return 0;
    errno = 0;
    if (sendto(s, big, sizeof big, 0, (struct sockaddr *)&to, sizeof to) != -1 || errno != EMSGSIZE) return 0;
    s2 = socket(AF_INET6, SOCK_DGRAM, 0);
    sa6(&to, in6addr_any.s6_addr, 5000);
    if (s2 < 0 || bind(s2, (struct sockaddr *)&to, sizeof to) != 0) return 0;
    put_udp6(far6, 1234, net_info6()->addr.s6_addr, 5000, "zero", 4, 0);
    put_udp6(far6, 1234, net_info6()->addr.s6_addr, 5000, "abc", 3, 1);
    net_nonblock(s2, 1);
    fl = sizeof from;
    n = recvfrom(s2, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
    if (n != 3 || memcmp(b, "abc", 3) || from.sin6_port != htons(1234) || memcmp(&from.sin6_addr, far6, 16)) return 0;
    errno = 0;
    if (recvfrom(s2, b, sizeof b, 0, 0, 0) != -1 || errno != EAGAIN) return 0;
    sa6(&to, far6, 7);
    if (connect(s2, (struct sockaddr *)&to, sizeof to) != 0 || send(s2, "ping", 4, 0) != 4) return 0;
    net_poll();
    if (recv(s2, b, sizeof b, 0) != 4 || memcmp(b, "ping", 4)) return 0;
    put_udp6(peer, 7, net_info6()->addr.s6_addr, 5000, "other", 5, 1);   /* not its peer: dropped */
    errno = 0;
    if (recv(s2, b, sizeof b, 0) != -1 || errno != EAGAIN) return 0;
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), inet_addr("192.168.1.1"));
    s3 = socket(AF_INET6, SOCK_DGRAM, 0);
    inet_pton(AF_INET6, "::ffff:192.168.1.1", m);
    sa6(&to, m, 7);
    net_nonblock(s3, 1);
    errno = 0;
    if (s3 < 0 || sendto(s3, "v4", 2, 0, (struct sockaddr *)&to, sizeof to) != -1 || errno != EAGAIN ||
        g16(last + 12) != 0x0806)
        return 0;
    closesocket(s);
    closesocket(s2);
    closesocket(s3);
    return !bad_sum && udp_n == 2;
}

int main(void) {
    addrs();
    net_timeout(100);
    OUT[0] = t_slaac();
    OUT[1] = t_ns();
    OUT[2] = t_echo();
    OUT[3] = t_drop();
    OUT[4] = t_send();
    OUT[5] = t_config();
    OUT[6] = t_mld();
    OUT[7] = t_ping();
    OUT[8] = t_udp();
    OUT[9] = 0xAA;
    return 0;
}
