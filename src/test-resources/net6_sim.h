/* net6_sim.h — the simulated network of test_net6_xemu.c and
 * test_net6b_xemu.c (#889): this program's controller (__net_drv_init /
 * _recv / _send) and a router, fe80::1 (02:00:00:00:00:01), that advertises
 * 2001:db8:1::/64 (DNS 2001:db8:1::53, MTU 1480, hop limit 63), answers
 * solicitations for itself and the DNS server, pings through it (time
 * exceeded, unreachable, too big), UDP echo (port 7) and DNS (example.com's
 * AAAA after a CNAME; anything else NXDOMAIN) and a TCP echo server at
 * [2001:db8:2::9]:80; 2001:db8:1::bad is another host's (its DAD answered);
 * 2001:db8:1::9 answers when peer_on. Every checksum the stack sends is
 * checked (bad_sum). */
#include <net.h>
#include <errno.h>
#include <string.h>
#include <time.h>

#define OUT ((volatile unsigned char *)0xC0C0)

/* the core's sender (net6_int.h), tested directly: no sockets yet */
__fastcall__ signed char __net6_out(unsigned char *f, const unsigned char *dst, unsigned char nh,
                                    unsigned int len, const unsigned char *mac);
extern unsigned char __net_tx[];

/* the results are written at $C0C0: the program (code and data) must end
   below it, else [0] fails (net_slaac's result, or t_slaac's) */
extern unsigned char _bss_end[];           /* the linker's __bss_end */
#define FITS() ((unsigned int)_bss_end <= 0xC0C0u)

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
static unsigned long srv_seq;              /* the router's TCP echo server at [far6]:80 */
static unsigned int syn_mss, max_dl;
static unsigned char tcp_fin;
static unsigned char last_mld[FMAX];       /* the last MLD report */
static unsigned char dns_q;                /* DNS queries the router answered */
static const unsigned char ex_aaaa[16] = { 0x26, 0x06, 0x28, 0x00, 0x02, 0x20, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0x02, 0x48 };
static unsigned char last_tcp[FMAX];       /* the last segment to another port */
static unsigned char na_n;

static unsigned int g16(const unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }
static unsigned long g32(const unsigned char *p) { return ((unsigned long)g16(p) << 16) | g16(p + 2); }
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

/* a TCP segment queued from src:sport to dst:dport (through the router) */
static void put_tcp(const unsigned char *src, unsigned int sport, const unsigned char *dst, unsigned int dport,
                    unsigned long seq, unsigned long ack, unsigned char flags, unsigned int mss,
                    const unsigned char *d, unsigned int n) {
    unsigned char t[24 + 40];
    unsigned char *f;
    unsigned int hl = mss ? 24 : 20;
    memset(t, 0, hl);
    p16(t, sport);
    p16(t + 2, dport);
    p16(t + 4, (unsigned int)(seq >> 16)); p16(t + 6, (unsigned int)seq);
    p16(t + 8, (unsigned int)(ack >> 16)); p16(t + 10, (unsigned int)ack);
    t[12] = (unsigned char)(hl << 2);
    t[13] = flags;
    p16(t + 14, 4096);
    if (mss) { t[20] = 2; t[21] = 4; p16(t + 22, mss); }
    memcpy(t + hl, d, n);
    f = put6(r_mac, my_mac, src, dst, 6, 60, t, hl + n, 0);
    if (f) p16(f + 54 + 16, csum6(f + 14, f + 54, hl + n, 6));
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
            !csum6(ip, u + 8, n - 8, 58) && buf[0] == 0x33 && buf[5] == 0x16) {
            mld++;
            memcpy(last_mld, buf, len < FMAX ? len : FMAX);
        }
        return 1;
    }
    if (nh == 17) {                             /* UDP: the router's echo port */
        if (csum6(ip, u, n, 17) || !(u[6] | u[7])) { bad_sum++; return 1; }
        udp_n++;
        if (g16(u + 2) == 53 && !memcmp(buf, r_mac, 6) && n <= 100) {   /* DNS */
            static const unsigned char ex[13] = { 7, 0x65, 0x78, 0x61, 0x6D, 0x70, 0x6C, 0x65, 3, 0x63, 0x6F, 0x6D, 0 };
            static unsigned char a[8 + 140];
            const unsigned char *d = u + 8;
            unsigned int k = n - 8, m;
            unsigned char *f;
            dns_q++;
            memcpy(a + 8, d, k);                /* the query, its question */
            a[8 + 2] = 0x81;
            a[8 + 3] = 0x80;
            m = 8 + k;
            if (k == 12 + 13 + 4 && !memcmp(d + 12, ex, 13) && d[12 + 13 + 1] == 28) {
                static const unsigned char cname[18] = { 0xC0, 12, 0, 5, 0, 1, 0, 0, 1, 0, 0, 6, 3, 0x77, 0x77, 0x77, 0xC0, 12 };
                static const unsigned char aaaa[12] = { 0xC0, 12, 0, 28, 0, 1, 0, 0, 1, 0, 0, 16 };
                a[8 + 7] = 2;
                memcpy(a + m, cname, 18); m += 18;
                memcpy(a + m, aaaa, 12); m += 12;
                memcpy(a + m, ex_aaaa, 16); m += 16;
            } else {
                a[8 + 3] = 0x83;                /* NXDOMAIN */
            }
            p16(a, 53);
            p16(a + 2, g16(u));
            p16(a + 4, m);
            a[6] = a[7] = 0;
            f = put6(r_mac, my_mac, dst, src, 17, 60, a, m, 0);
            if (f) p16(f + 60, csum6(f + 14, f + 54, m, 17));
            return 1;
        }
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
    if (nh == 6) {                              /* TCP: the router's echo server at [far6]:80 */
        unsigned int hl = (unsigned int)(u[12] >> 4) * 4, dl = n - hl;
        unsigned long seq = g32(u + 4);
        if (csum6(ip, u, n, 6)) { bad_sum++; return 1; }
        if (memcmp(dst, far6, 16) || g16(u + 2) != 80) {
            memcpy(last_tcp, buf, len < FMAX ? len : FMAX);
            return 1;
        }
        if (dl > max_dl) max_dl = dl;
        if (u[13] & 0x02) {
            syn_mss = hl >= 24 && u[20] == 2 ? g16(u + 22) : 0;
            srv_seq = 1000;
            put_tcp(far6, 80, src, g16(u), srv_seq, seq + 1, 0x12, 1460, 0, 0);
            srv_seq++;
            return 1;
        }
        if (dl) {
            put_tcp(far6, 80, src, g16(u), srv_seq, seq + dl, 0x18, 0, u + hl, dl);
            srv_seq += dl;
        }
        if (u[13] & 0x01) {
            put_tcp(far6, 80, src, g16(u), srv_seq, seq + dl + 1, 0x11, 0, 0, 0);
            srv_seq++;
            tcp_fin = 1;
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
            if (!memcmp(u + 8, prefix_dns, 16)) put_na(r_mac, prefix_dns, src, my_mac, prefix_dns, 0x60);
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

