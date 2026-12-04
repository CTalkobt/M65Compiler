/* test_tcp_ka_xemu.c — <net.h>'s TCP keep-alive (setsockopt SO_KEEPALIVE,
 * #885) on the simulated network of tcp_sim.h (the router's echo server on
 * port 7 counts the probes and answers them, not while ka_silent); the
 * times shortened to 3 s idle and 1 s between probes (net_ka.s45's 60 and
 * 10 replaced) so that the test runs in a few seconds (under load too)
 *   [0] setsockopt: SO_KEEPALIVE on and off; ENOPROTOOPT for another level
 *       or option, EINVAL for an optlen under sizeof(int), EBADF
 *   [1] a connection without keep-alive, idle 5 s: no probe
 *   [2] with it: no probe before 3 s idle, one by 4 s, answered: the
 *       connection still works
 *   [3] the probes unanswered: 5 more, 1 s apart, then the connection
 *       dropped (recv: ETIMEDOUT)
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 AA
 */
#include "tcp_sim.h"
#include <time.h>

__asm__(".global ___net_ka_idle, ___net_ka_intvl\n___net_ka_idle = 3\n___net_ka_intvl = 1");

static void idle(unsigned int secs) {
    clock_t t0 = clock();
    while (clock() - t0 < (clock_t)secs * CLOCKS_PER_SEC) net_poll();
}

int main(void) {
    unsigned char i, ok, buf[16];
    signed int s, n, on = 1, off = 0;
    for (i = 0; i < 5; i++) RESULT(i) = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);

    /* [0] */
    s = socket(AF_INET, SOCK_STREAM, 0);
    ok = s >= 0 && setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on) == 0 &&
         setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &off, sizeof off) == 0;
    ok = ok && setsockopt(s, 6, SO_KEEPALIVE, &on, sizeof on) < 0 && errno == ENOPROTOOPT;
    ok = ok && setsockopt(s, SOL_SOCKET, 2, &on, sizeof on) < 0 && errno == ENOPROTOOPT;
    ok = ok && setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, 1) < 0 && errno == EINVAL;
    ok = ok && setsockopt(NET_MAX_SOCKETS, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on) < 0 && errno == EBADF;
    closesocket(s);
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    s = open_to(7);
    idle(5);
    ok = s >= 0 && pr.ka_probes == 0;
    closesocket(s);
    drain();
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    s = open_to(7);
    ok = s >= 0 && setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof on) == 0;
    idle(2);
    ok = ok && pr.ka_probes == 0;
    idle(2);
    ok = ok && pr.ka_probes == 1;
    ok = ok && send(s, "ka", 2, 0) == 2 && recv(s, buf, sizeof buf, 0) == 2 && !memcmp(buf, "ka", 2);
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    {
        clock_t t0;
        unsigned int secs;
        pr.ka_silent = 1;
        pr.ka_probes = 0;
        net_nonblock(s, 1);
        t0 = clock();
        while ((n = recv(s, buf, sizeof buf, 0)) < 0 && errno == EAGAIN && clock() - t0 < 20 * CLOCKS_PER_SEC)
            net_poll();
        secs = (unsigned int)((clock() - t0) / CLOCKS_PER_SEC);
        /* 3 s idle, then 5 probes 1 s apart, dropped 1 s after the last */
        ok = n < 0 && errno == ETIMEDOUT && pr.ka_probes == 5 && secs >= 7 && secs <= 9;
        closesocket(s);
        pr.ka_silent = 0;
    }
    RESULT(3) = ok ? 4 : 0;

    RESULT(4) = 0xAA;
    return 0;
}
