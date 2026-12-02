/* net_hw.c — <net.h> on a real MEGA65 and a real network (#855)
 *
 * Not an xemu test: the controller is the MEGA65's, the network the one it
 * is plugged into. Each step prints PASS or FAIL (and what it found) on the
 * screen; net_hw_peer.py on a PC on the same network answers the UDP and
 * TCP steps (it is found by a broadcast). Built and sent by etherload:
 *
 *     cc45 -O2 -DPART=1 src/test/hw/net_hw.c -o nethw1.prg   (and PART=2)
 *     python3 src/test/hw/net_hw_peer.py &      (on the PC)
 *     etherload 192.168.1.255 nethw1.prg         (the MEGA65 waiting for it)
 *     RUN                                        (on the MEGA65)
 *
 *   1 INIT      the controller reset, the PHY's link, our MAC
 *   2 DHCP      an address from the network's server (IP, mask, gateway, DNS, lease)
 *   3 DNS       example.com's address
 *   4 PEER      the PC's helper found (a broadcast to UDP 4567, its answer)
 *   5 UDP       datagrams of 1, 500 and 1000 bytes echoed by it
 *   6 TCP       a connection to it (port 4568), 3000 bytes sent and echoed
 *               back in order, closed
 *   7 LISTEN    listen on port 4569; the helper connects, sends 100 bytes,
 *               gets them back and says whether they matched
 * Then it answers pings (its address shown) until a key is pressed.
 *
 * Two programs, so that each fits bank 0 with the C stack: -DPART=1 steps
 * 1-5 (no TCP linked), -DPART=2 steps 1, 2, 4, 6 and 7 (no DNS linked).
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <conio.h>
#include <time.h>

#ifndef PART
#define PART 1
#endif
#ifndef STACK_NAME
#define STACK_NAME "C"
#endif

#define PEER_UDP 4567
#define PEER_TCP 4568
#define OUR_TCP  4569

/* the helper's messages (binary: no text to translate) */
#define M_HELLO   0x01                  /* D5 01: who is there? */
#define M_HERE    0x02                  /* D5 02: the helper */
#define M_CONNECT 0x03                  /* D5 03 port-hi port-lo: connect to me */
#define M_RESULT  0x04                  /* D5 04 ok: the listen step's result */

static unsigned char buf[1024];
#define BIG 3000                        /* TCP: sent from the program's own code */
#define BIGSRC ((const unsigned char *)0x2100)
static unsigned char passed, failed;
static struct sockaddr_in peer;

static void result(unsigned char ok) {
    if (ok) {
        printf("PASS\n");
        passed++;
    } else {
        printf("FAIL (ERRNO %d)\n", errno);
        failed++;
    }
}

static void print_ip(const void *a) {
    const unsigned char *b = (const unsigned char *)a;
    printf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static unsigned char pattern(unsigned int k) {
    return (unsigned char)(k * 7 + 3);
}

/* a UDP socket bound to any port, or -1 */
static signed int udp_socket(void) {
    return socket(AF_INET, SOCK_DGRAM, 0);
}

static unsigned char step_peer(void) {
    signed int s = udp_socket(), n;
    struct sockaddr_in to, from;
    socklen_t fl;
    unsigned char tries;
    if (s < 0) return 0;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(PEER_UDP);
    to.sin_addr.s_addr = INADDR_BROADCAST;
    net_timeout(100);
    for (tries = 0; tries < 5; tries++) {
        {                               /* (what the stack has now: diagnostics) */
            const net_info_t *ni = net_info();
            printf("\n           TRY %u IP ", tries + 1);
            print_ip(&ni->ip);
            printf(" LEASE %lu ", ni->lease);
        }
        buf[0] = 0xD5;
        buf[1] = M_HELLO;
        if (sendto(s, buf, 2, 0, (struct sockaddr *)&to, sizeof to) < 0) continue;
        fl = sizeof from;
        n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n >= 2 && buf[0] == 0xD5 && buf[1] == M_HERE) {
            peer = from;
            closesocket(s);
            net_timeout(250);
            return 1;
        }
    }
    closesocket(s);
    net_timeout(250);
    return 0;
}

#if PART == 1
static unsigned char step_udp(void) {
    static const unsigned int sizes[3] = {1, 500, 1000};
    signed int s = udp_socket(), n;
    unsigned char i;
    unsigned int k, len;
    if (s < 0) return 0;
    for (i = 0; i < 3; i++) {
        len = sizes[i];
        for (k = 0; k < len; k++) buf[k] = pattern(k + i);
        if (buf[0] == 0xD5) buf[0] = 0;  /* (not a message to the helper) */
        if (sendto(s, buf, len, 0, (struct sockaddr *)&peer, sizeof peer) != (signed int)len) break;
        memset(buf, 0xEE, len);
        n = recv(s, buf, sizeof buf, 0);
        if (n != (signed int)len) break;
        for (k = 1; k < len; k++)
            if (buf[k] != pattern(k + i)) break;
        if (k != len) break;
        printf("%u ", len);
    }
    closesocket(s);
    return i == 3;
}
#endif

#if PART == 2
static unsigned char step_tcp(void) {
    struct sockaddr_in a = peer;
    signed int s = socket(AF_INET, SOCK_STREAM, 0), n, k;
    unsigned int got = 0;
    unsigned char ok = 1;
    if (s < 0) return 0;
    a.sin_port = htons(PEER_TCP);
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) {
        closesocket(s);
        return 0;
    }
    if (send(s, BIGSRC, BIG, 0) != BIG) ok = 0;
    while (ok && got < BIG) {           /* the echo, checked as it comes */
        n = recv(s, buf, sizeof buf, 0);
        if (n <= 0) break;
        for (k = 0; k < n; k++)
            if (buf[k] != BIGSRC[got + (unsigned int)k]) ok = 0;
        got += (unsigned int)n;
    }
    printf("%u BYTES ", got);
    closesocket(s);
    return ok && got == BIG;
}

static unsigned char step_listen(void) {
    struct sockaddr_in a, from;
    socklen_t fl;
    signed int l, c, u, n;
    unsigned int got = 0;
    unsigned char ok = 0;
    l = socket(AF_INET, SOCK_STREAM, 0);
    u = udp_socket();
    if (l < 0 || u < 0) return 0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(OUR_TCP);
    if (bind(l, (struct sockaddr *)&a, sizeof a) < 0 || listen(l, 1) < 0) goto out;
    buf[0] = 0xD5;
    buf[1] = M_CONNECT;
    buf[2] = (unsigned char)(OUR_TCP >> 8);
    buf[3] = (unsigned char)OUR_TCP;
    if (sendto(u, buf, 4, 0, (struct sockaddr *)&peer, sizeof peer) < 0) goto out;
    fl = sizeof from;
    c = accept(l, (struct sockaddr *)&from, &fl);
    if (c < 0) goto out;
    printf("FROM ");
    print_ip(&from.sin_addr.s_addr);
    printf(":%u ", ntohs(from.sin_port));
    while (got < 100) {
        n = recv(c, buf + got, 100 - got, 0);
        if (n <= 0) break;
        got += (unsigned int)n;
    }
    if (got == 100) send(c, buf, 100, 0);
    closesocket(c);
    n = recv(u, buf, sizeof buf, 0);    /* the helper's verdict */
    ok = n >= 3 && buf[0] == 0xD5 && buf[1] == M_RESULT && buf[2] == 1;
out:
    closesocket(l);
    closesocket(u);
    return ok;
}
#endif

int main(void) {
    const net_info_t *ni = net_info();
#if PART == 1
    struct hostent *h;
#endif
    unsigned char i;
    putchar(14);                        /* (upper / lower case characters) */
    printf("\n<NET.H> ON THE MEGA65: %s STACK, PART %u\n\n", STACK_NAME, PART);

    printf("1 INIT     ");
    i = net_init() == 0;
    printf("MAC %02X:%02X:%02X:%02X:%02X:%02X ", ni->mac[0], ni->mac[1], ni->mac[2], ni->mac[3], ni->mac[4], ni->mac[5]);
    result(i);

    printf("2 DHCP     ");
    i = net_dhcp() == 0;
    if (i) {
        printf("IP ");
        print_ip(&ni->ip);
        printf(" GW ");
        print_ip(&ni->gateway);
        printf(" DNS ");
        print_ip(&ni->dns);
        printf("\n           MASK ");
        print_ip(&ni->mask);
        printf(" LEASE %lu S ", ni->lease);
    }
    result(i);
    if (!i) goto end;

    {                                   /* (diagnostics: the address watched for 5 s) */
        clock_t t0 = clock(), last = 0;
        unsigned long lease = ni->lease;
        unsigned long ip = ni->ip;
        printf("  WATCH    ");
        while (clock() - t0 < 250) {
            net_poll();
            if (ni->ip != ip || ni->lease != lease) {
                printf("\n           AT %lu: IP ", (unsigned long)(clock() - t0));
                print_ip(&ni->ip);
                printf(" LEASE %lu", ni->lease);
                ip = ni->ip;
                lease = ni->lease;
                if (clock() - last < 5) break;
                last = clock();
            }
        }
        printf("\n           END IP ");
        print_ip(&ni->ip);
        printf(" LEASE %lu\n", ni->lease);
    }

#if PART == 1
    printf("3 DNS      ");
    h = gethostbyname("example.com");
    if (h) {
        printf("EXAMPLE.COM ");
        print_ip(h->h_addr);
        printf(" ");
    }
    result(h != 0);
#endif

    printf("4 PEER     ");
    i = step_peer();
    if (i) {
        print_ip(&peer.sin_addr.s_addr);
        printf(" ");
    } else
        printf("(IS NET_HW_PEER.PY RUNNING?) ");
    result(i);
    if (!i) goto end;

#if PART == 1
    printf("5 UDP      ");
    result(step_udp());
#else
    printf("6 TCP      ");
    result(step_tcp());

    printf("7 LISTEN   ");
    result(step_listen());
#endif

end:
    printf("\n%u PASSED, %u FAILED\n", passed, failed);
    if (ni->ip) {
        printf("PING ");
        print_ip(&ni->ip);
        printf(" FROM THE PC NOW; A KEY ENDS\n");
    } else
        printf("A KEY ENDS\n");
    while (!kbhit()) net_poll();
    cgetc();
    return 0;
}
