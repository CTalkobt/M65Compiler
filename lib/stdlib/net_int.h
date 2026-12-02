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

#include <time.h>

/* the sockets (net_sock.c's table; net_tcp.c's TCP part) */
#define S_FREE 0
#define S_UDP  1
#define S_TCP  2

/* TCP states */
#define T_CLOSED     0
#define T_LISTEN     1
#define T_SYN_SENT   2
#define T_SYN_RCVD   3
#define T_ESTAB      4
#define T_FIN_WAIT1  5
#define T_FIN_WAIT2  6
#define T_CLOSING    7
#define T_TIME_WAIT  8
#define T_CLOSE_WAIT 9
#define T_LAST_ACK   10

typedef struct {
    unsigned char type, nonblock, connected;
    unsigned int port;                  /* network order; 0 not bound */
    unsigned char peer[4];
    unsigned int pport;                 /* network order */
    unsigned long buf;                  /* the receive ring's linear address */
    unsigned int head, used;            /* its oldest byte's offset, the bytes used */
    /* TCP */
    unsigned char state, err, rx_fin, closed, parent, backlog, accepted, retries;
    unsigned char fin_queued, fin_sent, resend;   /* (resend: a segment waited for ARP) */
    unsigned long txbuf;                /* the send ring: data from snd_una on */
    unsigned int txhead, txused;
    unsigned long iss, snd_una, snd_nxt, rcv_nxt;
    unsigned int snd_wnd, mss, adv_wnd;
    clock_t timer, rto;
} __net_sock_t;
extern __net_sock_t __net_sk[NET_MAX_SOCKETS];
void __net_ring_put(unsigned long base, unsigned int at, const unsigned char *src, unsigned int n);
void __net_ring_get(unsigned long base, unsigned int at, unsigned char *dst, unsigned int n);
signed int __net_fail(signed int e);
/* a socket's buffer from the far heap (NET_SOCK_BUF bytes): its linear address, 0 none */
unsigned long __net_sock_alloc(void);
unsigned int __net_ephemeral(void);
void __net_sock_free(signed int s);

/* net_tcp.c (weak in net_sock.c / net_core.c: linked by SOCK_STREAM, __net_sock_stream) */
void __net_tcp_in(const unsigned char *ip, const unsigned char *tcp, unsigned int len);
void __net_tcp_tick(void);
signed int __net_tcp_connect(signed int s);
signed int __net_tcp_send(signed int s, const void *buf, unsigned int len);
signed int __net_tcp_recv(signed int s, void *buf, unsigned int len);
signed int __net_tcp_close(signed int s);
unsigned char __net_tcp_open(signed int s);

/* net_udp.c (weak in net_core.c: a program without UDP links none of it) */
void __net_udp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len);
/* the datagram of len bytes at __net_tx + UDP_DATA sent from port sport
 * (network order) to dst:dport: as __net_ip_send */
signed char __net_udp_send(const unsigned char *dst, unsigned int sport, unsigned int dport, unsigned int len);

/* net_dhcp.c (weak in net_core.c) */
unsigned char __net_dhcp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len);
void __net_dhcp_tick(void);
