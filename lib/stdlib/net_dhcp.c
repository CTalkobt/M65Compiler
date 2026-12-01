/* net_dhcp.c — <net.h>'s net_dhcp (#855): an address from a DHCP server
 * (RFC 2131), and the lease renewed
 *
 * DISCOVER (broadcast) -> OFFER -> REQUEST (broadcast, the offered address
 * and the server's id) -> ACK: the address, mask (option 1), gateway (3),
 * DNS server (6) and lease (51; T1 58, T2 59, else a half and 7/8 of it). A
 * NAK starts again; DISCOVER and REQUEST are sent again every 2 s while
 * waiting, for up to 3 times net_timeout's time (net_timeout 0: forever).
 * net_poll then renews: at T1 a REQUEST to the server (unicast, every 4 s), at
 * T2 broadcast; an ACK starts the lease again, and at its end without one
 * the address is dropped (net_info()->ip 0: call net_dhcp again).
 * While net_dhcp waits, IP frames for any address are taken (the server may
 * send the offer to the offered address).
 */

#include "net_int.h"
#include <string.h>
#include <errno.h>
#include <time.h>

#define D_IDLE      0
#define D_SELECT    1                   /* DISCOVER sent */
#define D_REQUEST   2                   /* REQUEST sent */
#define D_BOUND     3
#define D_RENEW     4
#define D_REBIND    5

static unsigned char state, got;        /* got: 1 OFFER, 2 ACK, 3 NAK */
static unsigned char xid[4], offered[4], server[4];
static unsigned char o_mask[4], o_router[4], o_dns[4];
static unsigned long o_lease, o_t1, o_t2;
static clock_t bound_at, sent_at;
static unsigned long t1, t2, tend;     /* frames after bound_at */

static const unsigned char bcast[4] = {255, 255, 255, 255};

static unsigned long get32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

/* a DHCP message of type (and the requested address / server id when
 * asked) to dst; renewing: ciaddr is ours */
static void dhcp_send(unsigned char type, const unsigned char *dst, unsigned char ask) {
    unsigned char *d = __net_tx + UDP_DATA, *o;
    memset(d, 0, 240);
    d[0] = 1;                           /* BOOTREQUEST */
    d[1] = 1;                           /* Ethernet */
    d[2] = 6;
    memcpy(d + 4, xid, 4);
    if (state == D_RENEW || state == D_REBIND) memcpy(d + 12, &__net_cfg.ip, 4);
    else d[10] = 0x80;                  /* broadcast replies, please */
    memcpy(d + 28, __net_cfg.mac, 6);
    d[236] = 99;                        /* the magic cookie */
    d[237] = 130;
    d[238] = 83;
    d[239] = 99;
    o = d + 240;
    *o++ = 53; *o++ = 1; *o++ = type;
    if (ask) {
        *o++ = 50; *o++ = 4; memcpy(o, offered, 4); o += 4;
        *o++ = 54; *o++ = 4; memcpy(o, server, 4); o += 4;
    }
    *o++ = 55; *o++ = 3; *o++ = 1; *o++ = 3; *o++ = 6;     /* mask, router, DNS */
    *o++ = 255;
    sent_at = clock();
    __net_udp_send(dst, htons(68), htons(67), (unsigned int)(o - d));
}

unsigned char __net_dhcp_in(const unsigned char *ip, const unsigned char *udp, unsigned int len) {
    const unsigned char *d = udp + UDP_HDR, *o, *end;
    unsigned char type = 0;
    (void)ip;
    if (state == D_IDLE || state == D_BOUND) return 0;
    if (len < UDP_HDR + 240 || d[0] != 2 || memcmp(d + 4, xid, 4) || memcmp(d + 28, __net_cfg.mac, 6)) return 0;
    if (d[236] != 99 || d[237] != 130 || d[238] != 83 || d[239] != 99) return 0;
    o = d + 240;
    end = udp + len;
    memset(o_mask, 0, 4);
    memset(o_router, 0, 4);
    memset(o_dns, 0, 4);
    o_lease = o_t1 = o_t2 = 0;
    while (o < end && *o != 255) {
        unsigned char c = *o, n;
        if (c == 0) { o++; continue; }
        if (o + 2 > end) break;
        n = o[1];
        if (o + 2 + n > end) break;
        if (c == 53 && n >= 1) type = o[2];
        else if (c == 54 && n >= 4 && state == D_SELECT) memcpy(server, o + 2, 4);
        else if (c == 1 && n >= 4) memcpy(o_mask, o + 2, 4);
        else if (c == 3 && n >= 4) memcpy(o_router, o + 2, 4);
        else if (c == 6 && n >= 4) memcpy(o_dns, o + 2, 4);
        else if (c == 51 && n >= 4) o_lease = get32(o + 2);
        else if (c == 58 && n >= 4) o_t1 = get32(o + 2);
        else if (c == 59 && n >= 4) o_t2 = get32(o + 2);
        o += 2 + n;
    }
    if (state == D_SELECT && type == 2) {
        memcpy(offered, d + 16, 4);
        got = 1;
    } else if (state != D_SELECT && type == 5) {
        memcpy(offered, d + 16, 4);
        got = 2;
    } else if (state != D_SELECT && type == 6) {
        got = 3;
    }
    return 1;
}

/* the ACK taken: the configuration and the lease's times */
static void bind_lease(void) {
    unsigned long hz = (unsigned long)CLOCKS_PER_SEC;
    memcpy(&__net_cfg.ip, offered, 4);
    memcpy(&__net_cfg.mask, o_mask, 4);
    memcpy(&__net_cfg.gateway, o_router, 4);
    memcpy(&__net_cfg.dns, o_dns, 4);
    __net_cfg.lease = o_lease;
    bound_at = clock();
    if (!o_lease || o_lease >= 0xFFFFFFFFUL / hz) {
        t1 = t2 = tend = 0;             /* (none, or for ever: no renewal) */
        __net_cfg.lease = 0;
    } else {
        tend = o_lease * hz;
        t1 = (o_t1 && o_t1 < o_lease ? o_t1 : o_lease / 2) * hz;
        t2 = (o_t2 && o_t2 < o_lease ? o_t2 : o_lease / 8 * 7) * hz;
    }
    state = D_BOUND;
    __net_bcast_ok = 0;
}

signed int net_dhcp(void) {
    clock_t start = clock();
    unsigned long limit = (unsigned long)__net_wait * 3;
    unsigned long two = 2UL * (unsigned long)CLOCKS_PER_SEC;
    unsigned int r = __net_random();
    xid[0] = (unsigned char)r;
    xid[1] = (unsigned char)(r >> 8);
    r = __net_random();
    xid[2] = (unsigned char)r;
    xid[3] = (unsigned char)(r >> 8);
    __net_cfg.ip = 0;
    __net_bcast_ok = 1;
    state = D_SELECT;
    got = 0;
    dhcp_send(1, bcast, 0);             /* DISCOVER */
    for (;;) {
        net_poll();
        if (got == 1) {                 /* OFFER: REQUEST it */
            got = 0;
            state = D_REQUEST;
            dhcp_send(3, bcast, 1);
        } else if (got == 2) {          /* ACK */
            bind_lease();
            return 0;
        } else if (got == 3) {          /* NAK: from the start */
            got = 0;
            state = D_SELECT;
            dhcp_send(1, bcast, 0);
        }
        if (limit && (unsigned long)(clock() - start) > limit) break;
        if ((unsigned long)(clock() - sent_at) > two) {
            if (state == D_SELECT) dhcp_send(1, bcast, 0);
            else dhcp_send(3, bcast, 1);
        }
    }
    state = D_IDLE;
    __net_bcast_ok = 0;
    errno = ETIMEDOUT;
    return -1;
}

/* net_poll's: the lease's renewal */
void __net_dhcp_tick(void) {
    unsigned long now;
    if (state < D_BOUND || !tend) return;
    now = (unsigned long)(clock() - bound_at);
    __net_cfg.lease = now < tend ? (tend - now) / (unsigned long)CLOCKS_PER_SEC : 0;
    if (got == 2) {                     /* renewed */
        got = 0;
        bind_lease();
        return;
    }
    if (got == 3 || now >= tend) {      /* refused, or over: no address */
        got = 0;
        state = D_IDLE;
        __net_cfg.ip = 0;
        __net_cfg.lease = 0;
        return;
    }
    if (now >= t2 && state != D_REBIND) {
        state = D_REBIND;
        dhcp_send(3, bcast, 0);
    } else if (now >= t1 && state == D_BOUND) {
        state = D_RENEW;
        dhcp_send(3, server, 0);
    } else if (state >= D_RENEW && (unsigned long)(clock() - sent_at) > 4UL * (unsigned long)CLOCKS_PER_SEC) {
        dhcp_send(3, state == D_REBIND ? bcast : server, 0);
    }
}
