/* net899_hw.c — <net.h>'s DHCP, ARP and DNS additions (#899) on a real
 * network. Built with NET_DHCP_PROBE (the offered address probed first).
 *   1. net_dhcp: the address, both DNS servers, the domain name
 *   2. net_arp_probe: the PC's address (taken: 1), the router's (1), .251
 *      in our network (0: free where it was run; .250 there is a device's,
 *      and the probe said 1)
 *   3. gethostbyname: 4 names, then the same 4 again (kept: no time), a fifth
 *   4. the second server: net_dns_servers(10.255.255.1, the real one): the
 *      first try times out, the second answers
 *   5. gethostbyaddr: 8.8.8.8, 1.1.1.1, the router, the PC
 * The PC's address: -DPC_IP; logged with net_log (UDP 6666).
 *
 *     src/test/hw/run_hw.sh src/test/hw/net899_hw.c
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_DHCP_PROBE;

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static char ip_txt[16];
static unsigned int fails;

static const char *ip_s(in_addr_t a) {
    struct in_addr x;
    x.s_addr = a;
    return strcpy(ip_txt, inet_ntoa(x));
}

static void verdict(const char *what, int ok) {
    if (!ok) fails++;
    net_log("%s %s", ok ? "PASS" : "FAIL", what);
}

static const char *const names[5] = {"example.com", "mega65.org", "github.com", "wikipedia.org", "debian.org"};

static unsigned long lookup(const char *name, struct hostent **h) {
    unsigned long t = clock_us();
    *h = gethostbyname(name);
    return clock_us() - t;
}

static void ptr(const char *what, in_addr_t a) {
    struct hostent *h = gethostbyaddr(&a, 4, AF_INET);
    net_log(" %s %s: %s (ERRNO %d)", what, ip_s(a), h ? h->h_name : "-", h ? 0 : errno);
    verdict("GETHOSTBYADDR", h != 0);
}

int main(void) {
    const net_info_t *ni;
    struct hostent *h;
    unsigned long us, slow = 0, fast = 0;
    in_addr_t real_dns, a;
    signed int r;
    unsigned char i;
    clock_t t0;

    if (net_init()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- NET899_HW");
    t0 = clock();
    r = net_dhcp();
    ni = net_info();
    net_log("DHCP %d ERRNO %d IN %u FRAMES (THE PROBE: 1.2 S)", r, r ? errno : 0, (unsigned int)(clock() - t0));
    net_log(" IP %s", ip_s(ni->ip));
    net_log(" DNS %s", ip_s(ni->dns));
    net_log(" DNS2 %s", ip_s(ni->dns2));
    net_log(" DOMAIN %s", ni->domain ? ni->domain : "(NONE)");
    verdict("DHCP (PROBED)", r == 0 && ni->ip);
    if (r) goto end;

    verdict("ARP PROBE: THE PC'S ADDRESS IS TAKEN", net_arp_probe(inet_addr(PC_IP)) == 1);
    verdict("ARP PROBE: THE ROUTER'S IS TAKEN", net_arp_probe(ni->gateway) == 1);
    a = (ni->ip & ni->mask) | (htonl(251) & ~ni->mask);
    r = net_arp_probe(a);
    net_log(" %s: %d", ip_s(a), r);
    verdict("ARP PROBE: .251 FREE", r == 0);

    for (i = 0; i < 4; ++i) {
        us = lookup(names[i], &h);
        slow += us;
        net_log(" %s: %s %lu US", names[i], h ? ip_s(*(in_addr_t *)h->h_addr) : "-", us);
    }
    for (i = 0; i < 4; ++i) {
        us = lookup(names[i], &h);
        fast += us;
        if (!h) fast += 10000000UL;
    }
    net_log(" THE 4 AGAIN: %lu US IN ALL (FIRST: %lu)", fast, slow);
    verdict("4 ANSWERS KEPT (UNDER 2 MS EACH)", fast < 8000);
    us = lookup(names[4], &h);
    net_log(" %s: %s %lu US", names[4], h ? ip_s(*(in_addr_t *)h->h_addr) : "-", us);

    real_dns = ni->dns;
    net_dns_servers(inet_addr("10.255.255.1"), real_dns);
    us = lookup("example.org", &h);
    net_log("A DEAD FIRST SERVER: EXAMPLE.ORG %s IN %lu US", h ? ip_s(*(in_addr_t *)h->h_addr) : "-", us);
    verdict("THE SECOND SERVER ANSWERS", h != 0 && us > 1500000UL);
    net_dns_servers(real_dns, 0);

    ptr("GOOGLE DNS", inet_addr("8.8.8.8"));
    ptr("CLOUDFLARE", inet_addr("1.1.1.1"));
    {
        struct hostent *g = gethostbyaddr(&ni->gateway, 4, AF_INET);
        net_log(" ROUTER %s: %s (ERRNO %d: MAY HAVE NO NAME)", ip_s(ni->gateway), g ? g->h_name : "-", g ? 0 : errno);
        a = inet_addr(PC_IP);
        g = gethostbyaddr(&a, 4, AF_INET);
        net_log(" PC %s: %s (ERRNO %d: MAY HAVE NO NAME)", PC_IP, g ? g->h_name : "-", g ? 0 : errno);
    }

end:
    net_log("%u FAILED", fails);
    net_log("--END--");
    return 0;
}
