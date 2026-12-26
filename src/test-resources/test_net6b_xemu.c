/* test_net6b_xemu.c — <net.h>'s IPv6 (#889 step 5: TCP) on net6_sim.h's
 * simulated network (test_net6_xemu.c has steps 2-4, test_net6c_xemu.c
 * steps 6-7: together they do not fit bank 0 as one program). Set up by net_slaac first. Results at $C0C0:
 *   [0] net_slaac: the global address from the router's prefix
 *   [1] TCP over IPv6 (step 5): connect to [2001:db8:2::9]:80 (our SYN's
 *       MSS 1440 at most), send and recv (the router echoes), close (FINs);
 *       listen on [::]:8080: a SYN with MSS 1460 answered with a SYN-ACK of
 *       MSS 1440 at most, accept's sockaddr_in6, data both ways
 *   [2] $AA sentinel
 */
#include "net6_sim.h"

static int t_tcp(void) {
    struct sockaddr_in6 to, from;
    socklen_t fl;
    unsigned char b[32];
    const unsigned char *u = last_tcp + 54;
    signed int s, l, c;
    unsigned char i;
    unsigned long their;
    s = socket(AF_INET6, SOCK_STREAM, 0);
    sa6(&to, far6, 80);
    if (s < 0 || connect(s, (struct sockaddr *)&to, sizeof to) != 0) return 0;
    if (!syn_mss || syn_mss > 1440) return 0;
    if (send(s, "GET /", 5, 0) != 5 || recv(s, b, sizeof b, 0) != 5 || memcmp(b, "GET /", 5)) return 0;
    closesocket(s);
    for (i = 0; i < 20 && !tcp_fin; ++i) net_poll();
    if (!tcp_fin) return 0;
    l = socket(AF_INET6, SOCK_STREAM, 0);
    sa6(&to, in6addr_any.s6_addr, 8080);
    if (l < 0 || bind(l, (struct sockaddr *)&to, sizeof to) != 0 || listen(l, 1) != 0) return 0;
    put_tcp(far6, 4321, net_info6()->addr.s6_addr, 8080, 5000, 0, 0x02, 1460, 0, 0);
    net_poll();
    if (u[13] != 0x12 || g32(u + 8) != 5001 || memcmp(last_tcp, r_mac, 6) || memcmp(last_tcp + 38, far6, 16) ||
        g16(u + 2) != 4321 || (u[12] >> 4) < 6 || u[20] != 2 || !g16(u + 22) || g16(u + 22) > 1440)
        return 0;
    their = g32(u + 4);
    put_tcp(far6, 4321, net_info6()->addr.s6_addr, 8080, 5001, their + 1, 0x18, 0, (const unsigned char *)"hi6", 3);
    fl = sizeof from;
    c = accept(l, (struct sockaddr *)&from, &fl);
    if (c < 0 || fl != 28 || from.sin6_family != AF_INET6 || from.sin6_port != htons(4321) ||
        memcmp(&from.sin6_addr, far6, 16))
        return 0;
    if (recv(c, b, sizeof b, 0) != 3 || memcmp(b, "hi6", 3)) return 0;
    if (send(c, "ok", 2, 0) != 2 || g16(u + 2) != 4321 || memcmp(u + (u[12] >> 4) * 4, "ok", 2)) return 0;
    closesocket(c);
    closesocket(l);
    return !bad_sum && max_dl <= 1440;
}

int main(void) {
    addrs();
    net_timeout(100);
    OUT[0] = FITS() && net_init() == 0 && net_slaac() == 0 && !memcmp(&net_info6()->addr, my_ga, 16);
    OUT[1] = t_tcp();
    OUT[2] = 0xAA;
    return 0;
}
