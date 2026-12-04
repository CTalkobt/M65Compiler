/* select_hw.c — net_select (#886) against a real stack: net_hw_peer.py on
 * the PC. A UDP socket connected to its echo (4567) and a TCP connection to
 * its echo (4568) are waited on together: something is sent on each, and
 * net_select reports each as its echo comes (the frames it took logged);
 * then nothing is sent and net_select waits its 50 frames out; the
 * keyboard entry: press a key on the MEGA65 within 5 s (or not: 0). The
 * PC's address: -DPC_IP; logged with net_log (UDP 6666).
 *
 *     src/test/hw/run_hw.sh src/test/hw/select_hw.c
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static unsigned char buf[64];

int main(void) {
    struct sockaddr_in a;
    net_pollfd_t p[3];
    signed int u, s, n, k;
    unsigned char got_u = 0, got_t = 0;
    clock_t t0;
    if (net_init() || net_dhcp()) return 1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = inet_addr(PC_IP);
    net_log_to(a.sin_addr.s_addr, 6666);
    net_log("--- SELECT_HW");
    a.sin_port = htons(4567);
    u = socket(AF_INET, SOCK_DGRAM, 0);
    if (u < 0 || connect(u, (struct sockaddr *)&a, sizeof a)) {
        net_log("UDP SOCKET FAILED, ERRNO %d", errno);
        net_log("--END--");
        return 1;
    }
    a.sin_port = htons(4568);
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) {
        net_log("TCP CONNECT FAILED, ERRNO %d", errno);
        net_log("--END--");
        return 1;
    }
    p[0].fd = u;
    p[0].events = NET_READ;
    p[1].fd = s;
    p[1].events = NET_READ;

    /* 1. both echoes waited on together */
    send(u, "udp-ping", 8, 0);
    send(s, "tcp-ping", 8, 0);
    t0 = clock();
    for (k = 0; k < 4 && !(got_u && got_t); k++) {
        n = net_select(p, 2, 250);
        if (n <= 0) break;
        if ((p[0].revents & NET_READ) && recv(u, buf, sizeof buf, 0) == 8 && !memcmp(buf, "udp-ping", 8)) {
            got_u = 1;
            net_log("1 UDP ECHO AFTER %u FRAMES", (unsigned int)(clock() - t0));
        }
        if ((p[1].revents & NET_READ) && recv(s, buf, sizeof buf, 0) == 8 && !memcmp(buf, "tcp-ping", 8)) {
            got_t = 1;
            net_log("1 TCP ECHO AFTER %u FRAMES", (unsigned int)(clock() - t0));
        }
    }
    net_log("1 BOTH: %s", got_u && got_t ? "OK" : "FAILED");

    /* 2. nothing comes: the timeout */
    t0 = clock();
    n = net_select(p, 2, 50);
    net_log("2 TIMEOUT: %d READY AFTER %u FRAMES (50 WANTED)", n, (unsigned int)(clock() - t0));

    /* 3. writable */
    p[1].events = NET_WRITE;
    n = net_select(p + 1, 1, 0);
    net_log("3 TCP WRITABLE: %d, REVENTS %u", n, p[1].revents);

    /* 4. the keyboard */
    p[2].fd = NET_KEYBOARD;
    p[2].events = NET_READ;
    n = net_select(p + 2, 1, 250);
    net_log("4 KEYBOARD: %d (1: A KEY WAS PRESSED IN 5 S)", n);

    closesocket(s);
    closesocket(u);
    t0 = clock();
    while (clock() - t0 < 50) net_poll();
    net_log("--END--");
    return 0;
}
