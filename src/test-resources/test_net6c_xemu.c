/* test_net6c_xemu.c — <net.h>'s IPv6 (#889 steps 6-7) on net6_sim.h's
 * simulated network (test_net6_xemu.c has steps 2-4, test_net6b_xemu.c
 * step 5). Set up by net_slaac first. Results at $C0C0:
 *   [0] net_slaac: the global address from the router's prefix
 *   [1] gethostbyname2 (step 6): AF_INET6 by an AAAA query to the DNS
 *       server (a CNAME, then the AAAA record; the name sent in ASCII lower
 *       case), an address as it is (no query), NXDOMAIN (ENOENT),
 *       EAFNOSUPPORT
 *   [2] $AA sentinel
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

int main(void) {
    addrs();
    net_timeout(100);
    OUT[0] = FITS() && net_init() == 0 && net_slaac() == 0 && !memcmp(&net_info6()->addr, my_ga, 16);
    OUT[1] = t_dns();
    OUT[2] = 0xAA;
    return 0;
}
