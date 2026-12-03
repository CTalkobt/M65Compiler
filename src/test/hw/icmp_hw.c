/* icmp_hw.c — <net.h>'s ICMP errors on a real MEGA65 (#881), logged
 *
 *   - a traceroute to 8.8.8.8 (net_ping_ttl 1, 2, ... until the echo reply,
 *     12 hops at most): each hop's answer, its type and code, the round trip;
 *   - a connected UDP socket to a closed port of the router and of the PC
 *     (9): what the next recv says (ECONNREFUSED when an ICMP port
 *     unreachable came; a firewall may drop it instead: EAGAIN);
 *   - a TCP connect to 10.255.255.1 (off the network: the router may answer
 *     with host unreachable, else ETIMEDOUT) and how long it took;
 *   - every call of net_icmp_error (the program's: from, type, code, the
 *     original's protocol).
 * The lines go to the PC with net_log (UDP 6666; the program's argument or
 * -DPC_IP='"a.b.c.d"', else broadcast).
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/icmp_hw.c -o icmphw.prg
 *     etherload -5 -r icmphw.prg
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>

static char seen[6][48];
static unsigned char nseen;

/* (called from net_poll: no sending here; logged after) */
__fastcall__ void net_icmp_error(in_addr_t from, unsigned char type, unsigned char code,
                                 const unsigned char *orig, unsigned int len) {
    struct in_addr a;
    if (nseen == 6) return;
    a.s_addr = from;
    sprintf(seen[nseen++], "icmp_error from %s type %u code %u proto %u len %u", inet_ntoa(a), type, code,
            orig[9], len);
}

static void flush_seen(void) {
    unsigned char i;
    for (i = 0; i < nseen; i++) net_log("  %s", seen[i]);
    nseen = 0;
}

static const char *ip_text(in_addr_t ip) {
    struct in_addr a;
    a.s_addr = ip;
    return inet_ntoa(a);
}

static void udp_closed(const char *name, in_addr_t ip) {
    struct sockaddr_in a;
    signed int s = socket(AF_INET, SOCK_DGRAM, 0), r;
    char buf[8];
    clock_t t0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(9);
    a.sin_addr.s_addr = ip;
    connect(s, (struct sockaddr *)&a, sizeof a);
    r = send(s, "x", 1, 0);
    net_timeout(CLOCKS_PER_SEC);
    t0 = clock();
    r = recv(s, buf, sizeof buf, 0);
    net_log("UDP %s:9: send ok, recv %d errno %d after %lu frames", name, r, r < 0 ? errno : 0,
            (unsigned long)(clock() - t0));
    closesocket(s);
    flush_seen();
}

int main(int argc, char **argv) {
    const net_info_t *ni;
    const char *pc = argc > 1 ? argv[1] : 0;
    net_ping_reply_t rep;
    signed long rtt;
    unsigned char ttl;
    in_addr_t far = inet_addr("8.8.8.8");
#ifdef PC_IP
    if (!pc) pc = PC_IP;
#endif
    printf("icmp_hw\n");
    if (net_init() || net_dhcp()) {
        printf("network: errno %d\n", errno);
        return 1;
    }
    if (pc) net_log_to(inet_addr(pc), 6666);
    ni = net_info();
    net_log("---- icmp_hw: ip %s", ip_text(ni->ip));

    net_timeout(2 * CLOCKS_PER_SEC);
    for (ttl = 1; ttl <= 12; ttl++) {
        net_ping_ttl(ttl);
        rtt = net_ping(far, 32, &rep);
        if (rtt < 0)
            net_log("hop %u: * errno %d", ttl, errno);
        else
            net_log("hop %u: %s type %u code %u %lu us", ttl, ip_text(rep.from), rep.type, rep.code, (unsigned long)rtt);
        nseen = 0;                      /* (the traceroute's own: as many as hops) */
        if (rtt >= 0 && rep.type == NET_ICMP_ECHO_REPLY) break;
    }
    net_ping_ttl(0);

    udp_closed("router", ni->gateway);
    if (pc) udp_closed("pc", inet_addr(pc));

    {
        struct sockaddr_in a;
        signed int s = socket(AF_INET, SOCK_STREAM, 0), r;
        clock_t t0;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(80);
        a.sin_addr.s_addr = inet_addr("10.255.255.1");
        net_timeout(10 * CLOCKS_PER_SEC);
        t0 = clock();
        r = connect(s, (struct sockaddr *)&a, sizeof a);
        net_log("TCP 10.255.255.1:80: connect %d errno %d after %lu frames", r, r < 0 ? errno : 0,
                (unsigned long)(clock() - t0));
        closesocket(s);
        flush_seen();
    }
    net_log("--END--");
    printf("done\n");
    return 0;
}
