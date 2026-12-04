/* tcp_sim.h — the simulated network of test_tcp_xemu.c and
 * test_tcp_listen_xemu.c (<net.h>'s TCP, #855)
 *
 * The controller is the program's (as test_net_xemu.c's): the router
 * 192.168.1.1 answers ARP and runs a TCP echo server on port 7 (MSS 536,
 * window 4096; it can drop the next data segment it gets), refuses port 9
 * (a RST) and checks what it gets on port 1 (a sink) byte by byte; port 3
 * is the same sink whose window closes after 500 bytes and opens again only
 * in its answer to the second zero-window probe (the update lost: #885); port 5
 * answers a request byte with data out of order (#885): 'a' 3 segments of 40
 * bytes in the order 3, 2, 1; 'b' 4 in the order 2, 4, 1, then 3 and 4 again
 * once the stack ACKs the first 80 (4 apart from the kept range: dropped);
 * never more; ports 6 and 8 are echo servers that open simultaneously (#885):
 * our SYN answered with a SYN of their own, the stack's SYN-ACK with a
 * SYN-ACK (6) or an ACK (8); on port 7, the stack's keep-alive probes are
 * counted and answered (not while ka_silent), and
 * answers a segment for 10.9.9.9 with an ICMP host unreachable (#881); for a
 * listening socket the program plays the client from 192.168.1.9 (put_tcp),
 * a segment at a time, checking each answer (last). Checksums with its own
 * code. With TCP_SIM_HTTP (test_http_xemu.c, #880) ports 80, 8080 and 443
 * are an HTTP server: the request kept (http_req), the test's
 * http_sim_answer(path, port) sent back 60 bytes a segment as the stack
 * polls, then a FIN.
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

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

static const unsigned char my_mac[6] = {0x02, 0x47, 0x53, 0x65, 0x65, 0x01};
static const unsigned char gw_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
static const unsigned char gw_ip[4] = {192, 168, 1, 1};
static const unsigned char me_ip[4] = {192, 168, 1, 50};
static const unsigned char cl_ip[4] = {192, 168, 1, 9};
static const unsigned char cl_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x09};

#define F_FIN 0x01
#define F_SYN 0x02
#define F_RST 0x04
#define F_PSH 0x08
#define F_ACK 0x10

/* ---- frames ---- */

#define QN 4
#define FMAX 128                       /* (the frames it sends the stack are small) */
#define LMAX 80                         /* (of the stack's, the headers and a little data kept) */
static unsigned char q[QN][FMAX];
static unsigned int qlen[QN];
static unsigned char qhead, qcount;
static unsigned char last[LMAX];        /* the last frame the stack sent */
static unsigned int lastlen, sent;
static unsigned char quiet;

static unsigned int g16(const unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }
static void p16(unsigned char *p, unsigned int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static unsigned long g32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}
static void p32(unsigned char *p, unsigned long v) {
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}
static unsigned long sum16(const unsigned char *p, unsigned int n, unsigned long s) {
    while (n > 1) { s += g16(p); p += 2; n -= 2; }
    if (n) s += (unsigned int)p[0] << 8;
    return s;
}
static unsigned int fold(unsigned long s) {
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (unsigned int)~s;
}

/* a TCP segment queued for the stack */
static void put_tcp(const unsigned char *smac, const unsigned char *sip, unsigned int sport, unsigned int dport,
                    unsigned long seq, unsigned long ack, unsigned char flags, unsigned int win,
                    const unsigned char *data, unsigned int n, unsigned char mss) {
    unsigned char i, *f, *ip, *t, hl = mss ? 24 : 20;
    unsigned long s;
    if (qcount == QN || 58 + n > FMAX) return;
    i = (unsigned char)((qhead + qcount) % QN);
    f = q[i];
    qcount++;
    memset(f, 0, FMAX);
    memcpy(f, my_mac, 6);
    memcpy(f + 6, smac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + hl + n);
    ip[8] = 64;
    ip[9] = 6;
    memcpy(ip + 12, sip, 4);
    memcpy(ip + 16, me_ip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    t = ip + 20;
    p16(t, sport);
    p16(t + 2, dport);
    p32(t + 4, seq);
    p32(t + 8, ack);
    t[12] = (unsigned char)(hl << 2);
    t[13] = flags;
    p16(t + 14, win);
    if (mss) { t[20] = 2; t[21] = 4; p16(t + 22, 536); }
    memcpy(t + hl, data, n);
    s = sum16(sip, 4, 0);
    s = sum16(me_ip, 4, s);
    s += 6 + hl + n;
    p16(t + 16, fold(sum16(t, hl + n, s)));
    qlen[i] = 14 + 20 + hl + n;
}

/* the router's ICMP destination unreachable (code) for the datagram orig
   the stack sent: its header and 8 bytes of its data (#881) */
static const unsigned char gone_ip[4] = {10, 9, 9, 9};
static void put_unreach(unsigned char code, const unsigned char *orig) {
    unsigned char i, *f, *ip, *m;
    if (qcount == QN) return;
    i = (unsigned char)((qhead + qcount) % QN);
    f = q[i];
    qcount++;
    memset(f, 0, FMAX);
    memcpy(f, my_mac, 6);
    memcpy(f + 6, gw_mac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + 36);
    ip[8] = 64;
    ip[9] = 1;
    memcpy(ip + 12, gw_ip, 4);
    memcpy(ip + 16, me_ip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    m = ip + 20;
    m[0] = 3;
    m[1] = code;
    memcpy(m + 8, orig, 28);
    p16(m + 2, fold(sum16(m, 36, 0)));
    qlen[i] = 14 + 20 + 36;
}

/* ---- the router's TCP ---- */

static struct {
    unsigned int port, sport;           /* (ours, the stack's) */
    unsigned long seq, ack;             /* our next to send, the stack's next expected */
    unsigned char fin_sent, closed, drop_next, drops;
    unsigned int win;                   /* the window we advertise */
    unsigned char zw_probes;            /* port 3: the stack's window probes */
    unsigned long their_ack;            /* the stack's last ACK */
    unsigned long ooo_base;             /* port 5: the answer's first sequence number */
    unsigned char ooo_resend;           /* port 5 'b': 3 and 4 again at the ACK of 80 */
    unsigned char ka_probes, ka_silent; /* port 7: keep-alive probes seen; not answered */
} pr;
static unsigned int sinklen;          /* (what the sink got, checked as it comes) */
static unsigned char sink_bad;
#define BIG 2000                        /* (more than the send ring: from the program's own code) */
#define BIGSRC ((const unsigned char *)0x2100)
#define BIGBYTE(k) (BIGSRC[k])
static unsigned char syn_mss_ok;

static void pr_send(unsigned char flags, const unsigned char *data, unsigned int n) {
    put_tcp(gw_mac, gw_ip, pr.port, pr.sport, pr.seq, pr.ack, flags, pr.win, data, n, 0);
    pr.seq += n;
    if (flags & (F_SYN | F_FIN)) pr.seq++;
}

#ifdef TCP_SIM_HTTP
static char http_req[200];              /* the request (its start), NUL-terminated */
static unsigned int http_reqlen;
static const char *http_resp;           /* the answer still to send */
static unsigned int http_resplen;
static unsigned char http_busy;         /* sending it */
static const char *http_sim_answer(const char *path, unsigned int port);

/* the request's bytes; at its empty line the answer chosen by its path */
static void http_in(const unsigned char *d, unsigned int n) {
    char path[64];
    unsigned char i;
    while (n--) {
        if (http_reqlen < sizeof http_req - 1) http_req[http_reqlen++] = (char)*d;
        d++;
    }
    http_req[http_reqlen] = 0;
    if (http_busy || http_reqlen < 4 || memcmp(http_req + http_reqlen - 4, a"\r\n\r\n", 4)) return;
    for (i = 0; http_req[4 + i] && http_req[4 + i] != ' ' && i < sizeof path - 1; i++) path[i] = http_req[4 + i];
    path[i] = 0;
    http_resp = http_sim_answer(path, pr.port);
    http_resplen = strlen(http_resp);
    http_busy = 1;
}

/* the answer's next segment, or its FIN, when the queue is empty */
static void http_feed(void) {
    unsigned int n;
    if (!http_busy || qcount) return;
    if (!http_resplen) {
        if (!pr.fin_sent) {
            pr_send(F_FIN | F_ACK, 0, 0);
            pr.fin_sent = 1;
        }
        http_busy = 0;
        return;
    }
    n = http_resplen < 60 ? http_resplen : 60;
    pr_send(F_ACK | F_PSH, (const unsigned char *)http_resp, n);
    http_resp += n;
    http_resplen -= n;
}
#endif

/* port 5's segment k (0-3): 40 bytes of BIGSRC from k * 40 */
static void ooo_seg(unsigned char k) {
    put_tcp(gw_mac, gw_ip, 5, pr.sport, pr.ooo_base + 40u * k, pr.ack, F_ACK | F_PSH, pr.win,
            BIGSRC + 40u * k, 40, 0);
}

static void router_tcp(const unsigned char *t, unsigned int tl) {
    unsigned int hl = (unsigned int)(t[12] >> 4) << 2, dl = tl - hl, dport = g16(t + 2);
    unsigned char f = t[13];
    unsigned long seq = g32(t + 4);
    if (f & F_RST) return;
    if (f & F_ACK) {
        pr.their_ack = g32(t + 8);
        if (pr.port == 5 && pr.ooo_resend && pr.their_ack == pr.ooo_base + 80) {
            pr.ooo_resend = 0;          /* 3 and 4 again (4 was dropped) */
            ooo_seg(2);
            ooo_seg(3);
        }
    }
    if ((f & F_SYN) && (dport == 6 || dport == 8)) {    /* a simultaneous open (#885) */
        if (!(f & F_ACK)) {             /* the stack's SYN: a SYN of ours, no ACK */
            pr.port = dport;
            pr.sport = g16(t);
            pr.seq = 1000;
            pr.ack = seq + 1;
            pr.fin_sent = pr.closed = 0;
            pr.win = 4096;
            put_tcp(gw_mac, gw_ip, pr.port, pr.sport, 1000, 0, F_SYN, 4096, 0, 0, 1);
        } else if (g32(t + 8) == 1001 && seq + 1 == pr.ack) {   /* its SYN-ACK of ours */
            pr.seq = 1001;
            if (dport == 6) put_tcp(gw_mac, gw_ip, 6, pr.sport, 1000, pr.ack, F_SYN | F_ACK, 4096, 0, 0, 1);
            else put_tcp(gw_mac, gw_ip, 8, pr.sport, 1001, pr.ack, F_ACK, 4096, 0, 0, 0);
        }
        return;
    }
    if (dport == 9) {                   /* closed */
        pr.port = 9; pr.sport = g16(t); pr.seq = 0; pr.ack = seq + 1;
        put_tcp(gw_mac, gw_ip, 9, g16(t), 0, seq + 1, F_RST | F_ACK, 0, 0, 0, 0);
        return;
    }
    if (f & F_SYN) {
        syn_mss_ok = hl == 24 && t[20] == 2 && t[21] == 4 && g16(t + 22) == 1460;
        pr.port = dport;
        pr.sport = g16(t);
        pr.seq = 1000;
        pr.ack = seq + 1;
        pr.fin_sent = pr.closed = 0;
        pr.win = 4096;
        pr.zw_probes = 0;
        pr.ka_probes = 0;
        pr.ooo_resend = 0;
#ifdef TCP_SIM_HTTP
        http_reqlen = 0;
        http_busy = 0;
#endif
        sinklen = 0;
        sink_bad = 0;
        put_tcp(gw_mac, gw_ip, pr.port, pr.sport, pr.seq, pr.ack, F_SYN | F_ACK, 4096, 0, 0, 1);
        pr.seq++;
        return;
    }
    if (dl && pr.drop_next) {           /* lost */
        pr.drop_next = 0;
        pr.drops++;
        return;
    }
    if (pr.port == 3 && !dl && seq == pr.ack - 1 && pr.win == 0) {   /* a window probe */
        if (++pr.zw_probes >= 2) pr.win = 4096;     /* (open again: said only now) */
        pr_send(F_ACK, 0, 0);
        return;
    }
    if (pr.port == 7 && !dl && !(f & (F_SYN | F_FIN)) && seq == pr.ack - 1) {   /* keep-alive */
        pr.ka_probes++;
        if (!pr.ka_silent) pr_send(F_ACK, 0, 0);
        return;
    }
    if (seq != pr.ack) {                /* not the next: a duplicate ACK */
        pr_send(F_ACK, 0, 0);
        return;
    }
    if (dl) {
        pr.ack += dl;
#ifdef TCP_SIM_HTTP
        if (pr.port == 80 || pr.port == 8080 || pr.port == 443) {
            http_in(t + hl, dl);
            pr_send(F_ACK, 0, 0);
        } else
#endif
        if (pr.port == 7 || pr.port == 6 || pr.port == 8) pr_send(F_ACK | F_PSH, t + hl, dl);   /* echo */
        else if (pr.port == 5) {        /* out of order (#885) */
            pr.ooo_base = pr.seq;
            if (t[hl] == 'a') {
                ooo_seg(2);
                ooo_seg(1);
                ooo_seg(0);
                pr.seq += 120;
            } else {
                ooo_seg(1);
                ooo_seg(3);
                ooo_seg(0);
                pr.ooo_resend = 1;
                pr.seq += 160;
            }
        } else {
            unsigned int k;
            for (k = 0; k < dl; k++)
                if (t[hl + k] != BIGBYTE(sinklen + k)) sink_bad = 1;
            sinklen += dl;
            if (pr.port == 3 && sinklen >= 500 && pr.zw_probes < 2) pr.win = 0;   /* full */
            pr_send(F_ACK, 0, 0);
        }
    }
    if (f & F_FIN) {
        pr.ack++;
        pr_send(F_ACK, 0, 0);
        if (!pr.fin_sent) {
            pr_send(F_FIN | F_ACK, 0, 0);
            pr.fin_sent = 1;
        }
    } else if (pr.fin_sent && (f & F_ACK) && g32(t + 8) == pr.seq)
        pr.closed = 1;
}

/* ---- the controller ---- */

unsigned char __net_drv_init(unsigned char *mac) {
    memcpy(mac, my_mac, 6);
    return 0;
}

unsigned int __net_drv_recv(unsigned char *buf) {
    unsigned int n;
#ifdef TCP_SIM_HTTP
    http_feed();
#endif
    if (!qcount) return 0;
    n = qlen[qhead];
    memcpy(buf, q[qhead], n);
    qhead = (unsigned char)((qhead + 1) % QN);
    qcount--;
    return n;
}

static unsigned int retrans_seen;
static unsigned long last_data_seq;

unsigned char __net_drv_send(const unsigned char *buf, unsigned int len) {
    const unsigned char *ip = buf + 14;
    memcpy(last, buf, len < LMAX ? len : LMAX);
    lastlen = len;
    sent++;
    if (quiet) return 1;
    if (g16(buf + 12) == 0x0806) {      /* ARP for the router or the client */
        const unsigned char *mac = !memcmp(buf + 38, gw_ip, 4) ? gw_mac : !memcmp(buf + 38, cl_ip, 4) ? cl_mac : 0;
        if (g16(buf + 20) == 1 && mac && qcount < QN) {
            unsigned char i = (unsigned char)((qhead + qcount) % QN), *f = q[i], *a;
            qcount++;
            memset(f, 0, FMAX);
            memcpy(f, buf + 6, 6); memcpy(f + 6, mac, 6); p16(f + 12, 0x0806);
            a = f + 14;
            p16(a, 1); p16(a + 2, 0x0800); a[4] = 6; a[5] = 4; p16(a + 6, 2);
            memcpy(a + 8, mac, 6); memcpy(a + 14, buf + 38, 4); memcpy(a + 18, buf + 22, 6); memcpy(a + 24, buf + 28, 4);
            qlen[i] = 42;
        }
        return 1;
    }
    if (g16(buf + 12) == 0x0800 && ip[9] == 6 && !memcmp(ip + 16, gone_ip, 4)) {
        put_unreach(1, ip);
        return 1;
    }
    if (g16(buf + 12) == 0x0800 && ip[9] == 6 && !memcmp(ip + 16, gw_ip, 4)) {
        const unsigned char *t = ip + 20;
        unsigned int tl = g16(ip + 2) - 20, hl = (unsigned int)(t[12] >> 4) << 2;
        if (tl > hl) {
            if (g32(t + 4) == last_data_seq) retrans_seen++;
            last_data_seq = g32(t + 4);
        }
        router_tcp(t, tl);
    }
    return 1;
}

/* ---- checks ---- */

static unsigned char tcp_ok(const unsigned char *f) {
    const unsigned char *ip = f + 14, *t = ip + 20;
    unsigned int tl = g16(ip + 2) - 20;
    unsigned long s = sum16(ip + 12, 8, 0) + 6 + tl;
    return ip[9] == 6 && !fold(sum16(ip, 20, 0)) && !fold(sum16(t, tl, s));
}
#define T(f) ((f) + 34)                 /* the TCP header of a frame */

static void drain(void) {
    unsigned char i;
    for (i = 0; i < 6; i++) net_poll();
}

static signed int open_to(unsigned int port) {
    struct sockaddr_in a;
    signed int s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a) < 0) return -1;
    return s;
}

