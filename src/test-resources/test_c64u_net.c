// SPDX-License-Identifier: GPL-3.0-or-later
// test_c64u_net.c - <net.h>'s sockets on a C64 Ultimate (#1241): the
// Command Interface's network target (mmemu: uci on; uci network on, its
// sockets the host's).
//
// Without a server: the interface found, its address read, a refused
// connection (127.0.0.1 port 1), a socket closed twice, the byte order,
// what the target cannot do. -DPORT=n: a TCP echo server on the host's
// 127.0.0.1 port n (test_c64u_net.sh starts one): a line sent and read back,
// then the peer's close seen as 0.
#include <net.h>
#include <errno.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

int main(void) {
    struct sockaddr_in a;
    const net_info_t *n;
    signed int s, r;
    char got[16];
    OUT[0] = net_init() == 0;
    n = net_info();
    OUT[1] = n != 0 && n->ip != 0 && n->mask != 0;
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(1);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    OUT[2] = s >= 0 && connect(s, (struct sockaddr *)&a, sizeof a) == -1 && errno == ECONNREFUSED;
    OUT[3] = closesocket(s) == 0 && closesocket(s) == -1 && errno == EBADF;
    OUT[4] = htons(0x1234) == 0x3412 && ntohl(0x12345678UL) == 0x78563412UL;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    OUT[5] = listen(s, 1) == -1 && errno == EOPNOTSUPP && send(s, "x", 1, 0) == -1 && errno == ENOTCONN &&
             socket(AF_INET6, SOCK_STREAM, 0) == -1 && errno == EAFNOSUPPORT;
    closesocket(s);
#ifdef PORT
    s = socket(AF_INET, SOCK_STREAM, 0);
    a.sin_port = htons(PORT);
    r = -1;
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && send(s, a"hello, ultimate", 15, 0) == 15) {
        unsigned int k = 0;
        while (k < 15 && (r = recv(s, got + k, 15 - k, 0)) > 0) k += (unsigned int)r;
        r = k;
    }
    // the server closes after echoing: recv then returns 0
    OUT[6] = r == 15 && !memcmp(got, a"hello, ultimate", 15) && recv(s, got, 1, 0) == 0;
    closesocket(s);
#else
    OUT[6] = 1;
#endif
    OUT[7] = 0xAA;
    return 0;
}
