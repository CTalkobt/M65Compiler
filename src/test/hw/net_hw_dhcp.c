/* net_hw_dhcp.c — <net.h>'s driver and DHCP on a real MEGA65, logged (#855)
 *
 * A diagnostic, not a pass / fail test: with the library's frame taps
 * (net_tap_rx / net_tap_tx), its counters (net_stats) and the PHY's link
 * (net_link) it logs:
 *   - the link;
 *   - every frame in and out (time in frames, length, what it is), DHCP's
 *     decoded: the type, our transaction id or another, the server, the
 *     address offered, the lease;
 *   - net_dhcp's result, the counters, then 10 s of the address and lease
 *     watched (the lease when it does not count down).
 * The taps only keep the lines (they may not send); they go out after with
 * net_log (UDP broadcast, port 6666: net_hw_peer.py, or nc -lu 6666).
 *
 *     cc45 -O2 src/test/hw/net_hw_dhcp.c -o nethwd.prg
 *     etherload -5 -r nethwd.prg
 */
#include <net.h>
#include <hw_io.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <conio.h>
#include "fix_clock.h"

static char logbuf[9000];
static unsigned int loglen;
static unsigned long my_xid;
static unsigned char have_xid;
static clock_t t0;

static void lprintf(const char *fmt, ...) {
    static char line[160];
    va_list ap;
    unsigned int n;
    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    n = (unsigned int)strlen(line);
    if (loglen + n < sizeof logbuf) {
        memcpy(logbuf + loglen, line, n);
        loglen += n;
    }
}

static unsigned long since(void) {
    return (unsigned long)(clock() - t0);
}

static void print_ip(const unsigned char *b) {
    lprintf("%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static const char *dhcp_name(unsigned char t) {
    static const char *const n[9] = {"?", "DISCOVER", "OFFER", "REQUEST", "DECLINE", "ACK", "NAK", "RELEASE", "INFORM"};
    return t <= 8 ? n[t] : "?";
}

/* a frame, one line; a DHCP message decoded on a second */
static void log_frame(const char *dir, const unsigned char *f, unsigned int len) {
    unsigned int type = ((unsigned int)f[12] << 8) | f[13];
    const unsigned char *ip = f + 14, *u = ip + ((ip[0] & 15) << 2);
    lprintf("%5lu %s %4u ", since(), dir, len);
    if (type == 0x0806) {
        lprintf("ARP OP %u ", f[21]);
        print_ip(f + 28);
        lprintf(" ASKS ");
        print_ip(f + 38);
        lprintf("\n");
        return;
    }
    if (type != 0x0800) {
        lprintf("TYPE %04X FROM %02X:%02X:%02X\n", type, f[6], f[7], f[8]);
        return;
    }
    print_ip(ip + 12);
    lprintf(">");
    print_ip(ip + 16);
    lprintf(" P%u", ip[9]);
    if (ip[9] == 17 || ip[9] == 6)
        lprintf(" %u>%u", ((unsigned int)u[0] << 8) | u[1], ((unsigned int)u[2] << 8) | u[3]);
    lprintf("\n");
    if (ip[9] == 17 && len >= 14 + 20 + 8 + 240) {
        unsigned int sp = ((unsigned int)u[0] << 8) | u[1], dp = ((unsigned int)u[2] << 8) | u[3];
        const unsigned char *d = u + 8, *o = d + 240, *end = f + len;
        unsigned char dt = 0, server[4] = {0, 0, 0, 0};
        unsigned long lease = 0, xid;
        if (!((sp == 67 && dp == 68) || (sp == 68 && dp == 67))) return;
        while (o + 2 <= end && *o != 255) {
            if (*o == 0) { o++; continue; }
            if (o + 2 + o[1] > end) break;
            if (o[0] == 53) dt = o[2];
            if (o[0] == 54 && o[1] == 4) memcpy(server, o + 2, 4);
            if (o[0] == 51 && o[1] == 4)
                lease = ((unsigned long)o[2] << 24) | ((unsigned long)o[3] << 16) | ((unsigned long)o[4] << 8) | o[5];
            o += 2 + o[1];
        }
        xid = ((unsigned long)d[4] << 24) | ((unsigned long)d[5] << 16) | ((unsigned long)d[6] << 8) | d[7];
        if (dir[0] == 'T' && dt == 1) {
            my_xid = xid;
            have_xid = 1;
        }
        lprintf("      DHCP %s %s", dhcp_name(dt), have_xid && xid == my_xid ? "OURS" : "OTHER");
        if (dt == 2 || dt == 5) {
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
}

/* the library's taps, the program's own */
__fastcall__ void net_tap_rx(const unsigned char *frame, unsigned int len) {
    log_frame("RX", frame, len);
}
__fastcall__ void net_tap_tx(const unsigned char *frame, unsigned int len) {
    log_frame("TX", frame, len);
}

static void counts(void) {
    const net_stats_t *st = net_stats();
    lprintf("      FRAMES IN %lu (BAD CRC %lu, LONG %lu, SHORT %lu), OUT %lu, BUSY %lu\n",
            st->rx, st->rx_crc, st->rx_long, st->rx_short, st->tx, st->tx_busy);
}

/* the log out, a line a datagram */
static void send_log(void) {
    unsigned int i = 0, j;
    unsigned int saved = loglen;
    loglen = sizeof logbuf;             /* (the taps keep no more) */
    while (i < saved) {
        for (j = i; j < saved && logbuf[j] != '\n'; j++) { }
        logbuf[j] = 0;
        net_log("%s", logbuf + i);
        i = j + 1;
    }
    net_log("--END--");
}

int main(void) {
    const net_info_t *ni = net_info();
    signed int r;
    unsigned long lease;
    unsigned char ip[4];
    putchar(14);
    printf("\n<NET.H> DRIVER AND DHCP, LOGGED: ABOUT 30 S...\n");
    t0 = clock();
    r = net_init();
    lprintf("NET_INIT %d  MAC %02X:%02X:%02X:%02X:%02X:%02X  LINK %d\n", r, ni->mac[0], ni->mac[1], ni->mac[2],
            ni->mac[3], ni->mac[4], ni->mac[5], net_link());
    {                                   /* the PHYs: registers 1-3 (status, ID) of each address */
        unsigned char a;
        for (a = 0; a < 8; a++)
            lprintf("PHY %u: %04X %04X %04X\n", a, hw_eth_mii_read(a, 1), hw_eth_mii_read(a, 2),
                    hw_eth_mii_read(a, 3));
    }
    r = net_dhcp();
    lprintf("%5lu NET_DHCP %d: IP ", since(), r);
    print_ip((const unsigned char *)&ni->ip);
    lprintf(" LEASE %lu\n", ni->lease);
    counts();
    lprintf("WATCHING 10 S:\n");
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
    {                                   /* MII reads again: steady? */
        unsigned char k;
        for (k = 0; k < 6; k++)
            lprintf("LINK %d  PHY 0: %04X %04X %04X\n", net_link(), hw_eth_mii_read(0, 1), hw_eth_mii_read(0, 2),
                    hw_eth_mii_read(0, 3));
    }
    lprintf("%5lu END: IP ", since());
    print_ip((const unsigned char *)&ni->ip);
    lprintf(" LEASE %lu\n", ni->lease);
    counts();
    printf("IP %u.%u.%u.%u. SENDING THE LOG (%u BYTES)...\n", ((unsigned char *)&ni->ip)[0],
           ((unsigned char *)&ni->ip)[1], ((unsigned char *)&ni->ip)[2], ((unsigned char *)&ni->ip)[3], loglen);
    send_log();
    printf("SENT. A KEY ENDS\n");
    while (!kbhit()) net_poll();
    cgetc();
    return 0;
}
