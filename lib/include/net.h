/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net.h — TCP/IP over the MEGA65's Ethernet port, with a socket API (#855)
 *
 *   net_init();                         the controller out of reset, the PHY
 *                                       given time to come up (about 4 s)
 *   net_dhcp();                         an address from the network's DHCP server
 *   (or net_config(ip, mask, gateway, dns) for a fixed one)
 *   s = socket(AF_INET, SOCK_DGRAM, 0);
 *   sendto(s, buf, n, 0, (struct sockaddr *)&to, sizeof to);
 *   n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &len);
 *   closesocket(s);
 *
 * The stack runs when the program calls it: net_poll() takes the frames
 * waiting (ARP, ICMP echo, UDP for the sockets, DHCP), answers what needs an
 * answer and runs the timers (the DHCP lease's renewal); a blocking call
 * (recvfrom, sendto waiting for ARP, net_dhcp, gethostbyname) polls until it
 * is done or net_timeout's time (5 s at first) has passed. Call net_poll
 * often (every frame) when nothing else does.
 *
 * Sockets: NET_MAX_SOCKETS at once (a connection accept takes is one): UDP
 * (SOCK_DGRAM) and TCP (SOCK_STREAM: connect, or listen and accept; send,
 * recv, 0 at the end of the stream; closesocket sends a FIN after what is
 * still to send, and the connection's slot comes back when it has closed;
 * while it waits in TIME_WAIT, 30 s, socket (and a listener's SYN) takes it
 * back if no other slot is free, #911, #885; setsockopt's SO_KEEPALIVE).
 * A socket keeps what it receives in a ring of NET_SOCK_BUF bytes (a TCP
 * socket as much again for what it sends): a datagram that does not fit is
 * dropped; TCP advertises the free room as its window. The rings are one
 * block net_init keeps from the far heap (far_reserve) at the top of bank 4,
 * ending at $4FFFF (clear of the KERNAL's 80 x 50 screen at $40000 and of
 * the code overlays' store in bank 5): NET_MAX_SOCKETS * 2 * NET_SOCK_BUF
 * bytes, $4D000-$4FFFF by default. NET_SOCKETS(n, buf) chooses (below).
 * Blocking at first; net_nonblock(s, 1): calls return -1 with errno EAGAIN
 * (a TCP connect EINPROGRESS) instead of waiting.
 *
 * Addresses (in_addr_t, sin_port) are in network byte order, as POSIX's:
 * htons(53), inet_addr("192.168.1.1"). Functions return -1 and set errno
 * (EAGAIN, ETIMEDOUT, EHOSTUNREACH, EMFILE, EBADF, ...) on an error.
 *
 * Library: stdlib_asm/net_*.s45, assembly (net_drv.s45 the controller:
 * $D6E0-$D6EE, the frame window at $FFDE800); the ZP convention in either
 * library (__fastcall__).
 *
 * A C64 Ultimate (cc45 --target=c64, #1241; stdlib/net_u64.c): the
 * Ultimate's own TCP/IP through its Command Interface's network target (the
 * menu's "Command Interface" on). net_init (-1 EIO without the interface),
 * net_info (address, mask, gateway, MAC), net_config, net_dhcp (0 when the
 * Ultimate has an address), socket, connect, send, recv, sendto, recvfrom,
 * closesocket, net_nonblock and net_timeout work as here; a UDP socket talks
 * to one peer (connect's, or its first sendto's). net_connect_host connects
 * by name, the Ultimate resolving it. bind, listen and accept: -1
 * EOPNOTSUPP. 4 sockets; recv returns up to 240 bytes a call. htons, ntohs,
 * htonl, ntohl, inet_addr and inet_ntoa too; the rest of this header (DHCP,
 * DNS, ping, IPv6) is the MEGA65's.
 */
#ifndef _NET_H
#define _NET_H

/* The sockets and their rings' size (#883): 4 and 1536 bytes unless the
 * program chooses others, at file scope in one of its files:
 *   NET_SOCKETS(n, buf)     n sockets (1 to 12), each with a receive ring
 *                           and a send ring of buf bytes (512 to 16384;
 *                           n * 2 * buf at most 57344, bank 4 from $42000)
 * (the same as #pragma cc45 net_sockets(n, buf)). Each socket takes 69
 * bytes of the program's BSS for its fields and 2 * buf of bank 4: a
 * program that pings or uses one socket can give bank 4 back; a server
 * wants more sockets; TCP's window is the receive ring's free room, so a
 * larger ring is a faster bulk transfer. NET_MAX_SOCKETS and NET_SOCK_BUF
 * are the defaults' values: a program that chooses others defines them
 * itself before including <net.h> to use them in its own code:
 *   #define NET_MAX_SOCKETS 8
 *   #define NET_SOCK_BUF 2048
 *   #include <net.h>
 *   NET_SOCKETS(NET_MAX_SOCKETS, NET_SOCK_BUF);  */
#ifndef NET_MAX_SOCKETS
#define NET_MAX_SOCKETS 4
#endif
#ifndef NET_SOCK_BUF
#define NET_SOCK_BUF    1536
#endif
#define __NET_PRAGMA(x) _Pragma(#x)
#define NET_SOCKETS(n, buf) __NET_PRAGMA(cc45 net_sockets(n, buf))

#define AF_INET      2
#define PF_INET      AF_INET
#define AF_INET6     10                  /* IPv6 addresses (#889): inet_pton / inet_ntop so far */
#define PF_INET6     AF_INET6
/* SOCK_STREAM names net_tcp.s45's __net_sock_stream (1), so a program that uses
 * it links TCP and one that does not, does not: its value is 1, but it is
 * not a constant expression (no case label) */
extern const signed int __net_sock_stream;
#define SOCK_STREAM  __net_sock_stream
#define SOCK_DGRAM   2
#define IPPROTO_IP   0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP  6
#define IPPROTO_UDP  17
#define IPPROTO_ICMPV6 58

typedef unsigned long in_addr_t;         /* network byte order */
typedef unsigned int in_port_t;          /* network byte order */
typedef unsigned int socklen_t;
typedef unsigned int sa_family_t;

#define INADDR_ANY       ((in_addr_t)0x00000000UL)
#define INADDR_BROADCAST ((in_addr_t)0xFFFFFFFFUL)
#define INADDR_NONE      ((in_addr_t)0xFFFFFFFFUL)

struct in_addr {
    in_addr_t s_addr;
};

struct sockaddr {
    sa_family_t sa_family;
    char sa_data[14];
};

struct sockaddr_in {
    sa_family_t sin_family;              /* AF_INET */
    in_port_t sin_port;
    struct in_addr sin_addr;
    unsigned char sin_zero[8];
};

/* IPv6 (#889): the addresses (inet_pton / inet_ntop, the constants and the
 * tests below), the stack's setup (net_slaac / net_config6, below), and the
 * sockets: socket(AF_INET6, SOCK_DGRAM / SOCK_STREAM, 0) and a struct
 * sockaddr_in6 to bind, connect, sendto (an IPv4-mapped address,
 * ::ffff:a.b.c.d, goes by IPv4); recvfrom and accept give a sockaddr_in6
 * (28 bytes) for an IPv6 peer, a sockaddr_in for an IPv4 one. A socket
 * takes both families. Over IPv6 a UDP datagram has at most 1452 bytes of
 * data (20 fewer than IPv4's: EMSGSIZE) and TCP's MSS is 1440. Without
 * IPv6 set up, an IPv6 address is EAFNOSUPPORT. */
struct in6_addr {
    unsigned char s6_addr[16];           /* network byte order */
};

struct sockaddr_in6 {                    /* 28 bytes */
    sa_family_t sin6_family;             /* AF_INET6 */
    in_port_t sin6_port;
    unsigned long sin6_flowinfo;
    struct in6_addr sin6_addr;
    unsigned long sin6_scope_id;
};

/* Room for either family's address (sizeof: 28) */
struct sockaddr_storage {
    sa_family_t ss_family;
    unsigned char __ss_data[26];
};

#define INET_ADDRSTRLEN  16              /* "255.255.255.255" and its NUL */
#define INET6_ADDRSTRLEN 46              /* "ffff:ffff:ffff:ffff:ffff:ffff:255.255.255.255" and its NUL */

/* :: and ::1 (stdlib/net6_addrs.c), and initializers for them */
extern const struct in6_addr in6addr_any;
extern const struct in6_addr in6addr_loopback;
#define IN6ADDR_ANY_INIT      {{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }}
#define IN6ADDR_LOOPBACK_INIT {{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }}

/* What kind of address *a (a const struct in6_addr *) is: macros, no code */
#define __IN6_L(a, i) (((const unsigned long *)(a)->s6_addr)[i])
#define IN6_IS_ADDR_UNSPECIFIED(a) ((__IN6_L(a, 0) | __IN6_L(a, 1) | __IN6_L(a, 2) | __IN6_L(a, 3)) == 0)
#define IN6_IS_ADDR_LOOPBACK(a)    ((__IN6_L(a, 0) | __IN6_L(a, 1) | __IN6_L(a, 2)) == 0 && \
                                    __IN6_L(a, 3) == 0x01000000UL)
#define IN6_IS_ADDR_V4MAPPED(a)    ((__IN6_L(a, 0) | __IN6_L(a, 1)) == 0 && __IN6_L(a, 2) == 0xFFFF0000UL)
#define IN6_IS_ADDR_MULTICAST(a)   ((a)->s6_addr[0] == 0xFF)
#define IN6_IS_ADDR_LINKLOCAL(a)   ((a)->s6_addr[0] == 0xFE && ((a)->s6_addr[1] & 0xC0) == 0x80)
#define IN6_IS_ADDR_SITELOCAL(a)   ((a)->s6_addr[0] == 0xFE && ((a)->s6_addr[1] & 0xC0) == 0xC0)
#define IN6_ARE_ADDR_EQUAL(a, b)   (__IN6_L(a, 0) == __IN6_L(b, 0) && __IN6_L(a, 1) == __IN6_L(b, 1) && \
                                    __IN6_L(a, 2) == __IN6_L(b, 2) && __IN6_L(a, 3) == __IN6_L(b, 3))

struct hostent {
    char *h_name;
    char **h_aliases;
    signed int h_addrtype;               /* AF_INET */
    signed int h_length;                 /* 4 */
    char **h_addr_list;
};
#define h_addr h_addr_list[0]

/* Byte order: the 45GS02 is little-endian, the network big-endian */
__fastcall__ unsigned int htons(unsigned int v);
__fastcall__ unsigned int ntohs(unsigned int v);
__fastcall__ unsigned long htonl(unsigned long v);
__fastcall__ unsigned long ntohl(unsigned long v);

/* "a.b.c.d" to an address (INADDR_NONE if it is not one) and back (a static buffer) */
__fastcall__ in_addr_t inet_addr(const char *cp);
__fastcall__ char *inet_ntoa(struct in_addr in);
/* Text to an address and back, AF_INET or AF_INET6 (#889; stdlib/net_pton.c,
 * stdlib/net_ntop.c: a member each).
 * inet_pton: src "a.b.c.d" (AF_INET: four decimal parts 0-255, no leading
 *   zeros) or an IPv6 address (AF_INET6: up to eight groups of 1-4 hex
 *   digits, one "::" for a run of zero groups, the last 32 bits may be
 *   "a.b.c.d"; hex letters in either case, PETSCII or ASCII); 4 or 16 bytes
 *   in network order to dst. 1, 0 when src is not one, -1 EAFNOSUPPORT.
 * inet_ntop: the address at src as text in dst (size bytes: INET_ADDRSTRLEN
 *   or INET6_ADDRSTRLEN is always room); IPv6 as RFC 5952 writes it (lower
 *   case, no leading zeros, the longest run of two or more zero groups as
 *   "::", the first when two are as long; an IPv4-mapped address
 *   "::ffff:a.b.c.d"); its letters are cc45's string literals' (PETSCII:
 *   'a' is $41, so strcmp with a literal works). dst, or NULL with errno
 *   ENOSPC (size too small) or EAFNOSUPPORT. */
__fastcall__ signed int inet_pton(signed int af, const char *src, void *dst);
/* IPv6 setup (#889). The stack answers neighbor solicitations and pings for
 * its addresses once one of these has run (after net_init); IPv4 goes on as
 * before beside it.
 * net_slaac: the link-local address (fe80:: and the modified EUI-64 of the
 *   MAC), then router solicitations (3, 4 s apart) until a router
 *   advertises: the global address from its 64-bit prefix, the router as
 *   the gateway, its DNS server (RDNSS) and MTU. Each address after
 *   duplicate address detection (1 s). 0 (the global address :: when the
 *   router offered no prefix), -1 EADDRINUSE (another host has an
 *   address), ETIMEDOUT (no router: the link-local address kept).
 * net_config6: a fixed address (NULL or :: none) and prefix length, the
 *   router (best its link-local address) and the DNS server (NULL none);
 *   the link-local address made as net_slaac's when there is none. 0, -1
 *   EADDRINUSE.
 * net_info6: the configuration (:: where there is none). Lifetimes are not
 *   counted down: what a router advertised stays until the next setup. */
typedef struct {
    struct in6_addr ll;                  /* link-local address */
    struct in6_addr addr;                /* global address */
    unsigned char prefix_len;            /* its prefix's length */
    struct in6_addr gw;                  /* the router */
    struct in6_addr dns;                 /* the DNS server */
    unsigned int mtu;                    /* the link's MTU (1500, or the router's) */
    unsigned char hop_limit;             /* what is sent (64, or the router's) */
} net6_info_t;
__fastcall__ signed int net_slaac(void);
__fastcall__ signed int net_config6(const struct in6_addr *addr, unsigned char prefix_len,
                                    const struct in6_addr *gw, const struct in6_addr *dns);
__fastcall__ const net6_info_t *net_info6(void);
/* ICMPv6 echo (#889; stdlib/net_ping6.c, net_ping6_wait.c), as net_ping_send /
 * net_ping_recv / net_ping_ttl / net_ping for IPv4: 1 sent, 0 while Neighbor
 * Discovery asks for the next hop (net_poll, then send again), -1 and errno
 * (EMSGSIZE: over NET_PING6_MAX data bytes; EHOSTUNREACH: no address or no
 * router). A reply may be an ICMPv6 error for the request instead (type
 * NET_ICMP6_UNREACH, NET_ICMP6_TOO_BIG, NET_ICMP6_TIME_EXCEEDED, from the
 * router that sent it, size 0). net_ping6_hops sets the requests' hop limit
 * (1-255; 0: the router's), for traceroute. net_ping6: the round trip in
 * microseconds, or -1 (ETIMEDOUT after net_timeout). */
#define NET_PING6_MAX 1452               /* (with full frames: NET_FRAME_SIZE - 62) */
typedef struct {
    struct in6_addr from;                /* who answered */
    unsigned int seq;                    /* the request's sequence number */
    unsigned int size;                   /* its data bytes (0: an error) */
    unsigned char hops;                  /* the reply's hop limit */
    unsigned char type;                  /* NET_ICMP6_ECHO_REPLY, or an error for the request */
    unsigned char code;                  /* the error's (for unreachable: NET_UNREACH6_*) */
} net_ping6_reply_t;
#define NET_ICMP6_UNREACH       1
#define NET_ICMP6_TOO_BIG       2
#define NET_ICMP6_TIME_EXCEEDED 3
#define NET_ICMP6_PARAM_PROBLEM 4
#define NET_ICMP6_ECHO_REPLY    129
#define NET_UNREACH6_NOROUTE 0
#define NET_UNREACH6_ADMIN   1
#define NET_UNREACH6_ADDR    3
#define NET_UNREACH6_PORT    4
__fastcall__ signed int net_ping6_send(const struct in6_addr *to, unsigned int seq, unsigned int size);
__fastcall__ signed int net_ping6_recv(net_ping6_reply_t *r);
__fastcall__ void net_ping6_hops(unsigned char hops);
__fastcall__ signed long net_ping6(const struct in6_addr *to, unsigned int size, net_ping6_reply_t *reply);
/* IPv6 multicast (#889; stdlib/net6_join.c, net6_leave.c), as net_join /
 * net_leave for IPv4: the host joins a group (ff00::/8; up to 4); a
 * datagram sent to it is taken by the UDP socket bound to its port. MLDv2
 * reports tell the routers and switches (RFC 3810). Sending to a group
 * needs no joining. 0, or -1 with errno EINVAL (not a multicast address;
 * net_leave6: not joined), ENOMEM (4 joined). E.g. mDNS: ff02::fb, port 5353. */
__fastcall__ signed int net_join6(const struct in6_addr *group);
__fastcall__ signed int net_leave6(const struct in6_addr *group);
__fastcall__ const char *inet_ntop(signed int af, const void *src, char *dst, socklen_t size);

/* Sockets: -1 and errno on an error */
__fastcall__ signed int socket(signed int domain, signed int type, signed int protocol);
__fastcall__ signed int bind(signed int s, const struct sockaddr *addr, socklen_t len);
__fastcall__ signed int connect(signed int s, const struct sockaddr *addr, socklen_t len);
__fastcall__ signed int send(signed int s, const void *buf, unsigned int len, signed int flags);
__fastcall__ signed int recv(signed int s, void *buf, unsigned int len, signed int flags);
__fastcall__ signed int sendto(signed int s, const void *buf, unsigned int len, signed int flags,
                  const struct sockaddr *to, socklen_t tolen);
__fastcall__ signed int recvfrom(signed int s, void *buf, unsigned int len, signed int flags,
                    struct sockaddr *from, socklen_t *fromlen);
__fastcall__ signed int closesocket(signed int s);
/* TCP: wait for connections on a bound socket (up to backlog not yet
 * accepted, at most 3), and take one: a new socket (-1 EAGAIN non-blocking,
 * ETIMEDOUT blocking past net_timeout); addr, if given, the peer's */
__fastcall__ signed int listen(signed int s, signed int backlog);
__fastcall__ signed int accept(signed int s, struct sockaddr *addr, socklen_t *addrlen);
/* TCP: no more sending (how SHUT_WR or SHUT_RDWR: a FIN after what was sent) */
#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2
__fastcall__ signed int shutdown(signed int s, signed int how);
/* (MEGA65) 1: calls on s return EAGAIN instead of waiting */
__fastcall__ signed int net_nonblock(signed int s, signed int on);
#ifdef __C64__
/* (a C64 Ultimate) connect s to host (a name, the Ultimate resolving it, or
 * a dotted address; ASCII: write it a"...") and port (host byte order): 0,
 * -1 with errno EHOSTUNREACH (not resolved), ECONNREFUSED, EIO, EBADF */
__fastcall__ signed int net_connect_host(signed int s, const char *host, unsigned int port);
#endif

/* Waiting on several sockets (and the keyboard) at once, as poll() does
 * (#886): each entry a socket and what to wait for (events: NET_READ,
 * NET_WRITE); revents set to what it is ready for (as recv / recvfrom /
 * accept, or send, would not wait), and NET_ERROR (an error waits: the call
 * returns it), NET_INVALID (not an open socket). fd NET_KEYBOARD: NET_READ
 * while a key waits (input_waiting); another negative fd is passed over.
 * net_poll is called until one is ready or timeout frames have passed (0:
 * one look; NET_FOREVER: no limit). The entries ready, 0 when the time ran
 * out. A listening socket is readable when accept has a connection. */
typedef struct {
    signed int fd;
    unsigned char events, revents;
} net_pollfd_t;
#define NET_READ     1
#define NET_WRITE    2
#define NET_ERROR    4
#define NET_INVALID  8
#define NET_KEYBOARD (-2)
#define NET_FOREVER  0xFFFFU
__fastcall__ signed int net_select(net_pollfd_t *fds, unsigned int n, unsigned int timeout);

/* Multicast (#887): the host joins a group (224.0.0.0-239.255.255.255,
 * network order: inet_addr("239.1.2.3")); a datagram sent to it is taken by
 * the UDP socket bound to its port, as any other. Up to 4 groups at once;
 * IGMPv2 reports and leaves for the routers and switches (RFC 2236). Sending
 * to a group (sendto a multicast address) needs this part linked too:
 * a program that only sends calls net_join once (or names net_join). 0, or
 * -1 with errno EINVAL (not a multicast address; net_leave: not joined),
 * ENOMEM (4 joined). E.g. mDNS: net_join(inet_addr("224.0.0.251")), port 5353. */
__fastcall__ signed int net_join(in_addr_t group);
__fastcall__ signed int net_leave(in_addr_t group);
/* An option (#885): SOL_SOCKET's SO_KEEPALIVE only (*(int *)optval nonzero
 * on, 0 off): a TCP connection the peer has been silent on for 60 s is
 * probed every 10 s and dropped after 5 unanswered (ETIMEDOUT); a listener's
 * connections take it from the listener. 0, or -1 with errno ENOPROTOOPT
 * (another option or level), EINVAL (optlen under sizeof(int)), EBADF. */
/* TCP's extras (#885), at file scope in one of the program's files:
 *   NET_TCP_FULL;
 * out-of-order data kept in the receive ring until the gap before it is
 * filled (without: dropped, and the peer sends it again) and a simultaneous
 * open (both ends connecting to each other at once). About 530 bytes of code:
 * left out unless named, for programs tight on bank 0. */
#define NET_TCP_FULL __asm__(".extern ___net_tcp_full")
/* IPv4 fragment reassembly (#888): at file scope in one of the program's
 * files,
 *   NET_REASSEMBLY(n);
 * takes fragmented datagrams of up to n bytes of payload (1480 to 16384; a
 * multiple of 8), else dropped as before. One datagram at a time, kept in
 * a buffer of n bytes net_init takes from the far heap (bank 5, else 4;
 * -1 ENOMEM when it cannot) and a bitmap of n / 64 bytes in the program's
 * BSS; a fragment of another datagram is dropped while one is under way,
 * for at most 5 s from its first fragment. A datagram that fits the frame
 * buffer (NET_FRAME_SIZE) is taken as one frame would be: UDP, TCP, ICMP
 * (a ping of up to 1472 bytes sent in fragments is answered in one frame).
 * A longer one is taken for UDP only, into its socket's ring, which must
 * hold it and 8 bytes more (NET_SOCKETS(n, buf)): recvfrom gets it whole.
 * About 1.4 KB of code. Sending never fragments (DF). */
#define NET_REASSEMBLY(n)                                                                        \
    __asm__(".extern ___net_reasm\n.global ___net_reasm_max, ___net_reasm_mapn, ___net_reasm_map\n" \
            "___net_reasm_max = " #n "\n___net_reasm_mapn = (" #n " + 63) / 64\n"                \
            ".assert " #n " >= 1480 && " #n " <= 16384 && (" #n " & 7) == 0, "                      \
            "\"NET_REASSEMBLY: 1480 to 16384, a multiple of 8\"\n"                                \
            ".segment \"bss\"\n___net_reasm_map: .res (" #n " + 63) / 64\n")
#define SOL_SOCKET   1
#define SO_KEEPALIVE 9
__fastcall__ signed int setsockopt(signed int s, signed int level, signed int optname, const void *optval,
                                   socklen_t optlen);

/* A name's address by DNS (or "a.b.c.d" as it is); NULL on an error
 * (errno ETIMEDOUT, EHOSTUNREACH, ENOENT for a name the server does not know).
 * 3 tries; with a second DNS server (net_info()->dns2: DHCP's, or
 * net_dns_servers') the second try goes to it. The last 4 answers are kept,
 * each for its TTL (at most 65535 s): the same name again (any case) within
 * it is answered without the network. */
__fastcall__ struct hostent *gethostbyname(const char *name);
/* A name's address of family af (#889; stdlib/net_dns6.c): AF_INET is
 * gethostbyname's; AF_INET6 an address written as one as it is, else an
 * AAAA query to the DNS server (IPv6's, net_info6()->dns, else IPv4's), 3
 * tries net_timeout apart: the first AAAA record (h_addrtype AF_INET6,
 * h_length 16). NULL with errno ENOENT (no such name, or no AAAA record),
 * ETIMEDOUT, EHOSTUNREACH (no DNS server), EAFNOSUPPORT, EINVAL. */
__fastcall__ struct hostent *gethostbyname2(const char *name, signed int af);
/* An IPv4 address's name by DNS (a PTR record for d.c.b.a.in-addr.arpa,
 * #899): addr points to 4 bytes (network order), len 4, type AF_INET. The
 * name is in PETSCII as cc45's literals (up to 127 characters); h_addr is
 * the address. The same servers and tries as gethostbyname; not kept. NULL
 * on an error: errno EINVAL, EAFNOSUPPORT, ENOENT (no name), ETIMEDOUT,
 * EHOSTUNREACH. The hostent is static, apart from gethostbyname's. */
__fastcall__ struct hostent *gethostbyaddr(const void *addr, socklen_t len, signed int type);

/* The stack */
typedef struct {
    in_addr_t ip, mask, gateway, dns;    /* network byte order; ip 0: none yet */
    unsigned char mac[6];
    unsigned long lease;                 /* DHCP: seconds left of the lease (0: none / fixed) */
    in_addr_t ntp;                       /* DHCP: the network's NTP server (option 42), 0 none */
    in_addr_t dns2;                      /* a second DNS server (DHCP's option 6), 0 none (#899) */
    const char *domain;                  /* DHCP: the domain name (option 15), PETSCII as cc45's
                                            literals, up to 31 characters; NULL none (#899) */
} net_info_t;

/* The controller reset and set up (filters: our address, broadcast), the
 * PHY given about 4 s to link, the sockets' rings kept from the far heap
 * (with sockets linked: call it before the far heap gives out
 * $4D000-$4FFFF): 0; -1 EIO when there is no controller, ENOMEM when the
 * rings' memory is taken */
__fastcall__ signed int net_init(void);
/* A fixed configuration (no DHCP) */
__fastcall__ void net_config(in_addr_t ip, in_addr_t mask, in_addr_t gateway, in_addr_t dns);
/* An address by DHCP (renewed by net_poll before the lease ends): 0, -1
 * (ETIMEDOUT) when no server answered. Once bound, the address is announced
 * by a gratuitous ARP (net_arp_announce). With NET_DHCP_PROBE (below), an
 * offered address another host answers for (net_arp_probe) is declined
 * (DHCPDECLINE) and DHCP starts again; the third time, -1 EADDRINUSE. */
__fastcall__ signed int net_dhcp(void);
/* gethostbyname's DNS servers set (a second one: 0 none), e.g. after
 * net_config (#899) */
__fastcall__ void net_dns_servers(in_addr_t dns, in_addr_t dns2);
/* A gratuitous ARP: an ARP request for our own address, broadcast, so that
 * neighbours update their caches (net_dhcp sends one; for a fixed address,
 * call it after net_config). Nothing without an address. (#899) */
__fastcall__ void net_arp_announce(void);
/* Whether another host has the address ip (RFC 5227's probe: ARP requests
 * with sender address 0, three 200 ms apart, then 600 ms more, net_poll
 * running): 1 one answered (or probed for it too), 0 none. (#899) */
__fastcall__ signed char net_arp_probe(in_addr_t ip);
/* At file scope in one of the program's files: net_dhcp probes each offered
 * address before taking it (1.2 s more). (#899) */
#define NET_DHCP_PROBE __asm__(".extern ___net_dhcp_probe")
/* The host name net_dhcp sends (option 12; routers list the machine by it):
 * up to 32 characters, copied, sent as ASCII lower case; NULL or "" none */
__fastcall__ void net_hostname(const char *name);
/* DHCPRELEASE to the server, and the address dropped (net_info()->ip 0):
 * 0; -1 EINVAL when net_dhcp gave no address, ETIMEDOUT when the server's
 * MAC was not found by ARP in 2 s (the address dropped all the same) */
__fastcall__ signed int net_release(void);
/* The frames waiting taken and answered, the timers run */
__fastcall__ void net_poll(void);
/* How long blocking calls wait, in frames (clock()); 0: forever */
__fastcall__ void net_timeout(unsigned int frames);
__fastcall__ const net_info_t *net_info(void);

/* The frame buffers (#878). By default frames are full (1514 bytes): the
 * frame in at $1600-$1BEB (in the area $1600-$1FFF that BASIC 65 leaves to
 * programs: it uses $1800-$1EFF only in its graphics statements, CUT /
 * GCOPY / PASTE and the like, and $1F00 for its graphics screens' table,
 * which TGI's bitplane drivers write too), the frame out (1516 bytes) in
 * the program's BSS. One of these, at file scope in one of the program's
 * files, chooses instead (n, the frame size, from 590 to 1514):
 *   NET_FRAME_SIZE(n)       both buffers at $1600 (n at most 1150, so that
 *                           they end below $1F00): NET_FRAME_SIZE(590) takes
 *                           nothing from the program's own memory
 *   NET_FRAMES_AT(n, addr)  both at addr (2 n + 4 bytes; a hex number:
 *                           0x8000), e.g. in a buffer the program has
 *   NET_FRAMES_IN_BSS(n)    both in the program's BSS (a program using
 *                           BASIC's graphics statements, through basic45)
 * The same as #pragma cc45 net_frames(n), net_frames_at(n, addr),
 * net_frames_bss(n). With n below 1514, frames longer than n are dropped:
 * UDP datagrams are at most n - 42 bytes each way (sendto: EMSGSIZE), pings
 * n - 42 (NET_PING_MAX does not change), and TCP offers and sends segments
 * of at most n - 54 bytes (536 at 590: slower bulk transfers). 590 is the
 * least: DHCP needs 576-byte IP datagrams. */
#define __NET_FRAMES_LIMITS(n)                                                                    \
    ".global ___net_rx, ___net_tx, ___net_frame_max, ___net_ip_lim, ___net_udp_max, ___net_mss\n" \
    "___net_frame_max = " #n "\n___net_ip_lim = " #n " - 33\n___net_udp_max = " #n " - 42\n"    \
    "___net_mss = " #n " - 54\n.assert " #n " >= 590 && " #n " <= 1514, \"the frame size is 590 to 1514\"\n"
#define NET_FRAMES_AT(n, addr)                                                                    \
    asm(__NET_FRAMES_LIMITS(n) "___net_rx = " #addr "\n___net_tx = " #addr " + " #n " + 2\n")
#define NET_FRAME_SIZE(n)                                                                         \
    asm(__NET_FRAMES_LIMITS(n) "___net_rx = 0x1600\n___net_tx = 0x1600 + " #n " + 2\n"           \
        ".assert " #n " <= 1150, \"both frame buffers at $1600 end below $1F00 only up to 1150: "   \
        "NET_FRAMES_IN_BSS for more\"\n")
#define NET_FRAMES_IN_BSS(n)                                                                      \
    asm(__NET_FRAMES_LIMITS(n) ".segment \"bss\"\n___net_rx: .res " #n " + 2\n___net_tx: .res " #n \
        " + 2\n")

/* The PHY's link: 1 up, 0 down, -1 no PHY answers (MII register 1 bit 2) */
__fastcall__ signed int net_link(void);

/* The controller's counters since power-on (net_drv.s45: also <hw_io.h>'s
 * hw_eth_recv_packet / hw_eth_send_packet) */
typedef struct {
    unsigned long rx;                    /* frames taken */
    unsigned long rx_crc;                /* dropped: a bad CRC */
    unsigned long rx_long;               /* dropped: over 1518 bytes */
    unsigned long rx_short;              /* dropped: under 14 bytes */
    unsigned long tx;                    /* frames sent */
    unsigned long tx_busy;               /* not sent: the transmitter stayed busy */
    unsigned long rx_lost;               /* taken by net_irq's interrupt, lost: its ring was full */
} net_stats_t;
__fastcall__ const net_stats_t *net_stats(void);

/* Receiving by interrupt (#882): net_irq(1) has the controller's RX
 * interrupt copy each frame, as it arrives, by DMA into a ring in far
 * memory (16 KB from the far heap, bank 5 else 4; NET_IRQ_RING(n) /
 * #pragma cc45 net_irq_ring(n) at file scope: n bytes, 2048 to 32768, even),
 * which net_poll (and every call that waits) then takes them from: a
 * program busy elsewhere (drawing, disk I/O) no longer loses the frames that
 * come meanwhile (the controller itself holds only a few). Frames lost to
 * a full ring are counted in net_stats()->rx_lost. Call it after net_init
 * (net_init keeps it on). net_irq(0), and the program's exit (atexit), turn
 * it off: the KERNAL's IRQ vector ($0314) back and what the ring held lost.
 * 0, or -1 and errno ENOMEM. The handler is chained in the KERNAL's IRQ
 * vector, beside <hw_raster.h>'s and the program's; it runs only while
 * interrupts are on (not under sei, nor in the KERNAL's disk routines). A
 * program starting DMA jobs by hand starts them with interrupts held off, as
 * the library does (the handler's own jobs come between). Not with
 * hw_eth_recv_packet (the handler takes the frames). On a MEGA65: xemu
 * raises no Ethernet interrupt. */
__fastcall__ signed int net_irq(unsigned char on);
#define NET_IRQ_RING(n)                                                                           \
    asm(".global ___net_ring_size\n___net_ring_size = " #n "\n.assert " #n " >= 2048 && " #n         \
        " <= 32768 && (" #n " & 1) == 0, \"the ring is 2048 to 32768 bytes, an even number\"\n")

/* Frame taps: define either in the program and it is called with every
 * frame the stack takes (rx: after the controller's checks, before the
 * protocols) or sends (tx); the library's do nothing. Do not send or poll
 * from them. */
__fastcall__ void net_tap_rx(const unsigned char *frame, unsigned int len);
__fastcall__ void net_tap_tx(const unsigned char *frame, unsigned int len);

/* ICMP echo ("ping", stdlib/net_ping.c): net_ping_send sends an echo
 * request of size data bytes (0 to NET_PING_MAX) with sequence number seq
 * to ip: 1 sent; 0 not yet, the address being asked for by ARP (call
 * net_poll, then send again: the frame is built anew); -1 and errno
 * (EMSGSIZE, EHOSTUNREACH: no address or route yet), or the controller
 * busy. net_ping_recv polls the network once and gives the reply that came
 * for this program's requests (its identifier): 1 with *r filled, else 0.
 * One reply is kept until taken (a second before then is dropped), so ping
 * one at a time. Timing is the program's (clock(): frames). A request
 * answered with an ICMP error (#881: time exceeded, destination
 * unreachable, from a router) gives a reply too: its type and code say so,
 * from is the router's address, size 0. */
#define NET_PING_MAX 1472                /* (with full frames: see NET_FRAME_SIZE) */
typedef struct {
    in_addr_t from;                      /* who answered (network order) */
    unsigned int seq;                    /* the request's sequence number */
    unsigned int size;                   /* its data bytes (0: an error) */
    unsigned char ttl;                   /* the reply's time to live */
    unsigned char type;                  /* NET_ICMP_ECHO_REPLY, or an error for the request:
                                            NET_ICMP_TIME_EXCEEDED, NET_ICMP_UNREACH */
    unsigned char code;                  /* the error's (NET_UNREACH_*) */
} net_ping_reply_t;
#define NET_ICMP_ECHO_REPLY    0
#define NET_ICMP_UNREACH       3
#define NET_ICMP_TIME_EXCEEDED 11
#define NET_UNREACH_NET   0
#define NET_UNREACH_HOST  1
#define NET_UNREACH_PROTO 2
#define NET_UNREACH_PORT  3
#define NET_UNREACH_FRAG  4              /* fragmentation needed (DF set) */
#define NET_UNREACH_ADMIN 13             /* administratively prohibited */
__fastcall__ signed int net_ping_send(in_addr_t ip, unsigned int seq, unsigned int size);
__fastcall__ signed int net_ping_recv(net_ping_reply_t *r);
/* The TTL of the echo requests sent from now on (1-255; 0: 64, the
 * default): a router where it runs out answers with time exceeded, a
 * reply of type NET_ICMP_TIME_EXCEEDED from it (traceroute) */
__fastcall__ void net_ping_ttl(unsigned char ttl);
/* A ping and its reply waited for (stdlib/net_ping_wait.c): a request of
 * size data bytes (its own sequence numbers), sent again while ARP asks
 * for the next hop, the reply for it taken (into *reply unless NULL); the
 * round trip in microseconds (<time.h>'s clock_us), or -1 and errno
 * (ETIMEDOUT after net_timeout from the call; EMSGSIZE, EHOSTUNREACH).
 * The answer may be an ICMP error for the request (reply->type: time
 * exceeded, unreachable) rather than the echo reply: the round trip to the
 * router that sent it. */
__fastcall__ signed long net_ping(in_addr_t ip, unsigned int size, net_ping_reply_t *reply);

/* Network time (SNTP, RFC 4330; stdlib/net_sntp.c): the time from an NTP
 * server (a name or "a.b.c.d"; NULL: the one DHCP gave, net_info()->ntp,
 * else "pool.ntp.org") in *t as <time.h>'s time_t (seconds since
 * 2000-01-01, UTC) and nanoseconds, half the round trip added: ready for
 * clock_settime(CLOCK_REALTIME, t). The request is sent again every second;
 * 0, or -1 and errno: ETIMEDOUT after net_timeout from the call with no
 * answer (or none usable: the server not synchronized, a kiss-o'-death),
 * gethostbyname's errors, EMFILE when no socket is free. */
struct timespec;
__fastcall__ signed int net_sntp(const char *server, struct timespec *t);

/* ICMP errors (#881): define it in the program and it is called (from
 * net_poll) with every destination unreachable (type 3) and time exceeded
 * (11) that comes for what we sent: the router or host that sent it, the
 * type and code, and the original datagram as it came back (its IP header
 * and at least 8 bytes of its data: the UDP or TCP ports, an echo request's
 * identifier and sequence number), len bytes. The library's does nothing.
 * Do not send or poll from it. The stack also acts on them itself: a
 * connected UDP socket's next call fails with ECONNREFUSED (port or
 * protocol unreachable) or EHOSTUNREACH, a TCP connect still waiting for
 * the SYN-ACK at once; net_ping gets those for its requests. */
__fastcall__ void net_icmp_error(in_addr_t from, unsigned char type, unsigned char code,
                                 const unsigned char *orig, unsigned int len);

/* A line of text to the network, as Linux's netconsole: a UDP datagram to
 * net_log_to's address and port (broadcast, port 6666 at first), the
 * program's PETSCII sent as ASCII (a socket of the 4 taken while it sends,
 * closed after). The bytes sent, or -1 and errno. (nc -lu 6666 on a PC shows them.) */
signed int net_log(const char *fmt, ...);
__fastcall__ void net_log_to(in_addr_t ip, unsigned int port);

#endif
