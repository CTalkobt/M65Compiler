/* net_core.c — <net.h>'s core (#855): the configuration, net_poll, ARP,
 * IPv4 and ICMP echo
 *
 * A frame is read into __net_rx and a frame to send built in __net_tx (both
 * here, 1516 bytes). ARP: a cache of ARP_N addresses (learnt from replies
 * and from requests for us, RFC 826), requests answered; an address not
 * known yet is asked for (again after a second) and the caller retries.
 * IPv4: version 4, the header's length and checksum, the total length
 * within the frame, for us (or broadcast) and not a fragment, else dropped;
 * sent with TTL 64 and no options, through the gateway when the address is
 * not on our network. ICMP: echo requests answered. UDP and DHCP are
 * net_sock.c's and net_dhcp.c's, reached through weak defaults here, so a
 * program links only what it uses.
 */

#include "net_int.h"
#include <string.h>
#include <time.h>
#include <errno.h>

#define HW_RANDOM (*(volatile unsigned char *)0xD7EF)

unsigned char __net_rx[NET_FRAME], __net_tx[NET_FRAME];
net_info_t __net_cfg;
unsigned int __net_wait = 250;           /* 5 s at 50 frames a second */
unsigned char __net_bcast_ok;

static const unsigned char bcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

/* ---- weak defaults (net_sock.c, net_dhcp.c) ---- */

#pragma weak __net_udp_in
void __net_udp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len) {
    (void)ip; (void)udp; (void)len;
}
#pragma weak __net_dhcp_in
unsigned char __net_dhcp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len) {
    (void)ip; (void)udp; (void)len;
    return 0;
}
#pragma weak __net_dhcp_tick
void __net_dhcp_tick(void) { }
#pragma weak __net_tcp_in
void __net_tcp_in(const unsigned char *ip, const unsigned char *tcp, unsigned int len) {
    (void)ip; (void)tcp; (void)len;
}
#pragma weak __net_tcp_tick
void __net_tcp_tick(void) { }

/* ---- helpers ---- */

unsigned int __net_get16(const unsigned char *p) {
    return ((unsigned int)p[0] << 8) | p[1];
}

void __net_put16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

/* the 16-bit words of p (big-endian; an odd last byte padded) added to sum */
unsigned long __net_csum_add(const unsigned char *p, unsigned int len, unsigned long sum) {
    while (len > 1) {
        sum += ((unsigned int)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len) sum += (unsigned int)p[0] << 8;
    return sum;
}

/* the Internet checksum of p (and what sum has already), complemented */
unsigned int __net_csum(const unsigned char *p, unsigned int len, unsigned long sum) {
    sum = __net_csum_add(p, len, sum);
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (unsigned int)~sum;
}

unsigned int __net_random(void) {
    static unsigned int x = 0x2A5B;
    x ^= (unsigned int)HW_RANDOM | ((unsigned int)HW_RANDOM << 8);
    x ^= x << 7;
    x ^= x >> 9;
    x ^= (unsigned int)clock();
    return x;
}

unsigned char __net_waiting(unsigned long t) {
    if (!__net_wait) return 1;
    return (unsigned long)(clock() - t) < __net_wait;
}

/* ---- the configuration ---- */

signed int net_init(void) {
    memset(&__net_cfg, 0, sizeof __net_cfg);
    if (__net_drv_init(__net_cfg.mac)) {
        errno = EIO;
        return -1;
    }
    return 0;
}

void net_config(in_addr_t ip, in_addr_t mask, in_addr_t gateway, in_addr_t dns) {
    __net_cfg.ip = ip;
    __net_cfg.mask = mask;
    __net_cfg.gateway = gateway;
    __net_cfg.dns = dns;
    __net_cfg.lease = 0;
}

void net_timeout(unsigned int frames) {
    __net_wait = frames;
}

const net_info_t *net_info(void) {
    return &__net_cfg;
}

/* ---- ARP ---- */

#define ARP_N 4
static struct { unsigned char ip[4], mac[6], used; } arp[ARP_N];
static unsigned char arp_next;
static unsigned char asked_ip[4];
static clock_t asked_at;

static void arp_learn(const unsigned char *ip, const unsigned char *mac) {
    unsigned char i;
    for (i = 0; i < ARP_N; i++)
        if (arp[i].used && !memcmp(arp[i].ip, ip, 4)) {
            memcpy(arp[i].mac, mac, 6);
            return;
        }
    i = arp_next;
    arp_next = (unsigned char)((arp_next + 1) % ARP_N);
    memcpy(arp[i].ip, ip, 4);
    memcpy(arp[i].mac, mac, 6);
    arp[i].used = 1;
}

static void eth_header(unsigned char *f, const unsigned char *dst, unsigned int type) {
    memcpy(f, dst, 6);
    memcpy(f + 6, __net_cfg.mac, 6);
    __net_put16(f + 12, type);
}

/* an ARP packet (op 1 request, 2 reply) to tha / tpa, from us: in a buffer
 * of its own (__net_tx may hold a datagram waiting for this answer) */
static unsigned char arp_tx[ETH_HDR + 28];

static void arp_send(unsigned char op, const unsigned char *eth_dst, const unsigned char *tha, const unsigned char *tpa) {
    unsigned char *a = arp_tx + ETH_HDR;
    eth_header(arp_tx, eth_dst, 0x0806);
    __net_put16(a, 1);                      /* Ethernet */
    __net_put16(a + 2, 0x0800);             /* IPv4 */
    a[4] = 6;
    a[5] = 4;
    __net_put16(a + 6, op);
    memcpy(a + 8, __net_cfg.mac, 6);
    memcpy(a + 14, &__net_cfg.ip, 4);
    memcpy(a + 18, tha, 6);
    memcpy(a + 24, tpa, 4);
    __net_drv_send(arp_tx, ETH_HDR + 28);
}

static void arp_in(unsigned int len) {
    const unsigned char *a = __net_rx + ETH_HDR;
    unsigned int op;
    if (len < ETH_HDR + 28) return;
    if (__net_get16(a) != 1 || __net_get16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4) return;
    op = __net_get16(a + 6);
    if (!__net_cfg.ip || memcmp(a + 24, &__net_cfg.ip, 4)) {
        /* not for us: a reply still teaches an address we asked for */
        if (op == 2 && !memcmp(a + 14, asked_ip, 4)) arp_learn(a + 14, a + 8);
        return;
    }
    arp_learn(a + 14, a + 8);               /* (RFC 826: the sender, merged) */
    if (op == 1) {
        unsigned char sha[6], spa[4];
        memcpy(sha, a + 8, 6);
        memcpy(spa, a + 14, 4);
        arp_send(2, sha, sha, spa);
    }
}

/* the MAC for ip (4 bytes) into mac: 1; 0 when it is being asked for */
static unsigned char arp_resolve(const unsigned char *ip, unsigned char *mac) {
    unsigned char i;
    static const unsigned char zero[6] = {0, 0, 0, 0, 0, 0};
    for (i = 0; i < ARP_N; i++)
        if (arp[i].used && !memcmp(arp[i].ip, ip, 4)) {
            memcpy(mac, arp[i].mac, 6);
            return 1;
        }
    if (memcmp(asked_ip, ip, 4) || (unsigned long)(clock() - asked_at) > (unsigned long)CLOCKS_PER_SEC) {
        memcpy(asked_ip, ip, 4);
        asked_at = clock();
        arp_send(1, bcast_mac, zero, ip);
    }
    return 0;
}

/* ---- IPv4 ---- */

static unsigned int ip_id;

signed char __net_ip_send(const unsigned char *dst, unsigned char proto, unsigned int len) {
    unsigned char *h = __net_tx + ETH_HDR, mac[6];
    const unsigned char *hop = dst;
    unsigned long d, m, me;
    if (len > 1514 - ETH_HDR - IP_HDR) {
        errno = EMSGSIZE;
        return -1;
    }
    memcpy(&d, dst, 4);
    m = __net_cfg.mask;
    me = __net_cfg.ip;
    if (d == INADDR_BROADCAST || (me && m && (d | m) == INADDR_BROADCAST && ((d ^ me) & m) == 0))
        memcpy(mac, bcast_mac, 6);          /* broadcast, ours or the subnet's */
    else {
        if (!me) {
            errno = EHOSTUNREACH;
            return -1;
        }
        if ((d ^ me) & m) {                 /* not on our network: the gateway */
            if (!__net_cfg.gateway) {
                errno = EHOSTUNREACH;
                return -1;
            }
            hop = (const unsigned char *)&__net_cfg.gateway;
        }
        if (!arp_resolve(hop, mac)) return 0;
    }
    eth_header(__net_tx, mac, 0x0800);
    h[0] = 0x45;
    h[1] = 0;
    __net_put16(h + 2, IP_HDR + len);
    __net_put16(h + 4, ++ip_id);
    h[6] = 0x40;                            /* don't fragment */
    h[7] = 0;
    h[8] = 64;
    h[9] = proto;
    h[10] = h[11] = 0;
    memcpy(h + 12, &__net_cfg.ip, 4);
    memcpy(h + 16, dst, 4);
    __net_put16(h + 10, __net_csum(h, IP_HDR, 0));
    return __net_drv_send(__net_tx, ETH_HDR + IP_HDR + len) ? 1 : -1;
}

static void icmp_in(const unsigned char *ip, const unsigned char *icmp, unsigned int len) {
    unsigned char *o = __net_tx + ETH_HDR + IP_HDR;
    unsigned char src[4];
    if (len < 8 || icmp[0] != 8) return;    /* echo requests only */
    if (__net_csum(icmp, len, 0)) return;
    if (len > 1514 - ETH_HDR - IP_HDR) return;
    memcpy(src, ip + 12, 4);
    memcpy(o, icmp, len);
    o[0] = 0;                               /* echo reply */
    o[2] = o[3] = 0;
    __net_put16(o + 2, __net_csum(o, len, 0));
    __net_ip_send(src, IPPROTO_ICMP, len);
}

static void ip_in(unsigned int len) {
    const unsigned char *ip = __net_rx + ETH_HDR;
    unsigned int hl, tl;
    unsigned long dst;
    if (len < ETH_HDR + IP_HDR || (ip[0] >> 4) != 4) return;
    hl = (unsigned int)(ip[0] & 0x0F) << 2;
    tl = __net_get16(ip + 2);
    if (hl < IP_HDR || tl < hl || tl > len - ETH_HDR) return;
    if (__net_csum(ip, hl, 0)) return;
    if ((ip[6] & 0x3F) || ip[7]) return;    /* a fragment (MF or an offset) */
    memcpy(&dst, ip + 16, 4);
    if (dst != __net_cfg.ip && dst != INADDR_BROADCAST &&
        !(__net_cfg.mask && (dst | __net_cfg.mask) == INADDR_BROADCAST && ((dst ^ __net_cfg.ip) & __net_cfg.mask) == 0) &&
        !__net_bcast_ok)
        return;
    if (ip[9] == IPPROTO_ICMP) icmp_in(ip, ip + hl, tl - hl);
    else if (ip[9] == IPPROTO_TCP && tl - hl >= 20 && !__net_bcast_ok) {
        const unsigned char *tcp = ip + hl;
        unsigned long s = __net_csum_add(ip + 12, 8, 0);
        s += IPPROTO_TCP;
        s += tl - hl;
        if (__net_csum(tcp, tl - hl, s)) return;
        if (dst != __net_cfg.ip) return;    /* (TCP: our address only) */
        __net_tcp_in(ip, tcp, tl - hl);
    }
    else if (ip[9] == IPPROTO_UDP && tl - hl >= UDP_HDR) {
        const unsigned char *udp = ip + hl;
        unsigned int ul = __net_get16(udp + 4);
        if (ul < UDP_HDR || ul > tl - hl) return;
        if (udp[6] | udp[7]) {              /* a checksum given: checked (with the pseudo-header) */
            unsigned long s = __net_csum_add(ip + 12, 8, 0);
            s += IPPROTO_UDP;
            s += ul;
            if (__net_csum(udp, ul, s)) return;
        }
        if (__net_get16(udp + 2) == 68 && __net_dhcp_in(ip, udp, ul)) return;
        __net_udp_in(ip, udp, ul);
    }
}

void net_poll(void) {
    unsigned char n;
    for (n = 0; n < 8; n++) {               /* a burst at a time */
        unsigned int len = __net_drv_recv(__net_rx);
        unsigned int type;
        if (!len) break;
        if (memcmp(__net_rx, __net_cfg.mac, 6) && memcmp(__net_rx, bcast_mac, 6)) continue;
        type = __net_get16(__net_rx + 12);
        if (type == 0x0806) arp_in(len);
        else if (type == 0x0800) ip_in(len);
    }
    __net_dhcp_tick();
    __net_tcp_tick();
}
