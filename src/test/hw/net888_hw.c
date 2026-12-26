/* net888_hw.c — <net.h>'s IPv4 fragment reassembly (#888) on a real
 * network: the PC's net_hw_peer.py sends datagrams of 1400 to 8184 bytes
 * (its burst, D5 05: one datagram of the size asked for), which its kernel
 * fragments at the link's MTU (1480 bytes of payload a fragment), and the
 * MEGA65 takes them whole (NET_REASSEMBLY(8192): 8184 bytes of data and
 * UDP's header; rings of 8704 bytes); 9000 bytes, longer than the buffer,
 * is dropped. Each datagram: D5 06 0 0, then byte k = k & 255. Logged with
 * net_log (UDP 6666).
 *
 *     src/test/hw/run_hw.sh src/test/hw/net888_hw.c
 */
#include <net.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_REASSEMBLY(8192);
NET_SOCKETS(2, 8704);

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static unsigned char buf[9200];
static unsigned int fails;
static signed int s;
static struct sockaddr_in pc;

static void verdict(const char *what, unsigned int size, int ok) {
    if (!ok) fails++;
    net_log("%s %s %u", ok ? "PASS" : "FAIL", what, size);
}

/* one datagram of size bytes asked for; its length (0 none in 3 s, -1 wrong bytes) */
static signed long ask(unsigned int size) {
    unsigned char req[8] = {0xD5, 0x05, 0, 1, 0, 0, 5000 >> 8, 5000 & 255};
    clock_t t;
    signed int r;
    unsigned int k;
    req[4] = (unsigned char)(size >> 8);
    req[5] = (unsigned char)size;
    t = clock();                        /* (sent again while ARP asks for the PC) */
    while (sendto(s, req, sizeof req, 0, (struct sockaddr *)&pc, sizeof pc) < 0 && clock() - t < 2 * CLOCKS_PER_SEC)
        net_poll();
    t = clock();
    while (clock() - t < 3 * CLOCKS_PER_SEC) {
        net_poll();
        r = recv(s, buf, sizeof buf, 0);
        if (r < 0) continue;
        if (buf[0] != 0xD5 || buf[1] != 0x06) return -1;
        for (k = 4; k < (unsigned int)r; ++k)
            if (buf[k] != (unsigned char)k) return -1;
        return r;
    }
    return 0;
}

int main(void) {
    static const unsigned int sizes[6] = {1400, 1600, 3000, 4500, 6000, 8184};
    struct sockaddr_in me;
    signed long r;
    unsigned char i;

    if (net_init()) return 1;
    net_log_to(inet_addr(PC_IP), 6666);
    net_log("--- NET888_HW");
    if (net_dhcp()) {
        net_log("DHCP FAILED %d", errno);
        goto end;
    }
    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(5000);
    bind(s, (struct sockaddr *)&me, sizeof me);
    net_nonblock(s, 1);
    memset(&pc, 0, sizeof pc);
    pc.sin_family = AF_INET;
    pc.sin_port = htons(4567);
    pc.sin_addr.s_addr = inet_addr(PC_IP);

    for (i = 0; i < 6; ++i) {
        r = ask(sizes[i]);
        net_log(" %u BYTES: %ld", sizes[i], r);
        verdict("WHOLE", sizes[i], r == (signed long)sizes[i]);
    }
    for (i = 0; i < 3; ++i) {           /* again, back to back */
        r = ask(sizes[5 - i]);
        verdict("AGAIN", sizes[5 - i], r == (signed long)sizes[5 - i]);
    }
    r = ask(9000);
    net_log(" 9000 BYTES (OVER THE BUFFER): %ld", r);
    verdict("DROPPED", 9000, r == 0);
    r = ask(2000);
    verdict("WHOLE AFTER IT", 2000, r == 2000);

end:
    net_log("%u FAILED", fails);
    net_log("--END--");
    return 0;
}
