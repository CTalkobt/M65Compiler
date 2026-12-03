/* report_hw.c — a test program run on a MEGA65 with its printed lines sent
 * to the PC instead of read off the screen (net_log: UDP broadcast, port
 * 6666; src/test/hw/net_hw_peer.py prints them)
 *
 *     cc45 -O2 '-DTEST_FILE="../../test-resources/test_x25519_xemu.c"' \
 *          src/test/hw/report_hw.c -o x.prg
 *     etherload -5 -r x.prg
 *
 * Where the lines go: the program's first argument, an address
 * (RUN "X" : REM 192.168.1.96), else -DPC_IP='"a.b.c.d"' (for etherload -r,
 * which passes none), else a broadcast (which a PC on Wi-Fi now and then
 * misses).
 *
 * The test's main is renamed and its printf goes to net_log; the network
 * is started (DHCP) first, the test run, then "--END--".
 */
#include <net.h>
#include <stdio.h>
#include <stdarg.h>

static int hw_printf(const char *fmt, ...) {
    static char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    net_log("%s", line);
    return 0;
}

#define printf hw_printf
#define main test_main
#include TEST_FILE
#undef main
#undef printf

int main(int argc, char **argv) {
    signed int r;
    in_addr_t to = INADDR_NONE;
    printf("\nRUNNING " TEST_FILE "; RESULTS GO TO THE PC (UDP 6666)\n");
    r = net_init();
    if (!r) r = net_dhcp();
    if (r) printf("NO NETWORK\n");
    if (argc > 1) to = inet_addr(argv[1]);
#ifdef PC_IP
    if (to == INADDR_NONE) to = inet_addr(PC_IP);
#endif
    if (to != INADDR_NONE) net_log_to(to, 6666);   /* to one PC: broadcasts over Wi-Fi get lost */
    net_log("--- %s", TEST_FILE);
    test_main();
    net_log("--END--");
    printf("DONE\n");
    return 0;
}
