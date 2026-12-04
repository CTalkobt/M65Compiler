/* test_net_select_xemu.c — <net.h>'s net_select (#886) on the simulated
 * network of tcp_sim.h (the router's TCP echo server on port 7, port 9
 * refused; UDP datagrams and a client's TCP segments put in by the test)
 *   [0] one look (timeout 0): a UDP socket with nothing waiting is writable
 *       only; an fd that is not a socket NET_INVALID; -1 passed over
 *   [1] nothing ready: 0 after the timeout's 25 frames
 *   [2] a datagram comes while it waits: NET_READ, recvfrom has it
 *   [3] a TCP connection: writable, not readable; the echo of what is sent
 *       makes it readable
 *   [4] a listening socket: not readable after a SYN (SYN_RCVD), readable
 *       once the handshake is done; accept takes it
 *   [5] NET_KEYBOARD: readable while a key waits, with the sockets
 *   [6] a non-blocking connect refused (RST): NET_ERROR
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 AA
 */
#include "tcp_sim.h"
#include <time.h>

#define UDP_PORT 5000
#define REG(a) (*(volatile unsigned char *)(a))

/* a UDP datagram from the router's port 53 to ours */
static void put_udp(unsigned int dport, const unsigned char *data, unsigned int n) {
    unsigned char i, *f, *ip, *u;
    if (qcount == QN) return;
    i = (unsigned char)((qhead + qcount) % QN);
    f = q[i];
    qcount++;
    memset(f, 0, FMAX);
    memcpy(f, my_mac, 6);
    memcpy(f + 6, gw_mac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 28 + n);
    ip[8] = 64;
    ip[9] = 17;
    memcpy(ip + 12, gw_ip, 4);
    memcpy(ip + 16, me_ip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    u = ip + 20;
    p16(u, 53);
    p16(u + 2, dport);
    p16(u + 4, 8 + n);                  /* (checksum 0: none) */
    memcpy(u + 8, data, n);
    qlen[i] = 14 + 28 + n;
}

int main(void) {
    unsigned char i, ok, buf[16];
    signed int u, s, l, c, n;
    unsigned long iss;
    net_pollfd_t p[4];
    struct sockaddr_in a;
    clock_t t0, dt;
    for (i = 0; i < 8; i++) RESULT(i) = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);

    /* [0] */
    u = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(UDP_PORT);
    ok = u >= 0 && bind(u, (struct sockaddr *)&a, sizeof a) == 0;
    p[0].fd = u;
    p[0].events = NET_READ;
    p[1].fd = NET_MAX_SOCKETS;          /* (not a socket) */
    p[1].events = NET_READ;
    p[2].fd = -1;
    p[2].events = NET_READ;
    p[3].fd = u;
    p[3].events = NET_READ | NET_WRITE;
    n = net_select(p, 4, 0);
    ok = ok && n == 2 && p[0].revents == 0 && p[1].revents == NET_INVALID && p[2].revents == 0 &&
         p[3].revents == NET_WRITE;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    t0 = clock();
    n = net_select(p, 1, 25);
    dt = clock() - t0;
    ok = n == 0 && p[0].revents == 0 && dt >= 25 && dt < 35;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    put_udp(UDP_PORT, (const unsigned char *)"dgram", 5);
    n = net_select(p, 1, 50);
    ok = n == 1 && p[0].revents == NET_READ && recvfrom(u, buf, sizeof buf, 0, 0, 0) == 5 && !memcmp(buf, "dgram", 5);
    n = net_select(p, 1, 0);
    ok = ok && n == 0;
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    s = open_to(7);
    p[0].fd = s;
    p[0].events = NET_READ | NET_WRITE;
    n = net_select(p, 1, 0);
    ok = s >= 0 && n == 1 && p[0].revents == NET_WRITE;
    ok = ok && send(s, "hi", 2, 0) == 2;
    p[0].events = NET_READ;
    n = net_select(p, 1, 100);
    ok = ok && n == 1 && p[0].revents == NET_READ && recv(s, buf, sizeof buf, 0) == 2 && !memcmp(buf, "hi", 2);
    closesocket(s);
    drain();
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    l = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_port = htons(2323);
    ok = l >= 0 && bind(l, (struct sockaddr *)&a, sizeof a) == 0 && listen(l, 2) == 0;
    p[0].fd = l;
    p[0].events = NET_READ;
    put_tcp(cl_mac, cl_ip, 4000, 2323, 5000, 0, F_SYN, 8192, 0, 0, 1);
    n = net_select(p, 1, 10);
    ok = ok && n == 0 && T(last)[13] == (F_SYN | F_ACK);
    iss = g32(T(last) + 4);
    put_tcp(cl_mac, cl_ip, 4000, 2323, 5001, iss + 1, F_ACK, 8192, 0, 0, 0);
    n = net_select(p, 1, 50);
    ok = ok && n == 1 && p[0].revents == NET_READ;
    c = accept(l, 0, 0);
    ok = ok && c >= 0 && net_select(p, 1, 0) == 0;
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    p[0].fd = NET_KEYBOARD;
    p[0].events = NET_READ;
    p[1].fd = u;
    p[1].events = NET_READ;
    ok = net_select(p, 2, 0) == 0;
    REG(0x00D0) = 1;                    /* (a key in the KERNAL's buffer) */
    n = net_select(p, 2, 10);
    REG(0x00D0) = 0;
    ok = ok && n == 1 && p[0].revents == NET_READ && p[1].revents == 0;
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    s = socket(AF_INET, SOCK_STREAM, 0);
    net_nonblock(s, 1);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(9);
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    ok = s >= 0 && connect(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == EINPROGRESS;
    p[0].fd = s;
    p[0].events = NET_WRITE;
    n = net_select(p, 1, 100);
    ok = ok && n == 1 && (p[0].revents & NET_ERROR) && recv(s, buf, sizeof buf, 0) < 0 && errno == ECONNREFUSED;
    closesocket(s);
    RESULT(6) = ok ? 7 : 0;

    closesocket(c);
    closesocket(l);
    closesocket(u);
    RESULT(7) = 0xAA;
    return 0;
}
