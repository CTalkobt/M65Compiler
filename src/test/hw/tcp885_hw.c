/* tcp885_hw.c — TCP's keep-alive, simultaneous open and out-of-order data
 * (#885) against a real stack: net_hw_peer.py on the PC. The PC's address:
 * the first argument, else -DPC_IP; logged with net_log (UDP 6666).
 *   1. Keep-alive: a connection to the helper's echo (4568), SO_KEEPALIVE
 *      with its times shortened to 6 s idle and 2 s between probes, then 20 s
 *      idle: the frame taps count our probes (an ACK, no data, one below the
 *      peer's last ACK) and the peer's answers; the echo works after.
 *   2. Simultaneous open: bound to port 4600, a D5 07 asks the helper to
 *      connect to it from 4572 at once; we do not poll for 300 ms (its SYN
 *      waits in the controller), then connect to 4572: the SYNs cross. The
 *      tap logs a SYN without an ACK from 4572; then an echo.
 *   3. Out of order: listening on 4601, a D5 08 asks the helper to connect
 *      to it and send 32000 bytes (the PC connects out: no firewall port), checked; the tap
 *      counts segments that came ahead of the next byte expected. To have
 *      Linux's segments reordered, on the PC (its interface to the MEGA65):
 *          sudo tc qdisc add dev eth0 root netem delay 10ms reorder 25% 50%
 *      and after:  sudo tc qdisc del dev eth0 root
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/tcp885_hw.c -o t885.prg
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_TCP_FULL;                           /* (out of order, simultaneous open) */

/* keep-alive's times shortened for the test (net_ka.s45's are 60 and 10) */
__asm__(".global ___net_ka_idle, ___net_ka_intvl\n___net_ka_idle = 6\n___net_ka_intvl = 2");

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define ECHO_PORT 4568
#define OOO_PORT 4601                   /* (ours: the helper connects to it) */
#define SIM_PORT 4572
#define MY_PORT 4600
#define TOTAL 32000U

static unsigned char buf[256];
static unsigned int tap_port;           /* the peer's port watched */
static unsigned long peer_ack, next_seq;
static unsigned int probes, answers, ahead, bare_syns;
static unsigned char idle_now, next_known;

static unsigned long g32(const unsigned char *p) {
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

/* frames from the peer's port: its last ACK; while idle, its answers; a SYN
   without an ACK; data ahead of the next byte expected */
void net_tap_rx(const unsigned char *f, unsigned int len) {
    unsigned int tl;
    unsigned long seq;
    if (len < 54 || f[23] != 6) return;
    if (tap_port ? f[34] != (tap_port >> 8) || f[35] != (tap_port & 255)        /* from the peer's port, */
                 : f[36] != (OOO_PORT >> 8) || f[37] != (OOO_PORT & 255)) return;   /* or to our 4601 */
    peer_ack = g32(f + 42);
    if ((f[47] & 0x12) == 0x02) bare_syns++;
    if (idle_now) answers++;
    tl = ((unsigned int)f[16] << 8 | f[17]) - 20 - ((f[46] >> 4) << 2);
    if (!tl) return;
    seq = g32(f + 38);
    if (!next_known) {
        next_seq = seq;
        next_known = 1;
    }
    if ((long)(seq - next_seq) > 0) ahead++;
    else if ((long)(seq + tl - next_seq) > 0) next_seq = seq + tl;
}

/* ours to it: a probe is an ACK, no data, its sequence one below the peer's last ACK */
void net_tap_tx(const unsigned char *f, unsigned int len) {
    unsigned int tl;
    if (len < 54 || f[23] != 6 || f[36] != (tap_port >> 8) || f[37] != (tap_port & 255)) return;
    tl = ((unsigned int)f[16] << 8 | f[17]) - 20 - ((f[46] >> 4) << 2);
    if (!tl && f[47] == 0x10 && g32(f + 38) == peer_ack - 1) probes++;
}

static void idle(unsigned int secs) {
    clock_t t0 = clock();
    while (clock() - t0 < (clock_t)secs * CLOCKS_PER_SEC) net_poll();
}

static signed int echo_ok(signed int s, const char *text) {
    unsigned int n = strlen(text);
    return send(s, text, n, 0) == (signed int)n && recv(s, buf, sizeof buf, 0) == (signed int)n && !memcmp(buf, text, n);
}

int main(int argc, char **argv) {
    struct sockaddr_in a;
    signed int s, u, l, n, on = 1;
    unsigned int got, bad;
    unsigned long k;
    in_addr_t pc;
    clock_t t0;
    if (net_init() || net_dhcp()) return 1;
    pc = inet_addr(argc > 1 ? argv[1] : PC_IP);
    net_log_to(pc, 6666);
    net_log("--- TCP885_HW");
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = pc;

    /* 1. keep-alive */
    tap_port = ECHO_PORT;
    a.sin_port = htons(ECHO_PORT);
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) {
        net_log("1 CONNECT FAILED, ERRNO %d", errno);
    } else {
        n = setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on);
        probes = answers = 0;
        idle_now = 1;
        idle(20);
        idle_now = 0;
        net_log("1 KEEPALIVE: SETSOCKOPT %d, PROBES %u, ANSWERS %u, ECHO %s", n, probes, answers,
                echo_ok(s, "ka") ? "OK" : "FAILED");
        closesocket(s);
    }

    /* 2. simultaneous open */
    tap_port = SIM_PORT;
    bare_syns = 0;
    u = socket(AF_INET, SOCK_DGRAM, 0);
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(MY_PORT);
    if (u < 0 || s < 0 || bind(s, (struct sockaddr *)&a, sizeof a)) {
        net_log("2 SOCKETS FAILED, ERRNO %d", errno);
    } else {
        a.sin_addr.s_addr = pc;
        a.sin_port = htons(4567);
        buf[0] = 0xD5;
        buf[1] = 0x07;
        buf[2] = MY_PORT >> 8;
        buf[3] = MY_PORT & 255;
        sendto(u, buf, 4, 0, (struct sockaddr *)&a, sizeof a);
        t0 = clock();
        while (clock() - t0 < CLOCKS_PER_SEC * 3 / 10) {}   /* (not polling: its SYN waits) */
        a.sin_port = htons(SIM_PORT);
        n = connect(s, (struct sockaddr *)&a, sizeof a);
        net_log("2 SIMULTANEOUS: CONNECT %d (ERRNO %d), BARE SYNS FROM PC %u, ECHO %s", n, n ? errno : 0, bare_syns,
                !n && echo_ok(s, "sim") ? "OK" : "FAILED");
    }
    closesocket(s);

    /* 3. out of order */
    tap_port = 0;                       /* (the helper's port is any: the tap takes ours) */
    ahead = 0;
    next_known = 0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(OOO_PORT);
    l = socket(AF_INET, SOCK_STREAM, 0);
    if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1)) {
        net_log("3 LISTEN FAILED, ERRNO %d", errno);
        s = -1;
    } else {
        a.sin_addr.s_addr = pc;
        a.sin_port = htons(4567);
        buf[0] = 0xD5;
        buf[1] = 0x08;
        buf[2] = OOO_PORT >> 8;
        buf[3] = OOO_PORT & 255;
        sendto(u, buf, 4, 0, (struct sockaddr *)&a, sizeof a);
        s = accept(l, 0, 0);
        if (s < 0) net_log("3 ACCEPT FAILED, ERRNO %d", errno);
    }
    closesocket(u);
    if (s >= 0) {
        got = bad = 0;
        k = 0;
        t0 = clock();
        while ((n = recv(s, buf, sizeof buf, 0)) > 0) {
            signed int i;
            for (i = 0; i < n; i++, k++)
                if (buf[i] != (unsigned char)(k * 13 + 7)) bad++;
            got += n;
        }
        net_log("3 OUT OF ORDER: %u BYTES (OF %u), %u WRONG, END %d ERRNO %d, SEGMENTS AHEAD %u, %lu FRAMES", got, TOTAL,
                bad, n, n ? errno : 0, ahead, (unsigned long)(clock() - t0));
        closesocket(s);
    }
    closesocket(l);
    idle(1);
    net_log("--END--");
    return 0;
}
