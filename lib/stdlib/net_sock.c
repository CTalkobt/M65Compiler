/* net_sock.c — <net.h>'s sockets and UDP (#855)
 *
 * A socket: its type (UDP, or TCP: net_tcp.c), its port (bound, or one from
 * 49152 up when it first sends), a peer (connect), non-blocking or not, and
 * NET_SOCK_BUF bytes of the far heap (banks 4-5) for what it receives.
 * UDP keeps datagrams there as records of 8 bytes (the data's length, the
 * sender's address and port, as they came) and the data, one after another
 * around the buffer (DMA copies, in two parts where one wraps); a datagram
 * that does not fit is dropped, as a network may drop one. A TCP socket's
 * calls go to net_tcp.c's functions, weak here (EPROTONOSUPPORT): naming
 * SOCK_STREAM links them.
 */

#include "net_int.h"
#include <far_ptr.h>
#include <dma.h>
#include <string.h>
#include <errno.h>

__net_sock_t __net_sk[NET_MAX_SOCKETS];
#define sk __net_sk

static unsigned int next_port = 49152;

signed int __net_fail(signed int e) {
    errno = e;
    return -1;
}
#define fail __net_fail

/* ---- TCP's, without net_tcp.c ---- */

#pragma weak __net_tcp_open
unsigned char __net_tcp_open(signed int s) { (void)s; return 0; }
#pragma weak __net_tcp_connect
signed int __net_tcp_connect(signed int s) { (void)s; return fail(EPROTONOSUPPORT); }
#pragma weak __net_tcp_send
signed int __net_tcp_send(signed int s, const void *buf, unsigned int len) { (void)s; (void)buf; (void)len; return fail(EPROTONOSUPPORT); }
#pragma weak __net_tcp_recv
signed int __net_tcp_recv(signed int s, void *buf, unsigned int len) { (void)s; (void)buf; (void)len; return fail(EPROTONOSUPPORT); }
#pragma weak __net_tcp_close
signed int __net_tcp_close(signed int s) { (void)s; return fail(EPROTONOSUPPORT); }

static unsigned char valid(signed int s) {
    return s >= 0 && s < NET_MAX_SOCKETS && sk[s].type != S_FREE && !sk[s].closed;
}

static unsigned char port_used(unsigned int port) {
    unsigned char i;
    for (i = 0; i < NET_MAX_SOCKETS; i++)
        if (sk[i].type != S_FREE && sk[i].port == port && sk[i].parent == 0xFF && !sk[i].closed) return 1;
    return 0;
}

unsigned int __net_ephemeral(void) {
    unsigned int p;
    do {
        p = htons(next_port);
        if (++next_port == 0) next_port = 49152;
    } while (port_used(p));
    return p;
}

unsigned long __net_sock_alloc(void) {
    far_ptr_t b = far_malloc(NET_SOCK_BUF, BANK4);
    if (far_is_null(b)) b = far_malloc(NET_SOCK_BUF, BANK5);
    return far_is_null(b) ? 0 : far_to_linear(b);
}

/* ---- the rings ---- */

void __net_ring_put(unsigned long base, unsigned int at, const unsigned char *src, unsigned int n) {
    unsigned int first;
    at %= NET_SOCK_BUF;
    first = NET_SOCK_BUF - at < n ? NET_SOCK_BUF - at : n;
    if (first) dma_copy_far(base + at, (unsigned long)(unsigned int)src, first);
    if (n > first) dma_copy_far(base, (unsigned long)(unsigned int)(src + first), n - first);
}

void __net_ring_get(unsigned long base, unsigned int at, unsigned char *dst, unsigned int n) {
    unsigned int first;
    at %= NET_SOCK_BUF;
    first = NET_SOCK_BUF - at < n ? NET_SOCK_BUF - at : n;
    if (first) dma_copy_far((unsigned long)(unsigned int)dst, base + at, first);
    if (n > first) dma_copy_far((unsigned long)(unsigned int)(dst + first), base, n - first);
}

/* ---- UDP ---- */

void __net_udp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len) {
    unsigned char i, rec[8];
    unsigned int dport, n = len - UDP_HDR;
    memcpy(&dport, udp + 2, 2);
    for (i = 0; i < NET_MAX_SOCKETS; i++) {
        if (sk[i].type != S_UDP || sk[i].port != dport) continue;
        if (sk[i].connected && (memcmp(sk[i].peer, ip + 12, 4) || memcmp(&sk[i].pport, udp, 2))) continue;
        if (sk[i].used + 8 + n > NET_SOCK_BUF) return;      /* full: dropped */
        rec[0] = (unsigned char)n;
        rec[1] = (unsigned char)(n >> 8);
        memcpy(rec + 2, ip + 12, 4);
        memcpy(rec + 6, udp, 2);
        __net_ring_put(sk[i].buf, sk[i].head + sk[i].used, rec, 8);
        __net_ring_put(sk[i].buf, sk[i].head + sk[i].used + 8, udp + UDP_HDR, n);
        sk[i].used += 8 + n;
        return;
    }
}

signed char __net_udp_send(const unsigned char *dst, unsigned int sport, unsigned int dport, unsigned int len) {
    unsigned char *u = __net_tx + ETH_HDR + IP_HDR;
    unsigned long s;
    memcpy(u, &sport, 2);
    memcpy(u + 2, &dport, 2);
    __net_put16(u + 4, UDP_HDR + len);
    u[6] = u[7] = 0;
    s = __net_csum_add((const unsigned char *)&__net_cfg.ip, 4, 0);
    s = __net_csum_add(dst, 4, s);
    s += IPPROTO_UDP;
    s += UDP_HDR + len;
    s = __net_csum(u, UDP_HDR + len, s);
    if (!s) s = 0xFFFF;                     /* (0 means no checksum) */
    __net_put16(u + 6, (unsigned int)s);
    return __net_ip_send(dst, IPPROTO_UDP, UDP_HDR + len);
}

/* ---- sockets ---- */

signed int socket(signed int domain, signed int type, signed int protocol) {
    unsigned char i;
    unsigned long b;
    if (domain != AF_INET) return fail(EAFNOSUPPORT);
    if (type == SOCK_DGRAM) {
        if (protocol && protocol != IPPROTO_UDP) return fail(EPROTONOSUPPORT);
    } else if (type == 1) {                 /* SOCK_STREAM's value */
        if (protocol && protocol != IPPROTO_TCP) return fail(EPROTONOSUPPORT);
    } else
        return fail(EPROTONOSUPPORT);
    for (i = 0; i < NET_MAX_SOCKETS; i++)
        if (sk[i].type == S_FREE) break;
    if (i == NET_MAX_SOCKETS) return fail(EMFILE);
    b = __net_sock_alloc();
    if (!b) return fail(ENOMEM);
    memset(&sk[i], 0, sizeof sk[i]);
    sk[i].parent = 0xFF;
    sk[i].buf = b;
    if (type == SOCK_DGRAM) {
        sk[i].type = S_UDP;
        return i;
    }
    sk[i].type = S_TCP;
    if (!__net_tcp_open(i)) {               /* (no net_tcp.c, or no room for its send ring) */
        far_free(far_of_linear(b));
        sk[i].type = S_FREE;
        return fail(EPROTONOSUPPORT);
    }
    return i;
}

/* the socket's slot given back (net_tcp.c too, when a connection it kept ends) */
void __net_sock_free(signed int s) {
    far_free(far_of_linear(sk[s].buf));
    if (sk[s].txbuf) far_free(far_of_linear(sk[s].txbuf));
    sk[s].type = S_FREE;
}

signed int closesocket(signed int s) {
    if (!valid(s)) return fail(EBADF);
    if (sk[s].type == S_TCP) return __net_tcp_close(s);
    __net_sock_free(s);
    return 0;
}

signed int net_nonblock(signed int s, signed int on) {
    if (!valid(s)) return fail(EBADF);
    sk[s].nonblock = on ? 1 : 0;
    return 0;
}

static signed int addr_of(const struct sockaddr *a, socklen_t len, unsigned char *ip, unsigned int *port) {
    const struct sockaddr_in *in = (const struct sockaddr_in *)a;
    if (!a || len < sizeof(struct sockaddr_in)) return fail(EINVAL);
    if (in->sin_family != AF_INET) return fail(EAFNOSUPPORT);
    memcpy(ip, &in->sin_addr.s_addr, 4);
    *port = in->sin_port;
    return 0;
}

signed int bind(signed int s, const struct sockaddr *addr, socklen_t len) {
    unsigned char ip[4];
    unsigned int port;
    if (!valid(s)) return fail(EBADF);
    if (addr_of(addr, len, ip, &port) < 0) return -1;
    if (!port) port = __net_ephemeral();
    else if (port_used(port) && sk[s].port != port) return fail(EADDRINUSE);
    sk[s].port = port;
    return 0;
}

signed int connect(signed int s, const struct sockaddr *addr, socklen_t len) {
    if (!valid(s)) return fail(EBADF);
    if (sk[s].type == S_TCP && sk[s].state != T_CLOSED) return fail(EISCONN);
    if (addr_of(addr, len, sk[s].peer, &sk[s].pport) < 0) return -1;
    if (!sk[s].port) sk[s].port = __net_ephemeral();
    sk[s].connected = 1;
    if (sk[s].type == S_TCP) return __net_tcp_connect(s);
    return 0;
}

static signed int send_to(signed int s, const void *buf, unsigned int len, const unsigned char *ip, unsigned int port) {
    clock_t t = clock();
    signed char r;
    if (len > UDP_MAX) return fail(EMSGSIZE);
    if (!sk[s].port) sk[s].port = __net_ephemeral();
    for (;;) {
        /* (built again each try: net_poll's answers use __net_tx) */
        memcpy(__net_tx + UDP_DATA, buf, len);
        r = __net_udp_send(ip, sk[s].port, port, len);
        if (r > 0) return (signed int)len;
        if (r < 0) return -1;
        if (sk[s].nonblock) return fail(EAGAIN);
        if (!__net_waiting(t)) return fail(ETIMEDOUT);
        net_poll();
    }
}

signed int sendto(signed int s, const void *buf, unsigned int len, signed int flags,
                  const struct sockaddr *to, socklen_t tolen) {
    unsigned char ip[4];
    unsigned int port;
    (void)flags;
    if (!valid(s)) return fail(EBADF);
    if (sk[s].type == S_TCP) return __net_tcp_send(s, buf, len);    /* (the address ignored, as POSIX's) */
    if (!to) {
        if (!sk[s].connected) return fail(EDESTADDRREQ);
        return send_to(s, buf, len, sk[s].peer, sk[s].pport);
    }
    if (addr_of(to, tolen, ip, &port) < 0) return -1;
    return send_to(s, buf, len, ip, port);
}

signed int send(signed int s, const void *buf, unsigned int len, signed int flags) {
    (void)flags;
    if (!valid(s)) return fail(EBADF);
    if (sk[s].type == S_TCP) return __net_tcp_send(s, buf, len);
    if (!sk[s].connected) return fail(ENOTCONN);
    return send_to(s, buf, len, sk[s].peer, sk[s].pport);
}

signed int recvfrom(signed int s, void *buf, unsigned int len, signed int flags,
                    struct sockaddr *from, socklen_t *fromlen) {
    clock_t t = clock();
    unsigned char rec[8];
    unsigned int n;
    (void)flags;
    if (!valid(s)) return fail(EBADF);
    if (sk[s].type == S_TCP) {
        signed int r = __net_tcp_recv(s, buf, len);
        if (r >= 0 && from && fromlen && *fromlen >= sizeof(struct sockaddr_in)) {
            struct sockaddr_in *in = (struct sockaddr_in *)from;
            memset(in, 0, sizeof *in);
            in->sin_family = AF_INET;
            memcpy(&in->sin_addr.s_addr, sk[s].peer, 4);
            in->sin_port = sk[s].pport;
            *fromlen = sizeof(struct sockaddr_in);
        }
        return r;
    }
    for (;;) {
        net_poll();
        if (sk[s].used) break;
        if (sk[s].nonblock) return fail(EAGAIN);
        if (!__net_waiting(t)) return fail(ETIMEDOUT);
    }
    __net_ring_get(sk[s].buf, sk[s].head, rec, 8);
    n = rec[0] | ((unsigned int)rec[1] << 8);
    __net_ring_get(sk[s].buf, sk[s].head + 8, (unsigned char *)buf, n < len ? n : len);
    sk[s].head = (unsigned int)((sk[s].head + 8 + n) % NET_SOCK_BUF);
    sk[s].used -= 8 + n;
    if (from && fromlen && *fromlen >= sizeof(struct sockaddr_in)) {
        struct sockaddr_in *in = (struct sockaddr_in *)from;
        memset(in, 0, sizeof *in);
        in->sin_family = AF_INET;
        memcpy(&in->sin_addr.s_addr, rec + 2, 4);
        memcpy(&in->sin_port, rec + 6, 2);
        *fromlen = sizeof(struct sockaddr_in);
    }
    return (signed int)(n < len ? n : len);   /* (the rest of a longer datagram dropped, as POSIX's) */
}

signed int recv(signed int s, void *buf, unsigned int len, signed int flags) {
    return recvfrom(s, buf, len, flags, 0, 0);
}
