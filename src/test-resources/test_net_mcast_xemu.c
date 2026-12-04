/* test_net_mcast_xemu.c — <net.h>'s multicast and IGMPv2 (#887) on the
 * simulated network of tcp_sim.h (the router's frames put in by the test,
 * the stack's checked as they are sent)
 *   [0] a datagram for group 239.1.2.3 before it is joined: not taken
 *   [1] net_join: an IGMPv2 report to the group (its MAC 01:00:5E:01:02:03,
 *       TTL 1, the checksums right); the datagram now taken; one for a
 *       group not joined still not
 *   [2] a general query (to 224.0.0.1): a report for each group joined; a
 *       group-specific query for one not joined: nothing sent
 *   [3] sendto a group: the frame to its MAC, the address the group's
 *   [4] joined again: no new report; 4 groups at most (ENOMEM); EINVAL for
 *       an address that is not a group
 *   [5] net_leave: a leave to 224.0.0.2 (MAC 01:00:5E:00:00:02); the
 *       datagram no longer taken; leaving a group not joined: EINVAL
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 AA
 */
#include "tcp_sim.h"

#define PORT 5353

static const unsigned char grp[4] = {239, 1, 2, 3};
static const unsigned char other[4] = {239, 9, 9, 9};
static const unsigned char allhosts[4] = {224, 0, 0, 1};

/* a frame from the router to dst (a group: its multicast MAC), protocol
   proto, with n bytes of payload */
static void put_ip(const unsigned char *dst, unsigned char proto, const unsigned char *pl, unsigned int n) {
    unsigned char i, *f, *ip;
    if (qcount == QN) return;
    i = (unsigned char)((qhead + qcount) % QN);
    f = q[i];
    qcount++;
    memset(f, 0, FMAX);
    f[0] = 0x01; f[1] = 0x00; f[2] = 0x5E; f[3] = dst[1] & 0x7F; f[4] = dst[2]; f[5] = dst[3];
    memcpy(f + 6, gw_mac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + n);
    ip[8] = 1;
    ip[9] = proto;
    memcpy(ip + 12, gw_ip, 4);
    memcpy(ip + 16, dst, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    memcpy(ip + 20, pl, n);
    qlen[i] = 14 + 20 + n;
}

static void put_mudp(const unsigned char *dst, const char *text) {
    unsigned char u[24];
    unsigned int n = strlen(text);
    p16(u, 5353);
    p16(u + 2, PORT);
    p16(u + 4, 8 + n);
    p16(u + 6, 0);
    memcpy(u + 8, text, n);
    put_ip(dst, 17, u, 8 + n);
}

static void put_query(const unsigned char *dst, const unsigned char *group) {
    unsigned char m[8];
    m[0] = 0x11;
    m[1] = 100;
    p16(m + 2, 0);
    memcpy(m + 4, group, 4);
    p16(m + 2, fold(sum16(m, 8, 0)));
    put_ip(dst, 2, m, 8);
}

/* the last frame sent is IGMP type t for group g, to dst */
static unsigned char igmp_ok(unsigned char t, const unsigned char *g, const unsigned char *dst) {
    const unsigned char *ip = last + 14, *m = ip + 20;
    return last[0] == 0x01 && last[1] == 0x00 && last[2] == 0x5E && last[3] == (dst[1] & 0x7F) &&
           last[4] == dst[2] && last[5] == dst[3] && ip[9] == 2 && ip[8] == 1 && !memcmp(ip + 16, dst, 4) &&
           !fold(sum16(ip, 20, 0)) && m[0] == t && !memcmp(m + 4, g, 4) && !fold(sum16(m, 8, 0));
}

static signed int take(signed int u, unsigned char *buf) {
    drain();
    return recv(u, buf, 16, 0);
}

int main(void) {
    unsigned char i, ok, buf[16];
    signed int u, n;
    unsigned int before;
    struct sockaddr_in a;
    in_addr_t g;
    for (i = 0; i < 7; i++) RESULT(i) = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);
    memcpy(&g, grp, 4);
    u = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    ok = u >= 0 && bind(u, (struct sockaddr *)&a, sizeof a) == 0;
    net_nonblock(u, 1);

    /* [0] */
    put_mudp(grp, "early");
    ok = ok && take(u, buf) < 0 && errno == EAGAIN;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    n = net_join(g);
    ok = n == 0 && igmp_ok(0x16, grp, grp);
    put_mudp(grp, "hello");
    ok = ok && take(u, buf) == 5 && !memcmp(buf, "hello", 5);
    put_mudp(other, "nope");
    ok = ok && take(u, buf) < 0 && errno == EAGAIN;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    {
        static const unsigned char zero[4] = {0, 0, 0, 0};
        before = sent;
        put_query(allhosts, zero);
        drain();
        ok = sent == before + 1 && igmp_ok(0x16, grp, grp);
        before = sent;
        put_query(other, other);
        drain();
        ok = ok && sent == before;
    }
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    memcpy(&a.sin_addr.s_addr, grp, 4);
    a.sin_port = htons(4000);
    n = sendto(u, "mc", 2, 0, (struct sockaddr *)&a, sizeof a);
    ok = n == 2 && last[0] == 0x01 && last[1] == 0x00 && last[2] == 0x5E && last[3] == 1 && last[4] == 2 &&
         last[5] == 3 && !memcmp(last + 30, grp, 4) && last[23] == 17;
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    before = sent;
    ok = net_join(g) == 0 && sent == before;
    ok = ok && net_join(inet_addr("239.0.0.1")) == 0 && net_join(inet_addr("239.0.0.2")) == 0 &&
         net_join(inet_addr("239.0.0.3")) == 0;
    ok = ok && net_join(inet_addr("239.0.0.4")) < 0 && errno == ENOMEM;
    ok = ok && net_join(inet_addr("10.0.0.1")) < 0 && errno == EINVAL;
    ok = ok && net_leave(inet_addr("239.0.0.1")) == 0 && net_leave(inet_addr("239.0.0.2")) == 0 &&
         net_leave(inet_addr("239.0.0.3")) == 0;
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    {
        static const unsigned char routers[4] = {224, 0, 0, 2};
        ok = net_leave(g) == 0 && igmp_ok(0x17, grp, routers);
        put_mudp(grp, "late");
        ok = ok && take(u, buf) < 0 && errno == EAGAIN;
        ok = ok && net_leave(g) < 0 && errno == EINVAL;
    }
    RESULT(5) = ok ? 6 : 0;

    closesocket(u);
    RESULT(6) = 0xAA;
    return 0;
}
