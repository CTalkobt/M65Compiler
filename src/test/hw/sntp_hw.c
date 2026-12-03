/* sntp_hw.c — <net.h>'s net_sntp on a real MEGA65 (#879), logged
 *
 * DHCP (the NTP server it gave, option 42, if any), then net_sntp from the
 * default server (NULL: DHCP's, else pool.ntp.org), from time.google.com and
 * from an address that does not answer (ETIMEDOUT), each call's time
 * (clock_us), the time_t and nanoseconds; the RTC beside them. Every line
 * goes to the PC with net_log (UDP 6666; the program's argument or
 * -DPC_IP='"a.b.c.d"', else broadcast), where the PC's own clock at arrival
 * shows how right the times are (time_t is seconds since 2000-01-01 UTC:
 * Unix time - 946684800).
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/sntp_hw.c -o sntphw.prg
 *     etherload -5 -r sntphw.prg
 */
#include <net.h>
#include <stdio.h>
#include <errno.h>
#include <time.h>

static void one(const char *name, const char *server) {
    struct timespec ts;
    unsigned long t0 = clock_us(), dt;
    signed int r = net_sntp(server, &ts);
    dt = clock_us() - t0;
    if (r)
        net_log("SNTP %s: -1 errno %d after %lu ms", name, errno, dt / 1000);
    else
        net_log("SNTP %s: time_t %ld ns %ld (call %lu ms)", name, ts.tv_sec, ts.tv_nsec, dt / 1000);
}

int main(int argc, char **argv) {
    struct timespec rt;
    struct in_addr a;
    const net_info_t *ni;
    const char *pc = argc > 1 ? argv[1] : 0;
#ifdef PC_IP
    if (!pc) pc = PC_IP;
#endif
    printf("sntp_hw\n");
    if (net_init()) {
        printf("net_init: errno %d\n", errno);
        return 1;
    }
    if (net_dhcp()) {
        printf("dhcp: errno %d\n", errno);
        return 1;
    }
    if (pc) net_log_to(inet_addr(pc), 6666);
    ni = net_info();
    a.s_addr = ni->ip;
    net_log("---- sntp_hw: ip %s", inet_ntoa(a));
    a.s_addr = ni->ntp;
    net_log("DHCP NTP server (option 42): %s", ni->ntp ? inet_ntoa(a) : "none");

    net_timeout(5 * CLOCKS_PER_SEC);
    one("default", 0);
    one("time.google.com", "time.google.com");
    one("pool.ntp.org", "pool.ntp.org");
    net_timeout(3 * CLOCKS_PER_SEC);
    one("10.255.255.1 (no answer)", "10.255.255.1");
    clock_gettime(CLOCK_REALTIME, &rt);
    net_log("RTC: time_t %ld", rt.tv_sec);
    net_log("--END--");
    printf("done\n");
    return 0;
}
