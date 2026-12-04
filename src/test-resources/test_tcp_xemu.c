/* test_tcp_xemu.c — <net.h>'s TCP (#855) as a client, on the simulated
 * network of tcp_sim.h (the router's echo server, sink and closed port)
 *   [0] connect: SYN (our MSS 1460), SYN-ACK, ACK; established
 *   [1] send / recv through the echo server
 *   [2] a segment lost: sent again after the retransmission timeout
 *   [3] 2000 bytes to the sink (more than the send ring: blocking), in order
 *   [4] recv in parts
 *   [5] closesocket: our FIN after the data, the peer's FIN ACKed, the slot back
 *   [6] connect to a closed port: ECONNREFUSED
 *   [7] a non-blocking connect: EINPROGRESS, then established
 *   [8] no answer to the SYN: ETIMEDOUT (net_timeout)
 *   [9] an ICMP host unreachable for the SYN (#881): EHOSTUNREACH at once
 *       (one SYN sent, well before the retransmission), the slot usable again
 *  [10] every other slot taken (UDP): socket() takes back a closed
 *       connection's slot in TIME_WAIT at once, not one only shut down
 *       (shutdown) until it is closed
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 *  [11] the peer's window 0 and its update lost (port 3): probed (#885), the
 *       window open in the answer to the second probe, all 1500 bytes in order
 *  [12] data out of order (port 5, #885): segments 3, 2, 1, each sent once,
 *       all 120 bytes in order and ACKed
 *  [13] the same with a segment apart from the range kept (2, 4, 1; then 3
 *       and 4 again): all 160 bytes in order and ACKed
 *  [14] a simultaneous open (port 6, #885): our SYN answered with a SYN, our
 *       SYN-ACK with a SYN-ACK: established, the echo works
 *  [15] the same, our SYN-ACK answered with an ACK (port 8)
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F 10 AA
 */
#include "tcp_sim.h"
#include <time.h>

NET_TCP_FULL;                           /* ([12]-[15]: out of order, simultaneous open) */

int main(void) {
    unsigned char i, ok, buf[64];
    signed int s, n;
    struct sockaddr_in a;
    for (i = 0; i < 17; i++) RESULT(i) = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);

    /* [0] */
    s = open_to(7);
    ok = s >= 0 && syn_mss_ok && tcp_ok(last) && (T(last)[13] & F_ACK) && !(T(last)[13] & F_SYN) &&
         g32(T(last) + 8) == 1001;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    ok = send(s, "hello", 5, 0) == 5;
    memset(buf, 0, sizeof buf);
    n = recv(s, buf, sizeof buf, 0);
    ok = ok && n == 5 && !memcmp(buf, "hello", 5) && tcp_ok(last);
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    pr.drop_next = 1;
    retrans_seen = 0;
    ok = send(s, "again", 5, 0) == 5;
    n = recv(s, buf, sizeof buf, 0);    /* (waits for the retransmission) */
    ok = ok && n == 5 && !memcmp(buf, "again", 5) && pr.drops == 1 && retrans_seen >= 1;
    RESULT(2) = ok ? 3 : 0;

    /* [4] (before [3]: this connection) */
    ok = send(s, "abcdef", 6, 0) == 6;
    drain();
    n = recv(s, buf, 3, 0);
    ok = ok && n == 3 && !memcmp(buf, "abc", 3);
    n = recv(s, buf, 3, 0);
    ok = ok && n == 3 && !memcmp(buf, "def", 3);

    /* [5] */
    ok = ok && closesocket(s) == 0;
    drain();
    ok = ok && pr.closed && (T(last)[13] & F_ACK) && recv(s, buf, 1, 0) < 0 && errno == EBADF;
    RESULT(5) = ok ? 6 : 0;
    RESULT(4) = ok ? 5 : 0;

    /* [3] */
    s = open_to(1);
    n = send(s, BIGSRC, BIG, 0);
    drain();
    ok = s >= 0 && n == BIG && sinklen == BIG && !sink_bad;
    closesocket(s);
    drain();
    RESULT(3) = ok ? 4 : 0;

    /* [6] */
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(9);
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    ok = connect(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == ECONNREFUSED;
    closesocket(s);
    RESULT(6) = ok ? 7 : 0;

    /* [7] */
    s = socket(AF_INET, SOCK_STREAM, 0);
    net_nonblock(s, 1);
    a.sin_port = htons(7);
    memcpy(&a.sin_addr.s_addr, gw_ip, 4);
    ok = connect(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == EINPROGRESS;
    drain();
    ok = ok && send(s, "nb", 2, 0) == 2;
    drain();
    ok = ok && recv(s, buf, sizeof buf, 0) == 2 && !memcmp(buf, "nb", 2);
    closesocket(s);
    drain();
    RESULT(7) = ok ? 8 : 0;

    /* [8] */
    quiet = 1;
    net_timeout(60);
    s = socket(AF_INET, SOCK_STREAM, 0);
    ok = connect(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == ETIMEDOUT;
    closesocket(s);
    quiet = 0;
    net_timeout(250);
    RESULT(8) = ok ? 9 : 0;

    /* [9] */
    {
        clock_t t0;
        memcpy(&a.sin_addr.s_addr, gone_ip, 4);
        a.sin_port = htons(80);
        s = socket(AF_INET, SOCK_STREAM, 0);
        sent = 0;
        t0 = clock();
        ok = s >= 0 && connect(s, (struct sockaddr *)&a, sizeof a) < 0 && errno == EHOSTUNREACH &&
             clock() - t0 < 25 && sent == 1;
        ok = ok && closesocket(s) == 0;
        s = open_to(7);                 /* (the slot taken again: established) */
        ok = ok && s >= 0;
        closesocket(s);
    }
    RESULT(9) = ok ? 10 : 0;

    /* [10] */
    {
        signed int u[NET_MAX_SOCKETS];
        clock_t t0 = clock();
        while (clock() - t0 < 3 * CLOCKS_PER_SEC) net_poll();  /* (the connections before: closed, in TIME_WAIT) */
        ok = 1;
        for (i = 0; i < NET_MAX_SOCKETS - 1; i++) {
            u[i] = socket(AF_INET, SOCK_DGRAM, 0);
            ok = ok && u[i] >= 0;
        }
        s = open_to(7);
        ok = ok && s >= 0 && send(s, "tw", 2, 0) == 2 && recv(s, buf, sizeof buf, 0) == 2;
        ok = ok && closesocket(s) == 0;
        drain();
        ok = ok && pr.closed;           /* (ours in TIME_WAIT now) */
        t0 = clock();
        s = open_to(7);                 /* its slot taken back */
        ok = ok && s >= 0 && clock() - t0 < CLOCKS_PER_SEC;
        ok = ok && send(s, "ok", 2, 0) == 2 && recv(s, buf, sizeof buf, 0) == 2 && !memcmp(buf, "ok", 2);
        ok = ok && shutdown(s, SHUT_WR) == 0;
        drain();
        ok = ok && pr.closed;           /* (TIME_WAIT, but not closed) */
        n = socket(AF_INET, SOCK_DGRAM, 0);
        ok = ok && n < 0 && errno == EMFILE;
        ok = ok && closesocket(s) == 0;
        n = socket(AF_INET, SOCK_DGRAM, 0);
        ok = ok && n >= 0;
        closesocket(n);
        for (i = 0; i < NET_MAX_SOCKETS - 1; i++) closesocket(u[i]);
    }
    RESULT(10) = ok ? 11 : 0;

    /* [11] */
    {
        clock_t t0 = clock();
        while (clock() - t0 < 180) net_poll();      /* (the sockets closed above: closed, in TIME_WAIT) */
        s = open_to(3);
        n = send(s, BIGSRC, 1500, 0);
        t0 = clock();
        while (sinklen < 1500 && clock() - t0 < 600) net_poll();
        ok = s >= 0 && n == 1500 && sinklen == 1500 && !sink_bad && pr.zw_probes >= 2;
        closesocket(s);
        drain();
    }
    RESULT(11) = ok ? 12 : 0;

    /* [12], [13] */
    for (i = 0; i < 2; i++) {
        unsigned char got[160];
        unsigned int want = i ? 160 : 120, have = 0;
        clock_t t0;
        s = open_to(5);
        ok = s >= 0 && send(s, i ? "b" : "a", 1, 0) == 1;
        t0 = clock();
        while (ok && have < want && clock() - t0 < 300) {
            n = recv(s, got + have, want - have, 0);
            if (n <= 0) break;
            have += n;
        }
        drain();
        ok = ok && have == want && !memcmp(got, BIGSRC, want) && pr.their_ack == pr.ooo_base + want;
        closesocket(s);
        drain();
        RESULT(12 + i) = ok ? 13 + i : 0;
    }

    /* [14], [15] */
    for (i = 0; i < 2; i++) {
        s = open_to(i ? 8 : 6);
        ok = s >= 0 && send(s, "sim", 3, 0) == 3 && recv(s, buf, sizeof buf, 0) == 3 && !memcmp(buf, "sim", 3);
        closesocket(s);
        drain();
        RESULT(14 + i) = ok ? 15 + i : 0;
    }

    RESULT(16) = 0xAA;
    return 0;
}
