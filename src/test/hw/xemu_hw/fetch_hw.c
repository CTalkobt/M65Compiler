/* fetch_hw.c — run_xemu_hw.sh's step after a test has run on a MEGA65
 * (#782), loaded with etherload -r (no reset): what the test's hw_save.s45
 * saved at $1C7E at its exit (the "SV" mark, the exit status, $BFF0-$BFFF and
 * the test's results, 276 bytes) sent to the PC as one UDP datagram to PC_IP,
 * port 4590, where run_xemu_hw.sh checks it as test_xemu.sh checks xemu's
 * memory dump. The mark is cleared after: a next test that never gets to its
 * exit leaves none.
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/xemu_hw/fetch_hw.c -o fetch.prg
 */
#include <net.h>
#include <string.h>
#include <time.h>

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#define SAVED ((const unsigned char *)0x1C7E)
#define SAVED_LEN (2 + 2 + 16 + 256)

int main(void) {
    static unsigned char copy[SAVED_LEN];
    struct sockaddr_in a;
    signed int u, k;
    clock_t t0;
    memcpy(copy, SAVED, SAVED_LEN);         /* (before the network's buffers move) */
    *(volatile unsigned char *)0x1C7E = 0;  /* (the mark: used) */
    if (net_init() || net_dhcp()) return 1;
    u = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(4590);
    a.sin_addr.s_addr = inet_addr(PC_IP);
    for (k = 0; k < 3; k++) {               /* (three times: the PC takes the first) */
        sendto(u, copy, SAVED_LEN, 0, (struct sockaddr *)&a, sizeof a);
        t0 = clock();
        while (clock() - t0 < 10) net_poll();
    }
    closesocket(u);
    return 0;
}
