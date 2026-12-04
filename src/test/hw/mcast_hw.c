/* mcast_hw.c — multicast and IGMPv2 (#887) against a real network:
 * net_hw_peer.py on the PC.
 *   1. net_join(239.255.0.1), bound to 4602: a D5 09 asks the helper to send
 *      a datagram to the group; it must come (the switch / access point
 *      passes it, IGMP snooping or not).
 *   2. net_leave: the helper sends again; it must not come.
 *   3. mDNS (RFC 6762): joined to 224.0.0.251, bound to 5353, the program
 *      answers A queries for mega65.local with its address for 10 s; a
 *      D5 0A asks the helper to run `getent hosts mega65.local` (avahi on
 *      the PC: a multicast query from 5353, answered to the group) and log
 *      what it got. A query from another port (legacy unicast) is answered
 *      to its sender, its ID and question copied.
 * The PC's address: -DPC_IP; logged with net_log (UDP 6666).
 *
 *     src/test/hw/run_hw.sh src/test/hw/mcast_hw.c
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define GROUP_PORT 4602
#define MDNS_PORT 5353

static unsigned char buf[300];
static unsigned char out[300];
static struct sockaddr_in pc;
static signed int u;

/* "mega65.local" as DNS labels, ASCII */
static const unsigned char name[] = {6, 0x6D, 0x65, 0x67, 0x61, 0x36, 0x35, 5, 0x6C, 0x6F, 0x63, 0x61, 0x6C, 0};

static void ask(unsigned char what) {
    buf[0] = 0xD5;
    buf[1] = what;
    pc.sin_port = htons(4567);
    sendto(u, buf, 2, 0, (struct sockaddr *)&pc, sizeof pc);
}

static signed int wait_datagram(signed int s, unsigned int frames) {
    clock_t t0 = clock();
    signed int n;
    while (clock() - t0 < frames) {
        n = recv(s, buf, sizeof buf, 0);
        if (n > 0) return n;
        net_poll();
    }
    return -1;
}

static unsigned char lower(unsigned char c) { return c >= 0x41 && c <= 0x5A ? c + 0x20 : c; }

/* an A (or ANY) query for mega65.local, at the question after the header: its end, else 0 */
static unsigned int our_question(unsigned int n) {
    unsigned int k;
    if (n < 12 + sizeof name + 4 || (buf[2] & 0x80) || !(buf[4] | buf[5])) return 0;
    for (k = 0; k < sizeof name; k++)
        if (lower(buf[12 + k]) != name[k]) return 0;
    k = 12 + sizeof name;
    if (buf[k] || (buf[k + 1] != 1 && buf[k + 1] != 255) || (buf[k + 3] != 1) || (buf[k + 2] & 0x7F)) return 0;
    return k + 4;
}

int main(void) {
    struct sockaddr_in a, from;
    socklen_t fl;
    signed int g, m, n, j;
    unsigned int answered = 0, legacy = 0, k, qend;
    clock_t t0;
    const net_info_t *info;
    if (net_init() || net_dhcp()) return 1;
    info = net_info();
    memset(&pc, 0, sizeof pc);
    pc.sin_family = AF_INET;
    pc.sin_addr.s_addr = inet_addr(PC_IP);
    net_log_to(pc.sin_addr.s_addr, 6666);
    net_log("--- MCAST_HW");
    u = socket(AF_INET, SOCK_DGRAM, 0);
    g = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(GROUP_PORT);
    if (u < 0 || g < 0 || bind(g, (struct sockaddr *)&a, sizeof a)) {
        net_log("SOCKETS FAILED, ERRNO %d", errno);
        net_log("--END--");
        return 1;
    }
    net_nonblock(g, 1);

    /* 1. */
    j = net_join(inet_addr("239.255.0.1"));
    ask(0x09);
    n = wait_datagram(g, 100);
    net_log("1 JOIN %d: %d BYTES FROM THE GROUP (11 WANTED)", j, n);

    /* 2. */
    j = net_leave(inet_addr("239.255.0.1"));
    ask(0x09);
    n = wait_datagram(g, 100);
    net_log("2 LEAVE %d: %d (-1 WANTED: NOT TAKEN)", j, n);
    closesocket(g);

    /* 3. */
    m = socket(AF_INET, SOCK_DGRAM, 0);
    a.sin_port = htons(MDNS_PORT);
    if (m < 0 || bind(m, (struct sockaddr *)&a, sizeof a) || net_join(inet_addr("224.0.0.251"))) {
        net_log("3 MDNS SETUP FAILED, ERRNO %d", errno);
    } else {
        net_nonblock(m, 1);
        ask(0x0A);
        t0 = clock();
        while (clock() - t0 < 10 * CLOCKS_PER_SEC) {
            fl = sizeof from;
            n = recvfrom(m, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) {
                net_poll();
                continue;
            }
            qend = our_question((unsigned int)n);
            if (!qend) continue;
            /* the answer: legacy unicast (from a port not 5353) to its
               sender with its ID and question; else to the group */
            memset(out, 0, 12);
            k = 12;
            if (from.sin_port != htons(MDNS_PORT)) {
                out[0] = buf[0];
                out[1] = buf[1];
                out[5] = 1;
                memcpy(out + 12, buf + 12, qend - 12);
                k = qend;
            }
            out[2] = 0x84;              /* a response, authoritative */
            out[7] = 1;                 /* one answer */
            memcpy(out + k, name, sizeof name);
            k += sizeof name;
            out[k++] = 0;
            out[k++] = 1;               /* A */
            out[k++] = from.sin_port != htons(MDNS_PORT) ? 0x00 : 0x80;   /* (cache flush) */
            out[k++] = 1;               /* IN */
            out[k++] = 0;
            out[k++] = 0;
            out[k++] = 0;
            out[k++] = 120;             /* TTL */
            out[k++] = 0;
            out[k++] = 4;
            memcpy(out + k, &info->ip, 4);
            k += 4;
            if (from.sin_port != htons(MDNS_PORT)) {
                legacy++;
            } else {
                from.sin_addr.s_addr = inet_addr("224.0.0.251");
            }
            sendto(m, out, k, 0, (struct sockaddr *)&from, sizeof from);
            answered++;
        }
        net_log("3 MDNS: %u QUERIES FOR MEGA65.LOCAL ANSWERED (%u LEGACY UNICAST)", answered, legacy);
        net_leave(inet_addr("224.0.0.251"));
    }
    closesocket(m);
    closesocket(u);
    t0 = clock();
    while (clock() - t0 < 100) net_poll();
    net_log("--END--");
    return 0;
}
