/* net_ping.c — <net.h>'s ICMP echo ("ping"): net_ping_send / net_ping_recv
 *
 * net_ping_send builds an echo request (RFC 792: type 8, the program's
 * identifier, the sequence number, size bytes of data 0, 1, 2 ...) in the
 * stack's frame buffer and sends it with __net_ip_send. net_core.s45 hands
 * each echo reply whose checksum is right to __net_icmp_reply (this one,
 * replacing net_weak.s45's, which drops them); one with our identifier is
 * kept until net_ping_recv takes it (one at a time: a second that comes
 * before then is dropped). The identifier is random, from the first send.
 */

#include <net.h>
#include <errno.h>
#include <string.h>

extern unsigned char __net_tx[];
extern unsigned char __net_rx[];
__fastcall__ unsigned int __net_csum(const unsigned char *p, unsigned int len, unsigned long sum);
__fastcall__ unsigned int __net_random(void);
__fastcall__ signed char __net_ip_send(const unsigned char *dst, unsigned char proto, unsigned int len);

static unsigned int ping_id;
static unsigned char have;
static net_ping_reply_t kept;

/* (called from net_poll with an echo reply: the ICMP message, its length;
   it must not send) */
__fastcall__ void __net_icmp_reply(const unsigned char *icmp, unsigned int len) {
    if (have || len < 8 || !ping_id) return;
    if (icmp[4] != (unsigned char)(ping_id >> 8) || icmp[5] != (unsigned char)ping_id) return;
    kept.seq = ((unsigned int)icmp[6] << 8) | icmp[7];
    kept.size = len - 8;
    memcpy(&kept.from, __net_rx + 26, 4);
    kept.ttl = __net_rx[22];
    have = 1;
}

__fastcall__ signed int net_ping_send(in_addr_t ip, unsigned int seq, unsigned int size) {
    unsigned char *p = __net_tx + 34;
    unsigned int i, c;
    if (size > NET_PING_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    if (!ping_id) ping_id = __net_random() | 1;
    p[0] = 8;                           /* echo request */
    p[1] = 0;
    p[2] = 0;
    p[3] = 0;
    p[4] = (unsigned char)(ping_id >> 8);
    p[5] = (unsigned char)ping_id;
    p[6] = (unsigned char)(seq >> 8);
    p[7] = (unsigned char)seq;
    for (i = 0; i < size; i++) p[8 + i] = (unsigned char)i;
    c = __net_csum(p, size + 8, 0);
    p[2] = (unsigned char)(c >> 8);
    p[3] = (unsigned char)c;
    return __net_ip_send((const unsigned char *)&ip, IPPROTO_ICMP, size + 8);
}

__fastcall__ signed int net_ping_recv(net_ping_reply_t *r) {
    net_poll();
    if (!have) return 0;
    *r = kept;
    have = 0;
    return 1;
}
