/* test_net_frag_xemu.c — <net.h>'s IPv4 fragment reassembly (#888) on a
 * simulated network (the controller is this program's, as in
 * test_net_xemu.c): 192.168.1.9 (02:00:00:00:00:09) sends us fragments.
 * Built with NET_REASSEMBLY(4096) and NET_SOCKETS(2, 4096).
 *   [0] net_init (the buffer from the far heap), the program below $C0C0
 *   [1] a UDP datagram of 1000 bytes in 3 fragments, in order: recvfrom
 *       gets it whole, from the peer's port; it fits the frame buffer
 *   [2] 1200 bytes, the fragments out of order, one twice, two overlapping
 *   [3] 3000 bytes (longer than a frame) in 6 fragments: through the far
 *       buffer to the socket's ring, whole
 *   [4] a wrong UDP checksum: dropped, the long and the short way
 *   [5] a ping of 1200 bytes in 3 fragments: answered in one frame
 *   [6] another datagram's fragments while one is under way: dropped; after
 *       5 s the one under way is given up and the other taken
 *   [7] a fragment with MF whose length is not a multiple of 8: dropped
 *       (the datagram completed by the right one); a fragment past 4096:
 *       the datagram dropped (its last fragment then starts another, which
 *       never completes); after 5 s another datagram taken
 * Each check writes 1 at $C0C0 + i (0 when wrong); $AA after the last.
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_REASSEMBLY(4096);
NET_SOCKETS(2, 4096);

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))
extern unsigned char _bss_end[];

static const unsigned char my_mac[6] = {0x02, 0x47, 0x53, 0x65, 0x65, 0x01};
static const unsigned char gw_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
static const unsigned char peer_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x09};
static const unsigned char gw_ip[4] = {192, 168, 1, 1};
static const unsigned char peer_ip[4] = {192, 168, 1, 9};
static const unsigned char me_ip[4] = {192, 168, 1, 50};

#define QN 8
#define FMAX 640
static unsigned char q[QN][FMAX];
static unsigned int qlen[QN];
static unsigned char qhead, qcount;
static unsigned char reply[1300];       /* the last echo reply sent */
static unsigned int reply_n;

static unsigned int g16(const unsigned char *p) { return ((unsigned int)p[0] << 8) | p[1]; }
static void p16(unsigned char *p, unsigned int v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

static unsigned long sum16(const unsigned char *p, unsigned int n, unsigned long s) {
    while (n > 1) { s += g16(p); p += 2; n -= 2; }
    if (n) s += (unsigned int)p[0] << 8;
    return s;
}
static unsigned int fold(unsigned long s) {
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (unsigned int)~s;
}

static unsigned char *qnew(void) {
    unsigned char i = (unsigned char)((qhead + qcount) % QN);
    if (qcount == QN) return 0;
    qcount++;
    memset(q[i], 0, FMAX);
    qlen[i] = 0;
    return q[i];
}
static void qset(unsigned char *f, unsigned int len) {
    qlen[(unsigned int)(f - q[0]) / FMAX] = len;
}

static unsigned char dg[3100];          /* a datagram's IP payload */
static unsigned char rb[3100];

/* dg: a UDP datagram of n data bytes from the peer's port 4000 to our 5000
 * (the checksum spoilt when bad) */
static void mk_udp(unsigned int n, unsigned char seed, unsigned char bad) {
    unsigned int i;
    unsigned long s;
    for (i = 0; i < n; ++i) dg[8 + i] = (unsigned char)(i * 7 + seed);
    p16(dg, 4000);
    p16(dg + 2, 5000);
    p16(dg + 4, 8 + n);
    dg[6] = dg[7] = 0;
    s = sum16(peer_ip, 4, 0);
    s = sum16(me_ip, 4, s);
    s += 17 + 8 + n;
    p16(dg + 6, fold(sum16(dg, 8 + n, s)) ^ (bad ? 0x0101 : 0));
}

/* dg: an ICMP echo request of n data bytes */
static void mk_ping(unsigned int n) {
    unsigned int i;
    for (i = 0; i < n; ++i) dg[8 + i] = (unsigned char)(i * 3 + 1);
    dg[0] = 8; dg[1] = 0; dg[2] = dg[3] = 0;
    p16(dg + 4, 0x1234); p16(dg + 6, 1);
    p16(dg + 2, fold(sum16(dg, 8 + n, 0)));
}

/* the fragment of dg at off, len bytes (MF when mf) of datagram id */
static void frag(unsigned int id, unsigned char proto, unsigned int off, unsigned int len, unsigned char mf) {
    unsigned char *f = qnew(), *ip;
    if (!f) return;
    memcpy(f, my_mac, 6);
    memcpy(f + 6, peer_mac, 6);
    p16(f + 12, 0x0800);
    ip = f + 14;
    ip[0] = 0x45;
    p16(ip + 2, 20 + len);
    p16(ip + 4, id);
    p16(ip + 6, (mf ? 0x2000 : 0) | (off >> 3));
    ip[8] = 64;
    ip[9] = proto;
    memcpy(ip + 12, peer_ip, 4);
    memcpy(ip + 16, me_ip, 4);
    p16(ip + 10, fold(sum16(ip, 20, 0)));
    memcpy(ip + 20, dg + off, len);
    qset(f, 34 + len);
}

/* dg (total bytes) in fragments of at most each (a multiple of 8), in order */
static void frags(unsigned int id, unsigned char proto, unsigned int total, unsigned int each) {
    unsigned int off;
    for (off = 0; off < total; off += each)
        frag(id, proto, off, total - off > each ? each : total - off, total - off > each);
}

/* ---- the controller ---- */

unsigned char __net_drv_init(unsigned char *mac) {
    memcpy(mac, my_mac, 6);
    return 0;
}

unsigned int __net_drv_recv(unsigned char *buf) {
    unsigned int n;
    if (!qcount) return 0;
    n = qlen[qhead];
    memcpy(buf, q[qhead], n);
    qhead = (unsigned char)((qhead + 1) % QN);
    qcount--;
    return n;
}

unsigned char __net_drv_send(const unsigned char *buf, unsigned int len) {
    const unsigned char *a = buf + 14;
    if (g16(buf + 12) == 0x0806) {
        unsigned char *f;
        if (g16(a + 6) != 1 || (memcmp(a + 24, peer_ip, 4) && memcmp(a + 24, gw_ip, 4))) return 1;
        f = qnew();
        if (!f) return 1;
        memcpy(f, buf + 6, 6);
        memcpy(f + 6, a[27] == 9 ? peer_mac : gw_mac, 6);
        p16(f + 12, 0x0806);
        p16(f + 14, 1); p16(f + 16, 0x0800); f[18] = 6; f[19] = 4; p16(f + 20, 2);
        memcpy(f + 22, a[27] == 9 ? peer_mac : gw_mac, 6); memcpy(f + 28, a + 24, 4);
        memcpy(f + 32, buf + 6, 6); memcpy(f + 38, a + 14, 4);
        qset(f, 42);
        return 1;
    }
    if (g16(buf + 12) == 0x0800 && a[9] == 1 && a[20] == 0 && len <= sizeof reply) {
        memcpy(reply, buf, len);
        reply_n = len;
    }
    return 1;
}

/* the peer's ARP request for us (we learn its MAC) */
static void learn(void) {
    unsigned char *f = qnew();
    if (!f) return;
    memset(f, 0xFF, 6);
    memcpy(f + 6, peer_mac, 6);
    p16(f + 12, 0x0806);
    p16(f + 14, 1); p16(f + 16, 0x0800); f[18] = 6; f[19] = 4; p16(f + 20, 1);
    memcpy(f + 22, peer_mac, 6); memcpy(f + 28, peer_ip, 4);
    memcpy(f + 38, me_ip, 4);
    qset(f, 42);
}

static void drain(void) {
    unsigned char i;
    for (i = 0; i < 12; ++i) net_poll();
}

static signed int s;

/* a datagram of n bytes waiting, as mk_udp(n, seed) made it */
static int got(unsigned int n, unsigned char seed) {
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    signed int r;
    unsigned int i;
    drain();
    memset(rb, 0, sizeof rb);
    r = recvfrom(s, rb, sizeof rb, 0, (struct sockaddr *)&from, &fl);
    if (r != (signed int)n || from.sin_port != htons(4000) || memcmp(&from.sin_addr, peer_ip, 4)) return 0;
    for (i = 0; i < n; ++i)
        if (rb[i] != (unsigned char)(i * 7 + seed)) return 0;
    return 1;
}

/* nothing waiting */
static int none(void) {
    drain();
    return recv(s, rb, sizeof rb, 0) == -1 && errno == EAGAIN;
}

int main(void) {
    struct sockaddr_in me;
    unsigned char ok;
    unsigned int i;
    clock_t t;

    net_timeout(100);
    ok = (unsigned int)_bss_end <= 0xC0C0u;
    ok = ok && net_init() == 0;
    net_config(*(const in_addr_t *)me_ip, inet_addr("255.255.255.0"), *(const in_addr_t *)gw_ip, 0);
    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(5000);
    ok = ok && s >= 0 && bind(s, (struct sockaddr *)&me, sizeof me) == 0 && net_nonblock(s, 1) == 0;
    RESULT(0) = ok;

    mk_udp(1000, 1, 0);
    frags(1, 17, 1008, 400);
    ok = got(1000, 1) && none();
    RESULT(1) = ok;

    mk_udp(1200, 2, 0);
    frag(2, 17, 800, 408, 0);
    frag(2, 17, 0, 600, 1);
    frag(2, 17, 0, 600, 1);
    frag(2, 17, 400, 600, 1);
    ok = got(1200, 2) && none();
    RESULT(2) = ok;

    mk_udp(3000, 3, 0);
    frags(3, 17, 3008, 600);
    ok = got(3000, 3) && none();
    RESULT(3) = ok;

    mk_udp(3000, 4, 1);
    frags(4, 17, 3008, 600);
    ok = none();
    mk_udp(1000, 5, 1);
    frags(5, 17, 1008, 400);
    ok = ok && none();
    RESULT(4) = ok;

    learn();                            /* the peer in our ARP cache: the reply goes at once */
    mk_ping(1200);
    frags(6, 1, 1208, 480);
    reply_n = 0;
    drain();
    ok = reply_n == 14 + 20 + 1208 && reply[34] == 0 && g16(reply + 16) == 20 + 1208 && !(reply[20] & 0x3F) &&
         !memcmp(reply + 42, dg + 8, 1200);
    RESULT(5) = ok;

    mk_udp(1000, 7, 0);
    frag(7, 17, 0, 400, 1);
    drain();
    mk_udp(1000, 8, 0);
    frags(8, 17, 1008, 400);
    ok = none();
    t = clock();
    while (clock() - t < 6 * CLOCKS_PER_SEC) net_poll();
    frags(8, 17, 1008, 400);
    ok = ok && got(1000, 8) && none();
    RESULT(6) = ok;

    mk_udp(1000, 9, 0);
    frag(9, 17, 0, 400, 1);
    frag(9, 17, 400, 404, 1);
    frag(9, 17, 800, 208, 0);
    ok = none();
    frag(9, 17, 400, 400, 1);
    ok = ok && got(1000, 9);
    mk_udp(1000, 10, 0);
    frag(10, 17, 0, 400, 1);
    frag(10, 17, 400, 400, 1);
    frag(10, 17, 4096, 8, 0);
    frag(10, 17, 800, 208, 0);
    ok = ok && none();
    t = clock();
    while (clock() - t < 6 * CLOCKS_PER_SEC) net_poll();
    mk_udp(1000, 11, 0);
    frags(11, 17, 1008, 400);
    ok = ok && got(1000, 11);
    RESULT(7) = ok;

    (void)i;
    RESULT(8) = 0xAA;
    return 0;
}
