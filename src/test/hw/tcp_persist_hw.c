/* tcp_persist_hw.c — TCP's zero-window probing (#885) against a real stack:
 * net_hw_peer.py's port 4570 takes the connection with a 1 KB receive
 * buffer and reads nothing for 5 s, so its window goes to 0; then it reads
 * all and checks it. 8000 bytes of (k * 7 + 1) & 255 are sent; the frame
 * tap counts our window probes (an ACK one below what the peer last ACKed,
 * no data) and the peer's answers to them. The PC's address: the first
 * argument, else -DPC_IP; logged with net_log (UDP 6666).
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/tcp_persist_hw.c -o tp.prg
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define ZW_PORT 4570
#define TOTAL 8000

static unsigned char buf[200];
static unsigned int probes, zero_acks;
static unsigned long peer_ack;          /* the last ACK number the peer sent */

static unsigned long g32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

/* frames from the peer's port: its last ACK, and the ones with window 0 */
void net_tap_rx(const unsigned char *f, unsigned int len) {
    if (len < 54 || f[23] != 6 || f[34] != (ZW_PORT >> 8) || f[35] != (ZW_PORT & 255)) return;
    peer_ack = g32(f + 42);
    if (!f[48] && !f[49]) zero_acks++;
}

/* ours to it: a probe is an ACK, no data, its sequence one below the peer's last ACK */
void net_tap_tx(const unsigned char *f, unsigned int len) {
    unsigned int tl;
    if (len < 54 || f[23] != 6 || f[36] != (ZW_PORT >> 8) || f[37] != (ZW_PORT & 255)) return;
    tl = ((unsigned int)f[16] << 8 | f[17]) - 20 - ((f[46] >> 4) << 2);
    if (!tl && f[47] == 0x10 && g32(f + 38) == peer_ack - 1) probes++;
}

int main(int argc, char **argv) {
    struct sockaddr_in a;
    signed int s, n;
    unsigned int sent = 0, k, i;
    clock_t t0;
    if (net_init() || net_dhcp()) return 1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(ZW_PORT);
    a.sin_addr.s_addr = inet_addr(argc > 1 ? argv[1] : PC_IP);
    net_log_to(a.sin_addr.s_addr, 6666);
    net_log("--- TCP_PERSIST_HW");
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) {
        net_log("CONNECT FAILED, ERRNO %d", errno);
        net_log("--END--");
        return 1;
    }
    net_timeout(1000);                  /* (20 s: the peer reads after 5 s) */
    t0 = clock();
    for (k = 0; k < TOTAL; k += sizeof buf) {
        for (i = 0; i < sizeof buf; i++) buf[i] = (unsigned char)((k + i) * 7 + 1);
        n = send(s, buf, sizeof buf, 0);
        if (n != (signed int)sizeof buf) {
            net_log("SEND %d AT %u, ERRNO %d", n, k, errno);
            break;
        }
        sent += n;
    }
    closesocket(s);
    t0 = clock();
    while (clock() - t0 < 300) net_poll();
    net_log("SENT %u BYTES; PROBES %u, PEER'S ZERO-WINDOW ACKS %u", sent, probes, zero_acks);
    net_log("--END--");
    return 0;
}
