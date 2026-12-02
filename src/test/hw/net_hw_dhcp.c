/* net_hw_dhcp.c — <net.h>'s driver and DHCP on a real MEGA65, logged (#855)
 *
 * A diagnostic, not a pass / fail test: the program has its own copy of
 * the library's driver (net_drv.c), with counters and a log, so the screen
 * shows what the controller does:
 *   - the PHY found (its address, register 1), how many frames the link took;
 *   - each DHCP message sent and received: its type, our transaction id or
 *     another, the server, the address offered, the lease;
 *   - frames received, dropped (bad CRC, too long, too short), sent, and
 *     sends refused (the transmitter busy);
 *   - after net_dhcp, 10 s of the address and lease watched.
 *
 *     cc45 -O2 src/test/hw/net_hw_dhcp.c -o nethwd.prg
 *     etherload -5 -r nethwd.prg
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <dma.h>
#include <time.h>
#include <conio.h>

#include <stdarg.h>

/* the log: kept in memory and sent to the PC at the end (UDP broadcasts to
 * port 4567, D5 10 and a line each: net_hw_peer.py writes them out) */
static char logbuf[10000];
static unsigned int loglen;
static unsigned char logging = 1;

static void lprintf(const char *fmt, ...) {
    static char line[160];
    va_list ap;
    unsigned int n;
    if (!logging) return;
    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    n = (unsigned int)strlen(line);
    if (loglen + n < sizeof logbuf) {
        memcpy(logbuf + loglen, line, n);
        loglen += n;
    }
}

/* the log sent, a line a datagram */
static void send_log(void) {
    struct sockaddr_in to;
    static unsigned char d[164];
    unsigned int i = 0, j, n;
    signed int s;
    clock_t t;
    logging = 0;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        printf("NO SOCKET TO SEND THE LOG\n");
        return;
    }
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(4567);
    to.sin_addr.s_addr = INADDR_BROADCAST;
    while (i < loglen) {
        for (j = i; j < loglen && logbuf[j] != '\n'; j++) { }
        n = j - i;
        if (n > 160) n = 160;
        d[0] = 0xD5;
        d[1] = 0x10;
        memcpy(d + 2, logbuf + i, n);
        sendto(s, d, n + 2, 0, (struct sockaddr *)&to, sizeof to);
        t = clock();
        while (clock() - t < 2) net_poll();    /* (the PC keeps up) */
        i = j + 1;
    }
    d[0] = 0xD5;
    d[1] = 0x10;
    memcpy(d + 2, "--END--", 7);
    sendto(s, d, 9, 0, (struct sockaddr *)&to, sizeof to);
    closesocket(s);
}

#define REG(a) (*(volatile unsigned char *)(a))
#define ETH_BUF 0xFFDE800UL
#define FRAME_MAX 1514

static unsigned int rx_frames, rx_badcrc, rx_long, rx_short, tx_frames, tx_busy;
static unsigned char phy = 32;
static unsigned int phy_reg1, link_frames;
static unsigned long my_xid;
static unsigned char have_xid;
static clock_t t0;

static unsigned int mii_read(unsigned char a, unsigned char r) {
    volatile unsigned int i;
    REG(0xD6E6) = (unsigned char)((a << 5) | r);
    for (i = 0; i < 2000; i++) { }
    return REG(0xD6E7) | ((unsigned int)REG(0xD6E8) << 8);
}

static void wait_frames(unsigned int n) {
    clock_t t = clock();
    while (clock() - t < n) { }
}

static unsigned long since(void) {
    return (unsigned long)(clock() - t0);
}

static void print_ip_screen(const unsigned char *b) {
    printf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static void print_ip(const unsigned char *b) {
    lprintf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static const char *dhcp_name(unsigned char t) {
    switch (t) {
    case 1: return "DISCOVER";
    case 2: return "OFFER";
    case 3: return "REQUEST";
    case 4: return "DECLINE";
    case 5: return "ACK";
    case 6: return "NAK";
    case 7: return "RELEASE";
    case 8: return "INFORM";
    }
    return "?";
}

/* every frame, one line: time, direction, length, what it is */
static void log_frame(const char *dir, const unsigned char *f, unsigned int len) {
    unsigned int type = ((unsigned int)f[12] << 8) | f[13];
    lprintf("%5lu %s %4u ", since(), dir, len);
    if (type == 0x0806) {
        lprintf("ARP OP %u ", f[21]);
        print_ip(f + 28);
        lprintf(" ASKS ");
        print_ip(f + 38);
    } else if (type == 0x0800) {
        const unsigned char *ip = f + 14, *u = ip + ((ip[0] & 15) << 2);
        print_ip(ip + 12);
        lprintf(">");
        print_ip(ip + 16);
        lprintf(" P%u", ip[9]);
        if (ip[9] == 17 || ip[9] == 6)
            lprintf(" %u>%u", ((unsigned int)u[0] << 8) | u[1], ((unsigned int)u[2] << 8) | u[3]);
        else if (ip[9] == 1)
            lprintf(" ICMP %u", u[0]);
    } else
        lprintf("TYPE %04X FROM %02X:%02X:%02X", type, f[6], f[7], f[8]);
    lprintf("\n");
}

/* a DHCP message (a frame to or from port 67 / 68) logged */
static void log_dhcp(const char *dir, const unsigned char *f, unsigned int len) {
    const unsigned char *ip = f + 14, *u, *d, *o, *end;
    unsigned int hl, sp, dp;
    unsigned char type = 0, server[4] = {0, 0, 0, 0};
    unsigned long lease = 0, xid;
    if (len < 14 + 20 + 8 + 240 || f[12] != 0x08 || f[13] != 0 || ip[9] != 17) return;
    hl = (unsigned int)(ip[0] & 15) << 2;
    u = ip + hl;
    sp = ((unsigned int)u[0] << 8) | u[1];
    dp = ((unsigned int)u[2] << 8) | u[3];
    if (!((sp == 67 && dp == 68) || (sp == 68 && dp == 67))) return;
    d = u + 8;
    o = d + 240;
    end = f + len;
    while (o + 2 <= end && *o != 255) {
        if (*o == 0) { o++; continue; }
        if (o + 2 + o[1] > end) break;
        if (o[0] == 53) type = o[2];
        if (o[0] == 54 && o[1] == 4) memcpy(server, o + 2, 4);
        if (o[0] == 51 && o[1] == 4)
            lease = ((unsigned long)o[2] << 24) | ((unsigned long)o[3] << 16) | ((unsigned long)o[4] << 8) | o[5];
        o += 2 + o[1];
    }
    xid = ((unsigned long)d[4] << 24) | ((unsigned long)d[5] << 16) | ((unsigned long)d[6] << 8) | d[7];
    if (!strcmp(dir, "TX") && type == 1) {
        my_xid = xid;
        have_xid = 1;
    }
    lprintf("%5lu %s %-8s %s FROM ", since(), dir, dhcp_name(type),
           have_xid && xid == my_xid ? "OURS " : "OTHER");
    print_ip(ip + 12);
    if (type == 2 || type == 5) {
        lprintf(" ADDR ");
        print_ip(d + 16);
    }
    if (server[0] | server[1] | server[2] | server[3]) {
        lprintf(" SRV ");
        print_ip(server);
    }
    if (lease) lprintf(" %lu S", lease);
    lprintf("\n");
}

/* ---- the driver: net_drv.c's, counted and logged ---- */

unsigned char __net_drv_init(unsigned char *mac) {
    unsigned char i;
    unsigned int hz = (unsigned int)CLOCKS_PER_SEC, w;
    clock_t l0;
    REG(0xD6E0) = 0x00;
    wait_frames(hz / 10 + 1);
    REG(0xD6E0) = 0x03;
    wait_frames(hz / 10 + 1);
    REG(0xD6E1) = 0x00;
    REG(0xD6E5) = (unsigned char)((REG(0xD6E5) & 0x0C) | 0x11 | 0x40);
    for (i = 0; i < 6; i++) mac[i] = REG(0xD6E9 + i);
    for (phy = 0; phy < 32; phy++)
        if (mii_read(phy, 1) != 0xFFFF && mii_read(phy, 1) != 0) break;
    l0 = clock();
    for (w = 0; w < 4 * hz; w += 5) {
        if (phy < 32 && (mii_read(phy, 1) & 0x04)) break;
        wait_frames(5);
    }
    link_frames = (unsigned int)(clock() - l0);
    phy_reg1 = phy < 32 ? mii_read(phy, 1) : 0;
    return 0;
}

unsigned int __net_drv_recv(unsigned char *buf) {
    unsigned char hdr[2];
    unsigned int len;
    if (!(REG(0xD6E1) & 0x20)) return 0;
    REG(0xD6E1) = 0x01;
    REG(0xD6E1) = 0x03;
    dma_copy_far((unsigned long)(unsigned int)hdr, ETH_BUF, 2);
    rx_frames++;
    if (hdr[1] & 0x80) {
        rx_badcrc++;
        return 0;
    }
    len = (hdr[0] | ((unsigned int)hdr[1] << 8)) & 0x7FF;
    if (len > FRAME_MAX + 4) {
        rx_long++;
        return 0;
    }
    if (len > FRAME_MAX) len = FRAME_MAX;
    if (len < 14) {
        rx_short++;
        return 0;
    }
    dma_copy_far((unsigned long)(unsigned int)buf, ETH_BUF + 2, len);
    log_frame("RX", buf, len);
    log_dhcp("RX", buf, len);
    return len;
}

unsigned char __net_drv_send(const unsigned char *buf, unsigned int len) {
    clock_t t = clock();
    if (len < 14 || len > FRAME_MAX) return 0;
    while (!(REG(0xD6E0) & 0x80))
        if (clock() - t > 10) {
            tx_busy++;
            return 0;
        }
    log_frame("TX", buf, len);
    log_dhcp("TX", buf, len);
    if (len & 1) {
        ((unsigned char *)buf)[len] = 0;
        len++;
    }
    REG(0xD6E0) = 0x03;
    dma_copy_far(ETH_BUF, (unsigned long)(unsigned int)buf, len);
    REG(0xD6E2) = (unsigned char)len;
    REG(0xD6E3) = (unsigned char)(len >> 8);
    REG(0xD6E4) = 0x01;
    tx_frames++;
    return 1;
}

static void counts(void) {
    lprintf("      FRAMES IN %u (BAD CRC %u, LONG %u, SHORT %u), OUT %u, BUSY %u\n",
           rx_frames, rx_badcrc, rx_long, rx_short, tx_frames, tx_busy);
}

int main(void) {
    const net_info_t *ni = net_info();
    signed int r;
    unsigned long lease;
    unsigned char ip[4];
    putchar(14);                        /* upper / lower case, */
    putchar(27);                        /* 80 x 50 (ESC 5) */
    putchar('5');
    printf("\n<NET.H> DRIVER AND DHCP: LOGGING (ABOUT 30 S)...\n");
    lprintf("\n<NET.H> DRIVER AND DHCP, LOGGED (TIMES IN FRAMES)\n\n");
    t0 = clock();
    net_init();
    lprintf("MAC %02X:%02X:%02X:%02X:%02X:%02X  PHY ", ni->mac[0], ni->mac[1], ni->mac[2], ni->mac[3], ni->mac[4], ni->mac[5]);
    if (phy < 32)
        lprintf("%u REG1 %04X LINK %s AFTER %u\n", phy, phy_reg1, (phy_reg1 & 4) ? "UP" : "DOWN", link_frames);
    else
        lprintf("NONE FOUND (WAITED %u)\n", link_frames);
    r = net_dhcp();
    lprintf("%5lu NET_DHCP %d: IP ", since(), r);
    print_ip((const unsigned char *)&ni->ip);
    lprintf(" LEASE %lu\n", ni->lease);
    counts();
    lprintf("WATCHING 10 S (A LINE FOR EACH FRAME, AND THE LEASE WHEN IT DOES NOT COUNT DOWN):\n");
    memcpy(ip, &ni->ip, 4);
    lease = ni->lease;
    {
        clock_t w0 = clock();
        while (clock() - w0 < 500) {
            net_poll();
            if (memcmp(ip, &ni->ip, 4) || (ni->lease != lease && ni->lease + 1 != lease)) {
                lprintf("%5lu IP ", since());
                print_ip((const unsigned char *)&ni->ip);
                lprintf(" LEASE %lu\n", ni->lease);
                memcpy(ip, &ni->ip, 4);
                lease = ni->lease;
            }
        }
    }
    lprintf("%5lu END: IP ", since());
    print_ip((const unsigned char *)&ni->ip);
    lprintf(" LEASE %lu\n", ni->lease);
    counts();
    printf("%lu: IP ", since());
    print_ip_screen((const unsigned char *)&ni->ip);
    printf(" LEASE %lu. SENDING THE LOG (%u BYTES) TO THE PC...\n", ni->lease, loglen);
    send_log();
    printf("SENT. A KEY ENDS\n");
    while (!kbhit()) net_poll();
    cgetc();
    return 0;
}
