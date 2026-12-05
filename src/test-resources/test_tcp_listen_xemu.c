/* test_tcp_listen_xemu.c — <net.h>'s TCP (#855) as a server, on the
 * simulated network of tcp_sim.h: this program plays the client at
 * 192.168.1.9, a segment at a time, and checks each answer
 *   [0] listen; a SYN: a SYN-ACK (our MSS, its sequence + 1), after ARP
 *   [1] its ACK: accept, with its address and port
 *   [2] data both ways (recv; send: the segment, its sequence, its ACK)
 *   [3] its FIN: recv's 0; closesocket: our FIN; its ACK: the slot back;
 *       a UDP socket binds the listener's port, another TCP socket does not
 *   [4] a segment for no connection: a RST (ACK its sequence + 1)
 *   [5] a RST at the wrong sequence: a challenge ACK, the connection kept;
 *       data far outside the window: an ACK, nothing taken
 *   [6] a RST at exactly RCV.NXT: ECONNRESET
 *   [7] backlog 1: a second SYN not accepted yet answered with a RST; a
 *       non-blocking accept with no connection established: EAGAIN;
 *       closesocket on the listener: its half-open connection reset
 *   [8] every slot taken, our connection closed first and in TIME_WAIT: a
 *       new SYN takes its slot back (#885), answered and accepted
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 04 05 06 07 08 09 AA
 */
#include "tcp_sim.h"

static signed int listener(unsigned int port, signed int backlog) {
    struct sockaddr_in a;
    signed int l = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) < 0 || listen(l, backlog) < 0) return -1;
    return l;
}

int main(void) {
    unsigned char i, ok, buf[16];
    signed int l, c, s[NET_MAX_SOCKETS];
    unsigned long iss, cseq = 5000;
    struct sockaddr_in from;
    socklen_t fl;
    for (i = 0; i < 10; i++) RESULT(i) = 0;
    net_init();
    net_config(inet_addr("192.168.1.50"), inet_addr("255.255.255.0"), inet_addr("192.168.1.1"), 0);

    /* [0] */
    l = listener(2323, 2);
    sent = 0;
    put_tcp(cl_mac, cl_ip, 4000, 2323, cseq, 0, F_SYN, 8192, 0, 0, 1);
    drain();
    ok = l >= 0 && sent >= 2 && tcp_ok(last) && T(last)[13] == (F_SYN | F_ACK) && g32(T(last) + 8) == cseq + 1 &&
         (T(last)[12] >> 4) == 6 && T(last)[20] == 2 && g16(T(last) + 22) == 1460 && !memcmp(last, cl_mac, 6);
    iss = g32(T(last) + 4);
    cseq++;
    RESULT(0) = ok ? 1 : 0;

    /* [1] */
    put_tcp(cl_mac, cl_ip, 4000, 2323, cseq, iss + 1, F_ACK, 8192, 0, 0, 0);
    fl = sizeof from;
    c = accept(l, (struct sockaddr *)&from, &fl);
    ok = c >= 0 && c != l && from.sin_port == htons(4000) && !memcmp(&from.sin_addr.s_addr, cl_ip, 4) &&
         fl == sizeof from;
    RESULT(1) = ok ? 2 : 0;

    /* [2] */
    put_tcp(cl_mac, cl_ip, 4000, 2323, cseq, iss + 1, F_ACK | F_PSH, 8192, (const unsigned char *)"abc", 3, 0);
    cseq += 3;
    ok = recv(c, buf, sizeof buf, 0) == 3 && !memcmp(buf, "abc", 3) && g32(T(last) + 8) == cseq;
    ok = ok && send(c, "xyz", 3, 0) == 3 && tcp_ok(last) && g32(T(last) + 4) == iss + 1 &&
         g16(last + 16) == 20 + 20 + 3 && !memcmp(T(last) + 20, "xyz", 3);
    RESULT(2) = ok ? 3 : 0;

    /* [3] */
    put_tcp(cl_mac, cl_ip, 4000, 2323, cseq, iss + 4, F_FIN | F_ACK, 8192, 0, 0, 0);
    cseq++;
    ok = recv(c, buf, sizeof buf, 0) == 0;
    ok = ok && closesocket(c) == 0 && (T(last)[13] & F_FIN) && g32(T(last) + 8) == cseq;
    put_tcp(cl_mac, cl_ip, 4000, 2323, cseq, iss + 5, F_ACK, 8192, 0, 0, 0);
    drain();
    for (i = 0; i < NET_MAX_SOCKETS; i++) {     /* all the slots but the listener's */
        s[i] = socket(AF_INET, SOCK_DGRAM, 0);
        if (s[i] < 0) break;
    }
    ok = ok && i == NET_MAX_SOCKETS - 1 && errno == EMFILE;
    while (i) closesocket(s[--i]);
    {                                   /* TCP's ports and UDP's are apart */
        struct sockaddr_in b;
        signed int t;
        memset(&b, 0, sizeof b);
        b.sin_family = AF_INET;
        b.sin_port = htons(2323);
        t = socket(AF_INET, SOCK_DGRAM, 0);
        ok = ok && t >= 0 && bind(t, (struct sockaddr *)&b, sizeof b) == 0;
        closesocket(t);
        t = socket(AF_INET, SOCK_STREAM, 0);
        ok = ok && t >= 0 && bind(t, (struct sockaddr *)&b, sizeof b) < 0 && errno == EADDRINUSE;
        closesocket(t);
    }
    RESULT(3) = ok ? 4 : 0;

    /* [4] */
    sent = 0;
    put_tcp(cl_mac, cl_ip, 4001, 5555, 77, 0, F_SYN, 8192, 0, 0, 0);
    drain();
    ok = sent == 1 && T(last)[13] == (F_RST | F_ACK) && g32(T(last) + 8) == 78 && tcp_ok(last);
    RESULT(4) = ok ? 5 : 0;

    /* [5] */
    cseq = 9000;
    put_tcp(cl_mac, cl_ip, 4002, 2323, cseq, 0, F_SYN, 8192, 0, 0, 1);
    drain();
    iss = g32(T(last) + 4);
    cseq++;
    put_tcp(cl_mac, cl_ip, 4002, 2323, cseq, iss + 1, F_ACK, 8192, 0, 0, 0);
    c = accept(l, 0, 0);
    sent = 0;
    put_tcp(cl_mac, cl_ip, 4002, 2323, cseq + 100, iss + 1, F_RST, 8192, 0, 0, 0);
    drain();
    ok = c >= 0 && sent == 1 && T(last)[13] == F_ACK && g32(T(last) + 8) == cseq;   /* the challenge */
    sent = 0;
    put_tcp(cl_mac, cl_ip, 4002, 2323, cseq + 60000UL, iss + 1, F_ACK, 8192, (const unsigned char *)"zz", 2, 0);
    drain();
    net_nonblock(c, 1);
    ok = ok && sent == 1 && T(last)[13] == F_ACK && g32(T(last) + 8) == cseq &&
         recv(c, buf, sizeof buf, 0) < 0 && errno == EAGAIN;
    RESULT(5) = ok ? 6 : 0;

    /* [6] */
    put_tcp(cl_mac, cl_ip, 4002, 2323, cseq, iss + 1, F_RST, 8192, 0, 0, 0);
    drain();
    ok = recv(c, buf, sizeof buf, 0) < 0 && errno == ECONNRESET;
    closesocket(c);
    closesocket(l);
    RESULT(6) = ok ? 7 : 0;

    /* [7] */
    l = listener(2424, 1);
    put_tcp(cl_mac, cl_ip, 5001, 2424, 100, 0, F_SYN, 8192, 0, 0, 1);
    drain();
    ok = l >= 0 && T(last)[13] == (F_SYN | F_ACK);
    put_tcp(cl_mac, cl_ip, 5002, 2424, 200, 0, F_SYN, 8192, 0, 0, 1);
    drain();
    ok = ok && T(last)[13] == (F_RST | F_ACK) && g16(T(last) + 2) == 5002 && g32(T(last) + 8) == 201;
    net_nonblock(l, 1);
    ok = ok && accept(l, 0, 0) < 0 && errno == EAGAIN;
    ok = ok && closesocket(l) == 0 && (T(last)[13] & F_RST) && g16(T(last) + 2) == 5001;
    RESULT(7) = ok ? 8 : 0;

    /* [8] */
    {
        signed int u[NET_MAX_SOCKETS];
        unsigned char k = 0;
        l = listener(2525, 2);
        cseq = 7000;
        put_tcp(cl_mac, cl_ip, 6001, 2525, cseq, 0, F_SYN, 8192, 0, 0, 1);
        drain();
        iss = g32(T(last) + 4);
        cseq++;
        put_tcp(cl_mac, cl_ip, 6001, 2525, cseq, iss + 1, F_ACK, 8192, 0, 0, 0);
        c = accept(l, 0, 0);
        ok = l >= 0 && c >= 0;
        while (k < NET_MAX_SOCKETS && (u[k] = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) k++;   /* the other slots */
        ok = ok && closesocket(c) == 0 && (T(last)[13] & F_FIN);   /* our FIN first, */
        put_tcp(cl_mac, cl_ip, 6001, 2525, cseq, iss + 2, F_FIN | F_ACK, 8192, 0, 0, 0);   /* its FIN: TIME_WAIT */
        drain();
        ok = ok && T(last)[13] == F_ACK && g32(T(last) + 8) == cseq + 1;
        put_tcp(cl_mac, cl_ip, 6002, 2525, 8000, 0, F_SYN, 8192, 0, 0, 1);
        drain();
        ok = ok && T(last)[13] == (F_SYN | F_ACK) && g16(T(last) + 2) == 6002;   /* not a RST */
        iss = g32(T(last) + 4);
        put_tcp(cl_mac, cl_ip, 6002, 2525, 8001, iss + 1, F_ACK, 8192, 0, 0, 0);
        c = accept(l, 0, 0);
        ok = ok && c >= 0;
        closesocket(c);
        closesocket(l);
        while (k) closesocket(u[--k]);
    }
    RESULT(8) = ok ? 9 : 0;

    RESULT(9) = 0xAA;
    return 0;
}
