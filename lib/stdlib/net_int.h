/* net_int.h — <net.h>'s own declarations, shared by stdlib/net_*.c (not installed) */
#pragma once

#include <net.h>

#define NET_FRAME 1516                  /* 1514 and a byte of padding (odd lengths), rounded */
#define ETH_HDR   14
#define IP_HDR    20
#define UDP_HDR   8
#define UDP_DATA  (ETH_HDR + IP_HDR + UDP_HDR)
#define UDP_MAX   (1514 - UDP_DATA)

/* the controller (net_drv.c, or a test's own) */
unsigned char __net_drv_init(unsigned char *mac);
unsigned int __net_drv_recv(unsigned char *buf);
unsigned char __net_drv_send(const unsigned char *buf, unsigned int len);

/* net_core.c */
extern unsigned char __net_rx[NET_FRAME], __net_tx[NET_FRAME];
extern net_info_t __net_cfg;
extern unsigned int __net_wait;          /* net_timeout's frames (0 forever) */
extern unsigned char __net_bcast_ok;     /* DHCP running: IP frames for any address taken */
unsigned int __net_get16(const unsigned char *p);
void __net_put16(unsigned char *p, unsigned int v);
unsigned int __net_csum(const unsigned char *p, unsigned int len, unsigned long sum);
unsigned long __net_csum_add(const unsigned char *p, unsigned int len, unsigned long sum);
unsigned int __net_random(void);
/* the datagram of len bytes at __net_tx + ETH_HDR + IP_HDR sent to dst
 * (4 bytes): 1 sent, 0 waiting for ARP (an ARP request sent), -1 no route */
signed char __net_ip_send(const unsigned char *dst, unsigned char proto, unsigned int len);
/* time left of a wait begun at t (net_timeout): 0 when it is over */
unsigned char __net_waiting(unsigned long t);

/* net_udp.c (weak in net_core.c: a program without UDP links none of it) */
void __net_udp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len);
/* the datagram of len bytes at __net_tx + UDP_DATA sent from port sport
 * (network order) to dst:dport: as __net_ip_send */
signed char __net_udp_send(const unsigned char *dst, unsigned int sport, unsigned int dport, unsigned int len);

/* net_dhcp.c (weak in net_core.c) */
unsigned char __net_dhcp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len);
void __net_dhcp_tick(void);
