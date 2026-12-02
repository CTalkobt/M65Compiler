/* net_tcp.c — <net.h>'s TCP (#855): SOCK_STREAM sockets
 *
 * RFC 793's states (no simultaneous open). A segment is taken when RFC 793's
 * acceptability test passes (its sequence within the receive window), its
 * data only in order (from RCV.NXT: a later one is dropped and ACKed, the
 * peer resends); a RST only at exactly RCV.NXT, one elsewhere in the window
 * and a SYN on a connection answered with an ACK (RFC 5961's challenge); a
 * segment for no connection answered with a RST. Initial sequence numbers
 * are random (the hardware's random register, the clock). Our MSS is 1460;
 * the peer's from its SYN (536 without). What is sent stays in the socket's
 * send ring (NET_SOCK_BUF bytes of the far heap) until ACKed: up to two
 * segments, and the peer's window, in flight; when RTO passes without an
 * ACK, sent again from SND.UNA (1 s, doubled each time to 8 s; after 6 the
 * connection is dropped: ETIMEDOUT). The window advertised is the receive
 * ring's free room (an ACK when it opens again after recv). closesocket
 * sends a FIN after what is still to send; the slot comes back when the
 * connection has closed (TIME_WAIT 2 s, not 2 MSL: the slots are few).
 * listen: a SYN for a listening socket takes a free slot of its own (a
 * SYN-ACK; no slot: a RST), which accept hands out once established.
 */

#include "net_int.h"
#include <far_ptr.h>
#include <string.h>
#include <errno.h>

#define sk __net_sk
#define fail __net_fail

#define F_FIN 0x01
#define F_SYN 0x02
#define F_RST 0x04
#define F_PSH 0x08
#define F_ACK 0x10

#define OUR_MSS 1460
#define MAX_RETRIES 6

const signed int __net_sock_stream = 1;

static unsigned long get32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

static void put32(unsigned char *p, unsigned long v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/* a - b as a signed 32-bit difference (sequence space wraps) */
static signed long diff(unsigned long a, unsigned long b) {
    return (signed long)(a - b);
}

static unsigned long isn(void) {
    return ((unsigned long)__net_random() << 16) ^ __net_random() ^ (unsigned long)clock();
}

static unsigned int rcv_wnd(unsigned char s) {
    __net_sock_t *p = &sk[s];
    return NET_SOCK_BUF - p->used;
}

/* ---- sending ---- */

/* a segment of s: flags, the sequence number seq, len bytes of the send ring
 * from offset off (SYNs carry our MSS): 1 sent, 0 waiting for ARP, -1 not */
#define TX (__net_tx + ETH_HDR + IP_HDR)

/* a segment to dst from __net_tx's TCP header on: its fields, hl bytes of
 * header (the options already there), len of data after it */
static signed char emit(const unsigned char *dst, const unsigned int *ports, unsigned long seq, unsigned long ackn,
                        unsigned char flags, unsigned int win, unsigned char hl, unsigned int len) {
    unsigned char *t = TX;
    unsigned long c;
    memcpy(t, ports, 4);
    put32(t + 4, seq);
    put32(t + 8, ackn);
    t[12] = (unsigned char)(hl << 2);
    t[13] = flags;
    __net_put16(t + 14, win);
    t[16] = t[17] = t[18] = t[19] = 0;
    c = __net_csum_add((const unsigned char *)&__net_cfg.ip, 4, 0);
    c = __net_csum_add(dst, 4, c);
    c += IPPROTO_TCP;
    c += hl + len;
    __net_put16(t + 16, __net_csum(t, hl + len, c));
    return __net_ip_send(dst, IPPROTO_TCP, hl + len);
}

/* a segment of s: flags, the sequence number seq, len bytes of the send ring
 * from offset off (SYNs carry our MSS): 1 sent, 0 waiting for ARP, -1 not */
static signed char segment(unsigned char s, unsigned char flags, unsigned long seq, unsigned int off, unsigned int len) {
    __net_sock_t *p = &sk[s];
    unsigned char *t = TX, hl = 20;
    unsigned int ports[2];
    signed char r;
    if (flags & F_SYN) {
        t[20] = 2;
        t[21] = 4;
        __net_put16(t + 22, OUR_MSS);
        hl = 24;
    }
    if (len) __net_ring_get(p->txbuf, p->txhead + off, t + hl, len);
    p->adv_wnd = rcv_wnd(s);
    ports[0] = p->port;
    ports[1] = p->pport;
    r = emit(p->peer, ports, seq, (flags & F_ACK) ? p->rcv_nxt : 0, flags, p->adv_wnd, hl, len);
    if (!r) p->resend = 1;
    return r;
}

static void ack(unsigned char s) {
    segment(s, F_ACK, sk[s].snd_nxt, 0, 0);
}

/* a RST answering the segment tcp (len bytes) from ip, for no connection */
static void reset_for(const unsigned char *ip, const unsigned char *tcp, unsigned int len) {
    unsigned char src[4], f = tcp[13];
    unsigned int ports[2];
    unsigned long n;
    if (f & F_RST) return;
    memcpy(src, ip + 12, 4);
    memcpy(&ports[0], tcp + 2, 2);
    memcpy(&ports[1], tcp, 2);
    if (f & F_ACK) emit(src, ports, get32(tcp + 8), 0, F_RST, 0, 20, 0);
    else {
        n = get32(tcp + 4) + len - ((unsigned int)(tcp[12] >> 4) << 2);
        if (f & F_SYN) n++;
        if (f & F_FIN) n++;
        emit(src, ports, 0, n, F_RST | F_ACK, 0, 20, 0);
    }
}

/* what can go now: new data (two segments and the peer's window in flight
 * at most), then the FIN once all of it has gone */
static void output(unsigned char s) {
    __net_sock_t *p = &sk[s];
    while (!p->fin_sent) {                  /* (no data after the FIN) */
        unsigned long flight = (unsigned long)(p->snd_nxt - p->snd_una);
        unsigned int sent = (unsigned int)flight;
        unsigned int unsent = p->txused - sent, n;
        unsigned long win = p->snd_wnd, cap = 2UL * p->mss;
        if (win > cap) win = cap;
        if (!unsent || flight >= win) break;
        n = unsent;
        if (n > p->mss) n = p->mss;
        if (n > win - flight) n = (unsigned int)(win - flight);
        if (segment(s, F_ACK | F_PSH, p->snd_nxt, sent, n) < 0) return;
        if (p->snd_una == p->snd_nxt) p->timer = clock();
        p->snd_nxt += n;
    }
    if (p->fin_queued && !p->fin_sent &&
        (unsigned long)(p->snd_nxt - p->snd_una) == p->txused) {
        if (segment(s, F_FIN | F_ACK, p->snd_nxt, 0, 0) < 0) return;
        if (p->snd_una == p->snd_nxt) p->timer = clock();
        p->snd_nxt++;
        p->fin_sent = 1;
        if (p->state == T_ESTAB) p->state = T_FIN_WAIT1;
        else if (p->state == T_CLOSE_WAIT) p->state = T_LAST_ACK;
    }
}

/* the connection over: a slot the program has closed (or never accepted) comes back */
static void finish(unsigned char s, unsigned char err) {
    __net_sock_t *p = &sk[s];
    p->state = T_CLOSED;
    if (err) p->err = err;
    if (p->closed || p->parent != 0xFF) __net_sock_free(s);
}

/* ---- receiving ---- */

static unsigned char find(const unsigned char *ip, const unsigned char *tcp) {
    unsigned char i, l = 0xFF;
    unsigned int sport, dport;
    memcpy(&sport, tcp, 2);
    memcpy(&dport, tcp + 2, 2);
    for (i = 0; i < NET_MAX_SOCKETS; i++) {
        if (sk[i].type != S_TCP || sk[i].port != dport) continue;
        if (sk[i].state == T_LISTEN) {
            l = i;
            continue;
        }
        if (sk[i].state != T_CLOSED && sk[i].pport == sport && !memcmp(sk[i].peer, ip + 12, 4)) return i;
    }
    return l;
}

static void take_mss(unsigned char s, const unsigned char *tcp, unsigned int hl) {
    __net_sock_t *p = &sk[s];
    const unsigned char *o = tcp + 20, *end = tcp + hl;
    p->mss = 536;
    while (o < end && *o) {
        if (*o == 1) { o++; continue; }
        if (o + 1 >= end || o[1] < 2) break;
        if (*o == 2 && o[1] == 4) {
            unsigned int m = __net_get16(o + 2);
            p->mss = m < OUR_MSS ? m : OUR_MSS;
        }
        o += o[1];
    }
    if (p->mss < 64) p->mss = 64;
}

/* a SYN for listening socket l: a slot of its own, a SYN-ACK */
static void passive(unsigned char l, const unsigned char *ip, const unsigned char *tcp, unsigned int hl) {
    unsigned char i, n = 0;
    unsigned long b, t;
    for (i = 0; i < NET_MAX_SOCKETS; i++)
        if (sk[i].type == S_TCP && sk[i].parent == l) n++;
    for (i = 0; i < NET_MAX_SOCKETS; i++)
        if (sk[i].type == S_FREE) break;
    if (n >= sk[l].backlog || i == NET_MAX_SOCKETS || !(b = __net_sock_alloc())) {
        reset_for(ip, tcp, hl);
        return;
    }
    if (!(t = __net_sock_alloc())) {
        far_free(far_of_linear(b));
        reset_for(ip, tcp, hl);
        return;
    }
    memset(&sk[i], 0, sizeof sk[i]);
    sk[i].type = S_TCP;
    sk[i].parent = l;
    sk[i].buf = b;
    sk[i].txbuf = t;
    sk[i].port = sk[l].port;
    memcpy(sk[i].peer, ip + 12, 4);
    memcpy(&sk[i].pport, tcp, 2);
    sk[i].connected = 1;
    sk[i].rcv_nxt = get32(tcp + 4) + 1;
    sk[i].snd_wnd = __net_get16(tcp + 14);
    take_mss(i, tcp, hl);
    sk[i].iss = isn();
    sk[i].snd_una = sk[i].iss;
    sk[i].snd_nxt = sk[i].iss + 1;
    sk[i].state = T_SYN_RCVD;
    sk[i].rto = (clock_t)CLOCKS_PER_SEC;
    sk[i].timer = clock();
    segment(i, F_SYN | F_ACK, sk[i].iss, 0, 0);
}

void __net_tcp_in(const unsigned char *ip, const unsigned char *tcp, unsigned int len) {
    unsigned char s = find(ip, tcp), flags = tcp[13];
    unsigned int hl = (unsigned int)(tcp[12] >> 4) << 2, dl;
    unsigned long seq, ackn;
    const unsigned char *data;
    __net_sock_t *p;
    if (hl < 20 || hl > len) return;
    dl = len - hl;
    data = tcp + hl;
    seq = get32(tcp + 4);
    ackn = get32(tcp + 8);
    if (s == 0xFF) {                        /* no connection: a RST */
        reset_for(ip, tcp, len);
        return;
    }
    p = &sk[s];
    if (p->state == T_LISTEN) {
        if (flags & F_RST) return;
        if (flags & F_ACK) {
            reset_for(ip, tcp, len);
            return;
        }
        if (flags & F_SYN) passive(s, ip, tcp, hl);
        return;
    }
    if (p->state == T_SYN_SENT) {
        if ((flags & F_ACK) && ackn != p->iss + 1) {
            reset_for(ip, tcp, len);
            return;
        }
        if (flags & F_RST) {
            if (flags & F_ACK) finish(s, ECONNREFUSED);
            return;
        }
        if ((flags & F_SYN) && (flags & F_ACK)) {
            p->rcv_nxt = seq + 1;
            p->snd_una = ackn;
            p->snd_wnd = __net_get16(tcp + 14);
            take_mss(s, tcp, hl);
            p->state = T_ESTAB;
            p->retries = 0;
            ack(s);
            output(s);
        }
        return;
    }
    /* RFC 793's acceptability: the segment's sequence within our window */
    {
        unsigned int w = p->adv_wnd > rcv_wnd(s) ? p->adv_wnd : rcv_wnd(s);
        signed long d = diff(seq, p->rcv_nxt);
        unsigned int sl = dl + ((flags & F_SYN) ? 1 : 0) + ((flags & F_FIN) ? 1 : 0);
        unsigned char ok;
        if (!sl) ok = w ? (d >= 0 && d < (signed long)w) : d == 0;
        else ok = w && ((d >= 0 && d < (signed long)w) ||
                        (diff(seq + sl - 1, p->rcv_nxt) >= 0 && diff(seq + sl - 1, p->rcv_nxt) < (signed long)w));
        if (!ok) {
            if (!(flags & F_RST)) ack(s);
            return;
        }
    }
    if (flags & F_RST) {                    /* RFC 5961: exactly RCV.NXT, else a challenge */
        if (seq == p->rcv_nxt) finish(s, p->state == T_SYN_RCVD ? 0 : ECONNRESET);
        else ack(s);
        return;
    }
    if (flags & F_SYN) {                    /* a SYN on a connection: a challenge ACK */
        ack(s);
        return;
    }
    if (!(flags & F_ACK)) return;
    /* the ACK */
    if (p->state == T_SYN_RCVD) {
        if (ackn != p->snd_nxt) {
            reset_for(ip, tcp, len);
            return;
        }
        p->snd_una = ackn;
        p->state = T_ESTAB;
        p->retries = 0;
    } else if (diff(ackn, p->snd_una) > 0 && diff(ackn, p->snd_nxt) <= 0) {
        unsigned long n = (unsigned long)(ackn - p->snd_una);
        unsigned int d = n > p->txused ? p->txused : (unsigned int)n;
        p->txhead = (unsigned int)((p->txhead + d) % NET_SOCK_BUF);
        p->txused -= d;
        p->snd_una = ackn;
        p->retries = 0;
        p->rto = (clock_t)CLOCKS_PER_SEC;
        p->timer = clock();
        if (p->fin_sent && ackn == p->snd_nxt) {   /* our FIN ACKed */
            if (p->state == T_FIN_WAIT1) p->state = T_FIN_WAIT2;
            else if (p->state == T_CLOSING) {
                p->state = T_TIME_WAIT;
                p->timer = clock();
            } else if (p->state == T_LAST_ACK) {
                finish(s, 0);
                return;
            }
        }
    } else if (diff(ackn, p->snd_nxt) > 0) {           /* ACKs what we never sent */
        ack(s);
        return;
    }
    p->snd_wnd = __net_get16(tcp + 14);
    /* the data, in order */
    if (dl && (p->state == T_ESTAB || p->state == T_FIN_WAIT1 || p->state == T_FIN_WAIT2)) {
        signed long d = diff(p->rcv_nxt, seq);           /* bytes we have already */
        if (d >= 0 && (unsigned long)d < dl) {
            unsigned int n = dl - (unsigned int)d, room = rcv_wnd(s);
            if (n > room) n = room;
            __net_ring_put(p->buf, p->head + p->used, data + d, n);
            p->used += n;
            p->rcv_nxt += n;
            if ((unsigned long)d + n < dl) flags &= (unsigned char)~F_FIN;   /* (cut: its FIN not yet) */
        } else if (d < 0)
            flags &= (unsigned char)~F_FIN;                  /* (out of order: dropped) */
        ack(s);
    }
    if ((flags & F_FIN) && seq + dl == p->rcv_nxt) {
        p->rcv_nxt++;
        p->rx_fin = 1;
        if (p->state == T_ESTAB) p->state = T_CLOSE_WAIT;
        else if (p->state == T_FIN_WAIT1) p->state = p->fin_sent && ackn == p->snd_nxt ? T_TIME_WAIT : T_CLOSING;
        else if (p->state == T_FIN_WAIT2) p->state = T_TIME_WAIT;
        if (p->state == T_TIME_WAIT) p->timer = clock();
        ack(s);
    }
    output(s);
}

/* net_poll's: retransmissions, TIME_WAIT's end */
void __net_tcp_tick(void) {
    unsigned char s;
    __net_sock_t *p;
    for (s = 0; s < NET_MAX_SOCKETS; s++) {
        p = &sk[s];
        if (p->type != S_TCP) continue;
        if (p->state == T_TIME_WAIT) {
            if ((unsigned long)(clock() - p->timer) > 2UL * (unsigned long)CLOCKS_PER_SEC) finish(s, 0);
            continue;
        }
        if (p->state < T_SYN_SENT || p->snd_una == p->snd_nxt) {
            p->resend = 0;                  /* (an ACK that waited: the peer sends again) */
            continue;
        }
        if (p->resend)                      /* (waited for ARP: again now, not counted) */
            p->resend = 0;
        else {
            if ((unsigned long)(clock() - p->timer) <= (unsigned long)p->rto) continue;
            if (++p->retries > MAX_RETRIES) {
                segment(s, F_RST | F_ACK, p->snd_nxt, 0, 0);
                finish(s, ETIMEDOUT);
                continue;
            }
            if (p->rto < 8 * (clock_t)CLOCKS_PER_SEC) p->rto *= 2;
        }
        p->timer = clock();
        if (p->state == T_SYN_SENT) segment(s, F_SYN, p->iss, 0, 0);
        else if (p->state == T_SYN_RCVD) segment(s, F_SYN | F_ACK, p->iss, 0, 0);
        else {                              /* go back to SND.UNA */
            p->snd_nxt = p->snd_una;
            if (p->fin_sent) {              /* (the FIN again after the data) */
                p->fin_sent = 0;
                if (p->state == T_FIN_WAIT1) p->state = T_ESTAB;
                else p->state = T_CLOSE_WAIT;   /* CLOSING, LAST_ACK: theirs came */
            }
            output(s);
        }
    }
}

/* ---- the socket calls ---- */

unsigned char __net_tcp_open(signed int s) {
    __net_sock_t *p = &sk[s];
    p->txbuf = __net_sock_alloc();
    p->mss = 536;
    return p->txbuf != 0;
}

/* wait (net_poll) until done(s) or an error; 0, or -1 with errno */
static signed int wait_for(signed int s, unsigned char (*done)(signed int)) {
    __net_sock_t *p = &sk[s];
    clock_t t = clock();
    for (;;) {
        net_poll();
        if (done(s)) return 0;
        if (p->err) return fail(p->err);
        if (p->nonblock) return fail(EAGAIN);
        if (!__net_waiting(t)) return fail(ETIMEDOUT);
    }
}

static unsigned char established(signed int s) {
    __net_sock_t *p = &sk[s];
    return p->state >= T_ESTAB;
}

signed int __net_tcp_connect(signed int s) {
    __net_sock_t *p = &sk[s];
    signed int r;
    p->iss = isn();
    p->snd_una = p->iss;
    p->snd_nxt = p->iss + 1;
    p->err = 0;
    p->state = T_SYN_SENT;
    p->rto = (clock_t)CLOCKS_PER_SEC;
    p->timer = clock();
    if (segment((unsigned char)s, F_SYN, p->iss, 0, 0) < 0) {   /* no route: errno says why */
        p->state = T_CLOSED;
        return -1;
    }
    if (p->nonblock) return fail(EINPROGRESS);
    r = wait_for(s, established);
    if (r < 0 && p->state == T_SYN_SENT) p->state = T_CLOSED;
    return r;
}

static unsigned char tx_room(signed int s) {
    __net_sock_t *p = &sk[s];
    return p->txused < NET_SOCK_BUF || p->err || p->state != T_ESTAB;
}

signed int __net_tcp_send(signed int s, const void *buf, unsigned int len) {
    __net_sock_t *p = &sk[s];
    const unsigned char *src = (const unsigned char *)buf;
    unsigned int done = 0;
    if (p->state == T_SYN_SENT && !p->nonblock && wait_for(s, established) < 0) return -1;
    while (done < len) {
        unsigned int room, n;
        if (p->err) return done ? (signed int)done : fail(p->err);
        if (p->state != T_ESTAB && p->state != T_CLOSE_WAIT) return done ? (signed int)done : fail(ENOTCONN);
        if (p->fin_queued) return done ? (signed int)done : fail(ENOTCONN);
        room = NET_SOCK_BUF - p->txused;
        if (!room) {
            output((unsigned char)s);
            if (p->nonblock) return done ? (signed int)done : fail(EAGAIN);
            if (wait_for(s, tx_room) < 0) return done ? (signed int)done : -1;
            continue;
        }
        n = len - done < room ? len - done : room;
        __net_ring_put(p->txbuf, p->txhead + p->txused, src + done, n);
        p->txused += n;
        done += n;
        output((unsigned char)s);
    }
    return (signed int)done;
}

static unsigned char readable(signed int s) {
    __net_sock_t *p = &sk[s];
    return p->used || p->rx_fin || p->err || p->state == T_CLOSED;
}

signed int __net_tcp_recv(signed int s, void *buf, unsigned int len) {
    __net_sock_t *p = &sk[s];
    unsigned int n, before;
    if (p->state == T_LISTEN) return fail(ENOTCONN);
    if (!readable(s)) {
        net_poll();
        if (!readable(s)) {
            if (p->state < T_SYN_SENT) return fail(ENOTCONN);
            if (p->nonblock) return fail(EAGAIN);
            if (wait_for(s, readable) < 0) return -1;
        }
    }
    if (!p->used) {
        if (p->rx_fin) return 0;         /* the end of the stream */
        if (p->err) return fail(p->err);
        return fail(ENOTCONN);
    }
    before = p->adv_wnd;
    n = len < p->used ? len : p->used;
    __net_ring_get(p->buf, p->head, (unsigned char *)buf, n);
    p->head = (unsigned int)((p->head + n) % NET_SOCK_BUF);
    p->used -= n;
    /* the window opened again (from under a segment's worth): say so */
    if (before < p->mss && rcv_wnd((unsigned char)s) >= p->mss &&
        (p->state == T_ESTAB || p->state == T_FIN_WAIT1 || p->state == T_FIN_WAIT2))
        ack((unsigned char)s);
    return (signed int)n;
}

signed int __net_tcp_close(signed int s) {
    __net_sock_t *p = &sk[s];
    unsigned char i;
    p->closed = 1;
    switch (p->state) {
    case T_ESTAB:
    case T_CLOSE_WAIT:
        p->fin_queued = 1;
        output((unsigned char)s);
        return 0;
    case T_LISTEN:                          /* its connections not accepted yet: reset */
        for (i = 0; i < NET_MAX_SOCKETS; i++)
            if (sk[i].type == S_TCP && sk[i].parent == (unsigned char)s && sk[i].state != T_CLOSED) {
                segment(i, F_RST | F_ACK, sk[i].snd_nxt, 0, 0);
                finish(i, 0);
            }
        finish((unsigned char)s, 0);
        return 0;
    case T_SYN_SENT:
    case T_SYN_RCVD:
        segment((unsigned char)s, F_RST | F_ACK, p->snd_nxt, 0, 0);
        finish((unsigned char)s, 0);
        return 0;
    case T_FIN_WAIT1:
    case T_FIN_WAIT2:
    case T_CLOSING:
    case T_TIME_WAIT:
    case T_LAST_ACK:
        return 0;                           /* (closing already: its slot comes back at the end) */
    default:
        finish((unsigned char)s, 0);
        return 0;
    }
}

signed int listen(signed int s, signed int backlog) {
    __net_sock_t *p = &sk[s];
    if (s < 0 || s >= NET_MAX_SOCKETS || p->type == S_FREE || p->closed) return fail(EBADF);
    if (p->type != S_TCP) return fail(EOPNOTSUPP);
    if (p->state != T_CLOSED) return fail(EISCONN);
    if (!p->port) p->port = __net_ephemeral();
    if (backlog < 1) backlog = 1;
    if (backlog > 3) backlog = 3;
    p->backlog = (unsigned char)backlog;
    p->state = T_LISTEN;
    return 0;
}

static signed char ready_child(signed int l) {
    unsigned char i;
    for (i = 0; i < NET_MAX_SOCKETS; i++)
        if (sk[i].type == S_TCP && sk[i].parent == (unsigned char)l && sk[i].state >= T_ESTAB && !sk[i].accepted)
            return (signed char)i;
    return -1;
}

static unsigned char has_child(signed int l) {
    return ready_child(l) >= 0;
}

signed int accept(signed int s, struct sockaddr *addr, socklen_t *addrlen) {
    __net_sock_t *p = &sk[s];
    signed char c;
    if (s < 0 || s >= NET_MAX_SOCKETS || p->type == S_FREE || p->closed) return fail(EBADF);
    if (p->type != S_TCP) return fail(EOPNOTSUPP);
    if (p->state != T_LISTEN) return fail(EINVAL);
    net_poll();
    if (!has_child(s)) {
        if (p->nonblock) return fail(EAGAIN);
        if (wait_for(s, has_child) < 0) return -1;
    }
    c = ready_child(s);
    sk[c].accepted = 1;
    sk[c].parent = 0xFF;
    sk[c].nonblock = p->nonblock;
    if (addr && addrlen && *addrlen >= sizeof(struct sockaddr_in)) {
        struct sockaddr_in *in = (struct sockaddr_in *)addr;
        memset(in, 0, sizeof *in);
        in->sin_family = AF_INET;
        memcpy(&in->sin_addr.s_addr, sk[c].peer, 4);
        in->sin_port = sk[c].pport;
        *addrlen = sizeof(struct sockaddr_in);
    }
    return c;
}

signed int shutdown(signed int s, signed int how) {
    __net_sock_t *p = &sk[s];
    if (s < 0 || s >= NET_MAX_SOCKETS || p->type == S_FREE || p->closed) return fail(EBADF);
    if (p->type != S_TCP) return fail(EOPNOTSUPP);
    if (how == SHUT_WR || how == SHUT_RDWR) {
        if (p->state != T_ESTAB && p->state != T_CLOSE_WAIT) return fail(ENOTCONN);
        p->fin_queued = 1;
        output((unsigned char)s);
    }
    return 0;
}
