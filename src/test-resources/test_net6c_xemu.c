/* test_net6c_xemu.c — <net.h>'s IPv6 (#889 steps 6-7: DNS, multicast) on net6_sim.h's
 * simulated network (test_net6_xemu.c has steps 2-4, test_net6b_xemu.c
 * step 5). Set up by net_slaac first. Results at $C0C0:
 *   [0] net_slaac: the global address from the router's prefix
 *   [1] gethostbyname2 (step 6): AF_INET6 by an AAAA query to the DNS
 *       server (a CNAME, then the AAAA record; the name sent in ASCII lower
 *       case), an address as it is (no query), NXDOMAIN (ENOENT),
 *       EAFNOSUPPORT
 *   [2] net_join6 / net_leave6 (step 7): the group in an MLDv2 report
 *       (CHANGE_TO_EXCLUDE); a datagram to it taken by the socket bound to
 *       its port, one to another group not; EINVAL (not a group), ENOMEM
 *       (a fifth); left: a CHANGE_TO_INCLUDE record, its datagrams dropped
 *   [3] $AA sentinel
 */
#include "net6_sim.h"

static int t_dns(void) {
    struct hostent *h;
    unsigned char a[16];
    unsigned char q0;
    h = gethostbyname2("EXAMPLE.com", AF_INET6);
    if (!h || h->h_addrtype != AF_INET6 || h->h_length != 16 || memcmp(h->h_addr_list[0], ex_aaaa, 16) ||
        h->h_addr_list[1] || dns_q != 1)
        return 0;
    q0 = dns_q;
    inet_pton(AF_INET6, "2001:db8::1", a);
    h = gethostbyname2("2001:db8::1", AF_INET6);
    if (!h || memcmp(h->h_addr, a, 16) || dns_q != q0) return 0;
    errno = 0;
    if (gethostbyname2("nosuch.test", AF_INET6) || errno != ENOENT) return 0;
    errno = 0;
    return !gethostbyname2("example.com", 99) && errno == EAFNOSUPPORT && !bad_sum;
}

/* the last MLD report has a record of type t for g */
static int mld_has(unsigned char t, const unsigned char *g) {
    const unsigned char *r = last_mld + 54 + 8 + 8;
    unsigned char n = last_mld[54 + 8 + 7];
    while (n--) {
        if (r[0] == t && !memcmp(r + 4, g, 16)) return 1;
        r += 20;
    }
    return 0;
}

static void put_group(const unsigned char *g, const char *d, unsigned int n) {
    unsigned char u[24], mac[6];
    unsigned char *f;
    mac[0] = mac[1] = 0x33;
    memcpy(mac + 2, g + 12, 4);
    p16(u, 5353);
    p16(u + 2, 5353);
    p16(u + 4, n + 8);
    u[6] = u[7] = 0;
    memcpy(u + 8, d, n);
    f = put6(p_mac, mac, peer, g, 17, 255, u, n + 8, 0);
    if (f) p16(f + 60, csum6(f + 14, f + 54, n + 8, 17));
}

static int t_mcast(void) {
    struct in6_addr g, g2, x;
    struct sockaddr_in6 to;
    unsigned char b[16];
    unsigned char m0 = mld, i;
    signed int s;
    inet_pton(AF_INET6, "ff02::fb", &g);
    inet_pton(AF_INET6, "ff02::fc", &g2);
    if (net_join6(&g) != 0 || mld != m0 + 1 || !mld_has(4, g.s6_addr) || net_join6(&g) != 0) return 0;
    s = socket(AF_INET6, SOCK_DGRAM, 0);
    sa6(&to, in6addr_any.s6_addr, 5353);
    if (s < 0 || bind(s, (struct sockaddr *)&to, sizeof to) != 0) return 0;
    net_nonblock(s, 1);
    put_group(g.s6_addr, "mdns", 4);
    put_group(g2.s6_addr, "nope", 4);
    net_poll();
    if (recv(s, b, sizeof b, 0) != 4 || memcmp(b, "mdns", 4)) return 0;
    errno = 0;
    if (recv(s, b, sizeof b, 0) != -1 || errno != EAGAIN) return 0;
    errno = 0;
    inet_pton(AF_INET6, "2001:db8::1", &x);
    if (net_join6(&x) != -1 || errno != EINVAL) return 0;
    for (i = 1; i <= 3; ++i) {
        x = g2;
        x.s6_addr[15] = 0x10 + i;
        if (net_join6(&x) != 0) return 0;
    }
    x.s6_addr[15] = 0x20;
    errno = 0;
    if (net_join6(&x) != -1 || errno != ENOMEM) return 0;
    m0 = mld;
    if (net_leave6(&g) != 0 || mld != m0 + 1 || !mld_has(3, g.s6_addr)) return 0;
    put_group(g.s6_addr, "gone", 4);
    net_poll();
    errno = 0;
    if (recv(s, b, sizeof b, 0) != -1 || errno != EAGAIN) return 0;
    errno = 0;
    if (net_leave6(&g) != -1 || errno != EINVAL) return 0;
    closesocket(s);
    return !bad_sum;
}

int main(void) {
    addrs();
    net_timeout(100);
    OUT[0] = FITS() && net_init() == 0 && net_slaac() == 0 && !memcmp(&net_info6()->addr, my_ga, 16);
    OUT[1] = t_dns();
    OUT[2] = t_mcast();
    OUT[3] = 0xAA;
    return 0;
}
