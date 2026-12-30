/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_u64.c — <net.h>'s sockets on a C64 Ultimate (#1241): the Ultimate
 * Command Interface's network target (3) does TCP/IP, so the C64 needs no
 * stack of its own.
 *
 * The network target (1541u-documentation uci/network_target): $02
 * GET_INTERFACE_COUNT, $04 GET_NETADDR (the MAC), $05 GET_IPADDR (address,
 * mask, gateway), $06 SET_IPADDR, $07 OPEN_TCP / $08 OPEN_UDP (the port, LSB
 * first, then the host: a name the Ultimate resolves, or a dotted address;
 * the reply a socket handle), $09 CLOSE_SOCKET, $10 READ_SOCKET (a length;
 * the reply a 2-byte count, then the bytes: $FFFF with "02,NO DATA" when
 * nothing waits, "01,..." when the peer closed), $11 WRITE_SOCKET (the
 * bytes; the reply the count sent).
 *
 * What the C64 side keeps: NET_U64_SOCKETS sockets, each its type, the
 * Ultimate's handle and whether it waits. A TCP socket opens at connect; a
 * UDP one at connect or at its first sendto (to that address only, as the
 * target's OPEN_UDP connects). No listen / accept / bind: the target has no
 * documented command for them (EOPNOTSUPP). A blocking recv asks again until
 * something comes or net_timeout's frames pass (ETIMEDOUT).
 */
#ifdef __C64__
#include <net.h>
#include <c64u.h>
#include <errno.h>
#include <string.h>
#include <time.h>

#define NET_U64_SOCKETS 4
#define NET_U64_CHUNK   240              /* bytes a WRITE_SOCKET / READ_SOCKET carries (a command is 255 at most) */

/* (the MEGA65's net_tcp.s45 defines it there; SOCK_STREAM's value) */
const signed int __net_sock_stream = 1;

static struct {
    signed char type;                    /* 0 free, SOCK_DGRAM, 1 (stream) */
    signed char handle;                  /* the Ultimate's, -1 none yet */
    unsigned char nonblock;
    struct sockaddr_in peer;
} socks[NET_U64_SOCKETS];

static unsigned int timeout_frames = 300;
static unsigned char buf[2 + NET_U64_CHUNK + 4];
static char status[40];
static net_info_t info;

/* a command to the network target: the reply's length, -1 when there is none */
static signed int net_cmd(const unsigned char *cmd, unsigned char len, unsigned int max) {
    return uci_command(cmd, len, buf, max, status, sizeof status);
}

/* the status text's code: "00,OK" -> 0, "84,UNRESOLVED HOST" -> 84; -1 none */
static signed int code(void) {
    if (status[0] < '0' || status[0] > '9' || status[1] < '0' || status[1] > '9') return -1;
    return (signed int)((status[0] - '0') * 10 + (status[1] - '0'));
}

static signed int fail(signed int e) {
    errno = e;
    return -1;
}

static signed int slot(signed int s) {
    if (s < 0 || s >= NET_U64_SOCKETS || !socks[s].type) return -1;
    return s;
}

__fastcall__ signed int net_init(void) {
    unsigned char c[2];
    signed int i;
    for (i = 0; i < NET_U64_SOCKETS; ++i) socks[i].type = 0;
    c[0] = UCI_NETWORK;
    c[1] = 0x02;                         /* GET_INTERFACE_COUNT */
    if (net_cmd(c, 2, 1) < 1 || code() != 0 || buf[0] == 0) return fail(EIO);
    return 0;
}

/* The Ultimate keeps its own address (its menu: DHCP or fixed): 0 with one, -1 ETIMEDOUT without */
__fastcall__ signed int net_dhcp(void) {
    const net_info_t *n = net_info();
    return n && n->ip ? 0 : fail(ETIMEDOUT);
}

__fastcall__ void net_config(in_addr_t ip, in_addr_t mask, in_addr_t gateway, in_addr_t dns) {
    unsigned char c[15];
    (void)dns;                           /* (the Ultimate's own) */
    c[0] = UCI_NETWORK;
    c[1] = 0x06;                         /* SET_IPADDR */
    c[2] = 0;
    memcpy(c + 3, &ip, 4);
    memcpy(c + 7, &mask, 4);
    memcpy(c + 11, &gateway, 4);
    net_cmd(c, 15, 0);
}

__fastcall__ const net_info_t *net_info(void) {
    unsigned char c[3];
    c[0] = UCI_NETWORK;
    c[1] = 0x05;                         /* GET_IPADDR: address, mask, gateway (network order) */
    c[2] = 0;
    if (net_cmd(c, 3, 12) < 12 || code() != 0) return 0;
    memset(&info, 0, sizeof info);
    memcpy(&info.ip, buf, 4);
    memcpy(&info.mask, buf + 4, 4);
    memcpy(&info.gateway, buf + 8, 4);
    c[1] = 0x04;                         /* GET_NETADDR: the MAC */
    if (net_cmd(c, 3, 6) == 6 && code() == 0) memcpy(info.mac, buf, 6);
    return &info;
}

__fastcall__ void net_poll(void) {}

__fastcall__ void net_timeout(unsigned int frames) { timeout_frames = frames; }

__fastcall__ signed int socket(signed int domain, signed int type, signed int protocol) {
    signed int i;
    (void)protocol;
    if (domain != AF_INET) return fail(EAFNOSUPPORT);
    if (type != SOCK_DGRAM && type != 1) return fail(EINVAL);
    for (i = 0; i < NET_U64_SOCKETS; ++i)
        if (!socks[i].type) {
            socks[i].type = (signed char)type;
            socks[i].handle = -1;
            socks[i].nonblock = 0;
            memset(&socks[i].peer, 0, sizeof socks[i].peer);
            return i;
        }
    return fail(EMFILE);
}

/* OPEN_TCP / OPEN_UDP to host (a name or a dotted address, in ASCII) and port */
static signed int open_host(signed int s, const char *host, unsigned int port) {
    unsigned char c[4 + 64];
    unsigned char n = 0;
    signed int e;
    c[0] = UCI_NETWORK;
    c[1] = socks[s].type == SOCK_DGRAM ? 0x08 : 0x07;
    c[2] = (unsigned char)port;
    c[3] = (unsigned char)(port >> 8);
    while (host[n] && n < 63) { c[4 + n] = (unsigned char)host[n]; ++n; }
    c[4 + n] = 0;
    if (net_cmd(c, (unsigned char)(5 + n), 1) < 1 || (e = code()) != 0) {
        e = code();
        return fail(e == 84 ? EHOSTUNREACH : e == -1 ? EIO : ECONNREFUSED);
    }
    socks[s].handle = (signed char)buf[0];
    return 0;
}

/* (a C64 Ultimate's) connect by name: the Ultimate resolves it (DNS); host in ASCII (a"...") */
__fastcall__ signed int net_connect_host(signed int s, const char *host, unsigned int port) {
    if (slot(s) < 0) return fail(EBADF);
    if (socks[s].handle >= 0) return fail(EINVAL);
    return open_host(s, host, port);
}

static void dotted(in_addr_t a, char *out) {
    const unsigned char *b = (const unsigned char *)&a;
    unsigned char i, v;
    for (i = 0; i < 4; ++i) {
        v = b[i];
        if (v >= 100) { *out++ = (char)('0' + v / 100); v %= 100; *out++ = (char)('0' + v / 10); v %= 10; }
        else if (v >= 10) { *out++ = (char)('0' + v / 10); v %= 10; }
        *out++ = (char)('0' + v);       /* ('0' is $30 in ASCII and PETSCII alike) */
        if (i < 3) *out++ = '.';
    }
    *out = 0;
}

__fastcall__ signed int connect(signed int s, const struct sockaddr *addr, socklen_t len) {
    const struct sockaddr_in *a = (const struct sockaddr_in *)addr;
    char host[16];
    unsigned int port;
    if (slot(s) < 0) return fail(EBADF);
    if (!a || len < sizeof(struct sockaddr_in) || a->sin_family != AF_INET) return fail(EAFNOSUPPORT);
    if (socks[s].handle >= 0) return fail(EINVAL);
    dotted(a->sin_addr.s_addr, host);
    port = ntohs(a->sin_port);
    if (open_host(s, host, port) < 0) return -1;
    socks[s].peer = *a;
    return 0;
}

__fastcall__ signed int send(signed int s, const void *data, unsigned int len, signed int flags) {
    unsigned char c[3 + NET_U64_CHUNK];
    const unsigned char *p = (const unsigned char *)data;
    unsigned int done = 0, n, sent;
    (void)flags;
    if (slot(s) < 0) return fail(EBADF);
    if (socks[s].handle < 0) return fail(ENOTCONN);
    c[0] = UCI_NETWORK;
    c[1] = 0x11;                         /* WRITE_SOCKET */
    c[2] = (unsigned char)socks[s].handle;
    while (done < len) {
        n = len - done;
        if (n > NET_U64_CHUNK) n = NET_U64_CHUNK;
        memcpy(c + 3, p + done, n);
        if (net_cmd(c, (unsigned char)(3 + n), 2) < 2 || code() != 0) return done ? (signed int)done : fail(EIO);
        sent = buf[0] | (buf[1] << 8);
        done += sent;
        if (sent < n) break;             /* (the Ultimate took less: what it took) */
    }
    return (signed int)done;
}

__fastcall__ signed int recv(signed int s, void *data, unsigned int len, signed int flags) {
    unsigned char c[5];
    unsigned int n;
    clock_t until;
    signed int e;
    (void)flags;
    if (slot(s) < 0) return fail(EBADF);
    if (socks[s].handle < 0) return fail(ENOTCONN);
    if (len > NET_U64_CHUNK) len = NET_U64_CHUNK;
    c[0] = UCI_NETWORK;
    c[1] = 0x10;                         /* READ_SOCKET */
    c[2] = (unsigned char)socks[s].handle;
    c[3] = (unsigned char)len;
    c[4] = (unsigned char)(len >> 8);
    until = clock() + timeout_frames;
    for (;;) {
        if (net_cmd(c, 5, 2 + len) < 2) return fail(EIO);
        e = code();
        n = buf[0] | (buf[1] << 8);
        if (e == 1) return 0;            /* the peer closed */
        if ((e == 0 || e == 4) && n != 0xFFFF) {   /* (04: a datagram cut to len) */
            memcpy(data, buf + 2, n);
            return (signed int)n;
        }
        if (e != 2) return fail(EIO);    /* 02: nothing yet */
        if (socks[s].nonblock) return fail(EAGAIN);
        if ((signed long)(clock() - until) >= 0) return fail(ETIMEDOUT);
    }
}

__fastcall__ signed int sendto(signed int s, const void *data, unsigned int len, signed int flags,
                               const struct sockaddr *to, socklen_t tolen) {
    if (slot(s) < 0) return fail(EBADF);
    if (socks[s].handle < 0) {
        if (!to) return fail(ENOTCONN);
        if (connect(s, to, tolen) < 0) return -1;
    }
    return send(s, data, len, flags);
}

__fastcall__ signed int recvfrom(signed int s, void *data, unsigned int len, signed int flags,
                                 struct sockaddr *from, socklen_t *fromlen) {
    signed int n = recv(s, data, len, flags);
    if (n >= 0 && from && fromlen && *fromlen >= sizeof(struct sockaddr_in)) {
        memcpy(from, &socks[s].peer, sizeof(struct sockaddr_in));
        *fromlen = sizeof(struct sockaddr_in);
    }
    return n;
}

__fastcall__ signed int closesocket(signed int s) {
    unsigned char c[3];
    if (slot(s) < 0) return fail(EBADF);
    if (socks[s].handle >= 0) {
        c[0] = UCI_NETWORK;
        c[1] = 0x09;                     /* CLOSE_SOCKET */
        c[2] = (unsigned char)socks[s].handle;
        net_cmd(c, 3, 0);
    }
    socks[s].type = 0;
    return 0;
}

__fastcall__ signed int net_nonblock(signed int s, signed int on) {
    if (slot(s) < 0) return fail(EBADF);
    socks[s].nonblock = on ? 1 : 0;
    return 0;
}

__fastcall__ signed int shutdown(signed int s, signed int how) {
    (void)how;
    return slot(s) < 0 ? fail(EBADF) : 0;
}

__fastcall__ signed int bind(signed int s, const struct sockaddr *addr, socklen_t len) {
    (void)s; (void)addr; (void)len;
    return fail(EOPNOTSUPP);
}

__fastcall__ signed int listen(signed int s, signed int backlog) {
    (void)s; (void)backlog;
    return fail(EOPNOTSUPP);
}

__fastcall__ signed int accept(signed int s, struct sockaddr *addr, socklen_t *addrlen) {
    (void)s; (void)addr; (void)addrlen;
    return fail(EOPNOTSUPP);
}
#endif
