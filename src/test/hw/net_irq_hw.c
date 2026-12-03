/* net_irq_hw.c — <net.h>'s net_irq on a real MEGA65 (#882), the results to
 * the PC (net_log, UDP 6666)
 *
 * net_hw_peer.py on the PC (its address the first argument, else -DPC_IP)
 * sends bursts of numbered UDP datagrams (D5 05: count, size, port) while
 * this program is busy for 2 s, calling nothing of the network's; then it
 * polls until nothing more comes. A frame tap counts the burst's
 * datagrams: each number once, its bytes as sent.
 *   1. without net_irq: what the controller held (a few)
 *   2. with it: 5 bursts of 100 x 100 bytes (all; the ring wraps)
 *   2B. 3 more polling all the while: what the network itself delivers
 *   3. a burst of 40 x 1000 bytes, more than the 16 KB ring holds: the
 *      rest counted lost (net_stats()->rx_lost), none wrong
 *
 *     cc45 -O2 src/test/hw/net_irq_hw.c -o netirq.prg
 *     python3 src/test/hw/net_hw_peer.py &
 *     etherload -5 -r netirq.prg     (RUN "NETIRQ" : REM 192.168.1.96)
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define PEER_UDP 4567
#define BURST_PORT 4600

static unsigned char seen[128];         /* a bit each burst number */
static unsigned int got, dup, bad;
static unsigned char buf[64];

/* every frame net_poll takes: the burst's (UDP to BURST_PORT, D5 06 hi lo, then (n + k) & 255) */
void net_tap_rx(const unsigned char *f, unsigned int len) {
    unsigned int n, k, size;
    if (len < 46 || f[12] != 8 || f[13] != 0 || f[23] != 17) return;
    if (f[36] != (BURST_PORT >> 8) || f[37] != (BURST_PORT & 255)) return;
    if (f[42] != 0xD5 || f[43] != 6) return;
    n = f[44] * 256 + f[45];
    size = f[38] * 256 + f[39] - 8;
    for (k = 4; k < size && 42 + k < len; k++)
        if (f[42 + k] != (unsigned char)(n + k)) {
            bad++;
            return;
        }
    if (n >= 1024) {
        bad++;
        return;
    }
    if (seen[n >> 3] & (1 << (n & 7))) {
        dup++;
        return;
    }
    seen[n >> 3] |= 1 << (n & 7);
    got++;
}

static clock_t now(void) { return clock(); }

static unsigned int miss_first, miss_last, miss_n;

/* which of 0..count-1 did not come: the first, the last, how many */
static void missing(unsigned int count) {
    unsigned int n;
    miss_first = miss_last = 0xFFFF;
    miss_n = 0;
    for (n = 0; n < count; n++)
        if (!(seen[n >> 3] & (1 << (n & 7)))) {
            if (miss_first == 0xFFFF) miss_first = n;
            miss_last = n;
            miss_n++;
        }
}

/* a burst asked for, 2 s of nothing (busy) or of net_poll, then polled
 * until 1 s passes without a frame */
static void burst(signed int s, struct sockaddr_in *pc, unsigned int count, unsigned int size, unsigned char busy) {
    clock_t t;
    unsigned int last;
    memset(seen, 0, sizeof seen);
    got = dup = bad = 0;
    buf[0] = 0xD5;
    buf[1] = 5;
    buf[2] = count >> 8;
    buf[3] = count & 255;
    buf[4] = size >> 8;
    buf[5] = size & 255;
    buf[6] = BURST_PORT >> 8;
    buf[7] = BURST_PORT & 255;
    sendto(s, buf, 8, 0, (struct sockaddr *)pc, sizeof *pc);
    t = now();
    while (now() - t < 2 * CLOCKS_PER_SEC) {
        if (!busy) net_poll();
    }
    last = 0xFFFF;
    t = now();
    while (now() - t < CLOCKS_PER_SEC) {
        net_poll();
        if (got != last) {
            last = got;
            t = now();
        }
    }
}

static signed int hello(signed int s, struct sockaddr_in *pc) {
    struct sockaddr_in from;
    socklen_t fl;
    signed int n;
    unsigned char tries;
    net_timeout(100);
    for (tries = 0; tries < 5; tries++) {
        buf[0] = 0xD5;
        buf[1] = 1;
        sendto(s, buf, 2, 0, (struct sockaddr *)pc, sizeof *pc);
        fl = sizeof from;
        n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n >= 2 && buf[0] == 0xD5 && buf[1] == 2) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    struct sockaddr_in pc, me;
    signed int s, b;
    unsigned char round;
    unsigned long lost0;
    printf("\nNET_IRQ TEST, RESULTS TO THE PC (UDP 6666)\n");
    if (net_init() || net_dhcp()) {
        printf("NO NETWORK\n");
        return 1;
    }
    memset(&pc, 0, sizeof pc);
    pc.sin_family = AF_INET;
    pc.sin_port = htons(PEER_UDP);
    pc.sin_addr.s_addr = inet_addr(argc > 1 ? argv[1] : PC_IP);
    net_log_to(pc.sin_addr.s_addr, 6666);
    net_log("--- NET_IRQ_HW");
    s = socket(AF_INET, SOCK_DGRAM, 0);
    b = socket(AF_INET, SOCK_DGRAM, 0);   /* (the burst's port bound: no answers to it) */
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(BURST_PORT);
    bind(b, (struct sockaddr *)&me, sizeof me);
    if (!hello(s, &pc)) {
        net_log("NO PEER");
        net_log("--END--");
        return 1;
    }
    burst(s, &pc, 100, 100, 1);
    net_log("1. NO NET_IRQ: %u OF 100, %u DUPLICATES, %u WRONG", got, dup, bad);
    if (net_irq(1)) {
        net_log("NET_IRQ FAILED");
        net_log("--END--");
        return 1;
    }
    for (round = 1; round <= 5; round++) {
        hello(s, &pc);
        burst(s, &pc, 100, 100, 1);
        missing(100);
        net_log("2. NET_IRQ ROUND %u: %u OF 100, %u DUPLICATES, %u WRONG, LOST %lu; MISSING %u-%u (%u)", round, got,
                dup, bad, net_stats()->rx_lost, miss_first, miss_last, miss_n);
    }
    for (round = 1; round <= 3; round++) {
        hello(s, &pc);
        burst(s, &pc, 100, 100, 0);
        missing(100);
        net_log("2B. NET_IRQ AND POLLING THROUGHOUT %u: %u OF 100; MISSING %u-%u (%u)", round, got, miss_first,
                miss_last, miss_n);
    }
    lost0 = net_stats()->rx_lost;
    hello(s, &pc);
    burst(s, &pc, 40, 1000, 1);
    net_log("3. 40 X 1000: %u RECEIVED, %u DUPLICATES, %u WRONG, LOST %lu (%u IN ALL)", got, dup, bad,
            net_stats()->rx_lost - lost0, got + (unsigned int)(net_stats()->rx_lost - lost0));
    net_irq(0);
    hello(s, &pc);
    burst(s, &pc, 100, 100, 1);
    net_log("4. NET_IRQ OFF AGAIN: %u OF 100", got);
    net_log("--END--");
    printf("DONE\n");
    return 0;
}
