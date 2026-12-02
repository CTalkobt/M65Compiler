/* tcp_hw.c — <net.h>'s TCP on a real MEGA65, step by step, each step
 * reported to the PC (#855 follow-up, the assembly stack)
 *
 * A diagnostic: after DHCP and finding net_hw_peer.py (as net_hw.c does),
 * each TCP call's result, errno and the socket's own fields (its state,
 * MSS, windows, rings, sequence numbers: __net_sk, net_sock.s45's table) go
 * to the PC at once with net_log (UDP broadcast, port 6666: net_hw_peer.py or
 * nc -lu 6666), so a step that goes wrong is the last one reported; every
 * TCP segment of the 2000-byte step and of the listen step traced by the
 * library's frame taps (net_tap_rx / net_tap_tx).
 *
 *     cc45 -O2 -DFIX_CLOCK src/test/hw/tcp_hw.c -o tcphw.prg
 *     etherload -5 -r tcphw.prg
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <conio.h>
#include "fix_clock.h"

#define PEER_UDP 4567
#define PEER_TCP 4568

/* net_sock.s45's table: byte b of field F of socket s at F + 4 * b + s */
extern unsigned char __net_sk[244];
#define F_STATE 12
#define F_ERR 16
#define F_PORT 56
#define F_HEAD 72
#define F_USED 80
#define F_TXHEAD 88
#define F_TXUSED 96
#define F_SNDWND 104
#define F_MSS 112
#define F_UNA 196
#define F_NXT 212
#define F_RCV 228

static unsigned int w16(unsigned char f, signed int s) {
    return __net_sk[f + s] | ((unsigned int)__net_sk[f + 4 + s] << 8);
}
static unsigned long w32(unsigned char f, signed int s) {
    return __net_sk[f + s] | ((unsigned long)__net_sk[f + 4 + s] << 8) |
           ((unsigned long)__net_sk[f + 8 + s] << 16) | ((unsigned long)__net_sk[f + 12 + s] << 24);
}

/* every TCP segment in and out while tracing: direction, flags, SEQ, ACK,
 * data length, window */
#define NTR 40
static unsigned char tr_on, tr_n, tr_dir[NTR], tr_fl[NTR];
static unsigned long tr_seq[NTR], tr_ack[NTR];
static unsigned int tr_len[NTR], tr_win[NTR];
static void trace(unsigned char dir, const unsigned char *f) {
    const unsigned char *ip = f + 14, *t;
    unsigned int tl, hl;
    if (!tr_on || tr_n >= NTR || f[12] != 8 || f[13] != 0 || ip[9] != 6) return;
    tl = ((unsigned int)ip[2] << 8) | ip[3];
    t = ip + ((ip[0] & 15) << 2);
    hl = (unsigned int)(t[12] >> 4) << 2;
    tr_dir[tr_n] = dir;
    tr_fl[tr_n] = t[13];
    tr_seq[tr_n] = ((unsigned long)t[4] << 24) | ((unsigned long)t[5] << 16) | ((unsigned int)t[6] << 8) | t[7];
    tr_ack[tr_n] = ((unsigned long)t[8] << 24) | ((unsigned long)t[9] << 16) | ((unsigned int)t[10] << 8) | t[11];
    tr_len[tr_n] = tl - ((ip[0] & 15) << 2) - hl;
    tr_win[tr_n] = ((unsigned int)t[14] << 8) | t[15];
    tr_n++;
}

/* the library's frame taps, the program's own: the trace */
__fastcall__ void net_tap_rx(const unsigned char *frame, unsigned int len) {
    (void)len;
    trace(1, frame);
}
__fastcall__ void net_tap_tx(const unsigned char *frame, unsigned int len) {
    (void)len;
    trace(0, frame);
}

static signed int rs = -1;              /* the report socket */
static struct sockaddr_in bcast, peer;
static unsigned char buf[1024];

static void report(const char *what, signed int r, signed int s) {
    signed int e = errno;
    if (s >= 0 && s < 4)
        net_log("%s: %d ERRNO %d | S%d ST %u ERR %u MSS %u WND %u USED %u/%u TX %u/%u UNA %lX NXT %lX RCV %lX",
                what, r, e, s, __net_sk[F_STATE + s], __net_sk[F_ERR + s], w16(F_MSS, s), w16(F_SNDWND, s),
                w16(F_HEAD, s), w16(F_USED, s), w16(F_TXHEAD, s), w16(F_TXUSED, s), w32(F_UNA, s), w32(F_NXT, s),
                w32(F_RCV, s));
    else
        net_log("%s: %d ERRNO %d", what, r, e);
    printf("%s %d\n", what, r);
    errno = e;
}

int main(void) {
    signed int s, n;
    unsigned int k, got;
    struct sockaddr_in from;
    socklen_t fl;
    unsigned char ok;
    putchar(14);                        /* (80 x 25: in 80 x 50 the KERNAL's screen is in
                                           bank 4, where the far heap puts the rings) */
    printf("\nTCP STEP BY STEP (ASM STACK), REPORTED TO THE PC\n");
    if (net_init() || net_dhcp()) {
        printf("NO NETWORK\n");
        goto end;
    }
    memset(&bcast, 0, sizeof bcast);
    bcast.sin_family = AF_INET;
    bcast.sin_port = htons(PEER_UDP);
    bcast.sin_addr.s_addr = INADDR_BROADCAST;
    rs = socket(AF_INET, SOCK_DGRAM, 0);
    report("REPORT SOCKET", rs, -1);
    /* the peer */
    buf[0] = 0xD5;
    buf[1] = 0x01;
    sendto(rs, buf, 2, 0, (struct sockaddr *)&bcast, sizeof bcast);
    fl = sizeof from;
    n = recvfrom(rs, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
    if (n < 2 || buf[0] != 0xD5 || buf[1] != 0x02) {
        report("NO PEER", n, -1);
        goto end;
    }
    peer = from;
    peer.sin_port = htons(PEER_TCP);

    s = socket(AF_INET, SOCK_STREAM, 0);
    report("SOCKET", s, s);
    if (s < 0) goto end;
    n = connect(s, (struct sockaddr *)&peer, sizeof peer);
    report("CONNECT", n, s);
    if (n < 0) goto end;
    n = send(s, "0123456789", 10, 0);
    report("SEND 10", n, s);
    memset(buf, 0, 16);
    n = recv(s, buf, sizeof buf, 0);
    report("RECV", n, s);
    ok = n == 10 && !memcmp(buf, "0123456789", 10);
    report(ok ? "ECHO OK" : "ECHO WRONG", n, s);
    /* bigger: 600 bytes (over one 536-byte segment), then 2000 (over the ring) */
    for (k = 0; k < 600; k++) buf[k] = (unsigned char)(k * 7 + 3);
    n = send(s, buf, 600, 0);
    report("SEND 600", n, s);
    got = 0;
    ok = 1;
    while (got < 600) {
        n = recv(s, buf, sizeof buf, 0);
        report("RECV PART", n, s);
        if (n <= 0) break;
        for (k = 0; k < (unsigned int)n; k++)
            if (buf[k] != (unsigned char)((got + k) * 7 + 3)) ok = 0;
        got += (unsigned int)n;
    }
    report(ok && got == 600 ? "600 OK" : "600 WRONG", (signed int)got, s);
    tr_on = 1;
    n = send(s, (const void *)0x2100, 2000, 0);
    tr_on = 0;
    report("SEND 2000", n, s);
    {
        unsigned char i;
        static char line[100];
        for (i = 0; i < tr_n; i++) {
            sprintf(line, "%s FL %02X SEQ %08lX ACK %08lX LEN %u WIN %u", tr_dir[i] ? "IN " : "OUT",
                    tr_fl[i], tr_seq[i], tr_ack[i], tr_len[i], tr_win[i]);
            report(line, i, -1);
        }
    }
    got = 0;
    ok = 1;
    while (got < 2000) {
        n = recv(s, buf, sizeof buf, 0);
        if (n <= 0) {
            report("RECV PART", n, s);
            break;
        }
        for (k = 0; k < (unsigned int)n; k++)
            if (buf[k] != ((const unsigned char *)0x2100)[got + k]) ok = 0;
        got += (unsigned int)n;
    }
    report(ok && got == 2000 ? "2000 OK" : "2000 WRONG", (signed int)got, s);
    n = closesocket(s);
    report("CLOSE", n, s);
    report("AFTER CLOSE", 0, s);        /* (no wait: listen while it is closing, as net_hw does) */
    {                                   /* listen: the helper connects to port 4569 */
        signed int l, c, i2;
        struct sockaddr_in a2, from2;
        socklen_t fl2;
        l = socket(AF_INET, SOCK_STREAM, 0);
        report("LISTEN SOCKET", l, l);
        memset(&a2, 0, sizeof a2);
        a2.sin_family = AF_INET;
        a2.sin_port = htons(4569);
        n = bind(l, (struct sockaddr *)&a2, sizeof a2);
        report("BIND", n, l);
        n = listen(l, 1);
        report("LISTEN", n, l);
        for (i2 = 0; i2 < 4; i2++) report("SLOT", i2, i2);
        tr_n = 0;
        tr_on = 1;
        buf[0] = 0xD5;
        buf[1] = 0x03;
        buf[2] = 4569 >> 8;
        buf[3] = 4569 & 255;
        sendto(rs, buf, 4, 0, (struct sockaddr *)&from, sizeof from);
        fl2 = sizeof from2;
        c = accept(l, (struct sockaddr *)&from2, &fl2);
        tr_on = 0;
        report("ACCEPT", c, c >= 0 ? c : l);
        {
            unsigned char i;
            static char line[100];
            for (i = 0; i < tr_n; i++) {
                sprintf(line, "%s FL %02X SEQ %08lX ACK %08lX LEN %u WIN %u", tr_dir[i] ? "IN " : "OUT",
                        tr_fl[i], tr_seq[i], tr_ack[i], tr_len[i], tr_win[i]);
                report(line, i, -1);
            }
        }
        for (i2 = 0; i2 < 4; i2++) report("SLOT", i2, i2);
        if (c >= 0) {
            got = 0;
            while (got < 100) {
                n = recv(c, buf + got, 100 - got, 0);
                if (n <= 0) break;
                got += (unsigned int)n;
            }
            report("LISTEN RECV", (signed int)got, c);
            if (got == 100) report("LISTEN SEND", send(c, buf, 100, 0), c);
            closesocket(c);
        }
        closesocket(l);
    }
end:
    report("--END--", 0, -1);
    printf("A KEY ENDS\n");
    while (!kbhit()) net_poll();
    cgetc();
    return 0;
}
