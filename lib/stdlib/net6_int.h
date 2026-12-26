/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net6_int.h — <net.h>'s IPv6 (#889): what the net6_*.c members share
 *
 * The frame in is __net_rx (the core's net_poll hands one with EtherType
 * 86DD to __net6_in), a frame to send is built in __net_tx (or a buffer of
 * the caller's) with the upper-layer message at +54 (after the Ethernet
 * header and IPv6's 40 bytes) and sent by __net6_out, which fills in the
 * IPv6 header, chooses our source address, makes the ICMPv6 / UDP / TCP
 * checksum and finds the next hop's MAC (Neighbor Discovery).
 */
#ifndef _NET6_INT_H
#define _NET6_INT_H
#include <net.h>

extern unsigned char __net_tx[];
extern unsigned char __net_rx[];
extern unsigned char __net_frame_max[];     /* (its address is the value) */
#define NET6_FRAME_MAX ((unsigned int)__net_frame_max)

__fastcall__ unsigned long __net_csum_add(const unsigned char *p, unsigned int len, unsigned long sum);
__fastcall__ unsigned int __net_csum(const unsigned char *p, unsigned int len, unsigned long sum);
__fastcall__ unsigned char __net_waiting(unsigned long t);
__fastcall__ unsigned char __net_drv_send(const unsigned char *buf, unsigned int len);
extern unsigned char __net_cfg[];           /* net_info_t: the MAC at +16 */

/* net6_core.c */
extern net6_info_t __net6_cfg;
extern unsigned char __net6_on;             /* IPv6 frames taken (net_slaac / net_config6 ran) */
extern unsigned char __net6_tent[16];       /* an address under DAD (:: none) */
extern unsigned char __net6_dup;            /* DAD: someone else has __net6_tent */
extern unsigned char __net6_src_any;        /* send from :: (DAD's NS) */
extern unsigned char __net6_hops;           /* the next send's hop limit (0: the router's) */
extern const unsigned char __net6_allnodes[16];
__fastcall__ unsigned char __net6_fill(unsigned char *f, const unsigned char *dst, unsigned char nh, unsigned int len);
__fastcall__ signed char __net6_xmit(unsigned char *f, unsigned int len, const unsigned char *mac);
__fastcall__ signed char __net6_out(unsigned char *f, const unsigned char *dst, unsigned char nh,
                                    unsigned int len, const unsigned char *mac);
__fastcall__ void __net6_in(unsigned int len);
__fastcall__ unsigned char __net6_is_mine(const unsigned char *a);   /* 1 ours, 2 tentative */
__fastcall__ void __net6_snm(unsigned char *group, const unsigned char *a);  /* a's solicited-node group */
__fastcall__ void __net6_enable(void);

/* net6_nd.c: Neighbor Discovery (RFC 4861) */
__fastcall__ const unsigned char *__net6_nd_mac(const unsigned char *ip);
__fastcall__ void __net6_nd_learn(const unsigned char *ip, const unsigned char *mac);
__fastcall__ void __net6_nd_in(const unsigned char *ip6, const unsigned char *icmp, unsigned int len);
__fastcall__ void __net6_nd_ns(const unsigned char *target);
__fastcall__ void __net6_mld_report(void);
__fastcall__ signed char __net6_dad(const unsigned char *a);
__fastcall__ void __net6_eui64(unsigned char *a);

/* net6_sock.c: UDP / TCP over IPv6 through the IPv4 sockets (tokens) */
__fastcall__ signed char __net6_ip_send(const unsigned char *dst, unsigned char proto, unsigned int len);

/* net6_weak.s45: the optional parts' hooks, which do nothing unless linked */
__fastcall__ void __net6_ra_in(const unsigned char *ip6, const unsigned char *icmp, unsigned int len);
__fastcall__ void __net6_icmp_reply(const unsigned char *ip6, const unsigned char *icmp, unsigned int len);
__fastcall__ void __net6_icmp_sock(const unsigned char *ip6, const unsigned char *icmp, unsigned int len);
__fastcall__ void __net6_udp_in(const unsigned char *ip6, const unsigned char *udp, unsigned int len);
__fastcall__ void __net6_tcp_in(const unsigned char *ip6, const unsigned char *tcp, unsigned int len);
__fastcall__ unsigned char __net6_mc_member(const unsigned char *group);
__fastcall__ unsigned char __net6_mc_records(unsigned char *r);

#define NH_HOPOPT 0
#define NH_TCP    6
#define NH_UDP    17
#define NH_ROUTE  43
#define NH_FRAG   44
#define NH_ICMP6  58
#define NH_NONE   59
#define NH_DSTOPT 60

#endif
