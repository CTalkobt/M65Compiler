/* ntptime.c — the network's time (SNTP) beside the MEGA65's RTC, and the
 * RTC set from it (#879)
 *
 *     RUN "NTPTIME"                          DHCP's NTP server, else pool.ntp.org
 *     RUN "NTPTIME" : REM TIME.GOOGLE.COM    that server
 *     RUN "NTPTIME" : REM POOL.NTP.ORG, -5   and the RTC's time zone (hours
 *                                            from UTC, or -3:30 / +5:45)
 *
 * The server and the time zone come from the BASIC line, after ":REM"
 * (main's argc / argv). It starts the network (net_init, DHCP), asks the
 * server (net_sntp: the time as time_t and nanoseconds, half the round trip
 * added), reads the RTC (clock_gettime) and shows both, in the RTC's time
 * zone, and how far apart they are. Y sets the RTC: at the start of the next
 * network second (clock_us timing the wait), clock_settime(CLOCK_REALTIME).
 * The RTC keeps whole seconds, the time zone's: the MEGA65 has none of its
 * own, so the offset is the program's argument (UTC if not given).
 *
 * Built with -DNTPTIME_CHECK (make check) it formats a fixed network time
 * instead, without the network or the RTC, and prints "ntptime check ok"
 * when the dates and times come out as they should.
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <conio.h>

static char line[32];

static const char *when(time_t t) {
    strftime(line, sizeof line, "%Y-%m-%d %H:%M:%S", gmtime(&t));
    return line;
}

/* "-5", "+5:45", "-3:30": seconds east of UTC */
static signed long zone(const char *s) {
    signed long sign = 1, h, m = 0;
    const char *c;
    while (*s == ' ') s++;
    if (*s == '-') {
        sign = -1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    h = atoi(s);
    c = strchr(s, ':');
    if (c) m = atoi(c + 1);
    return sign * (h * 3600L + m * 60L);
}

static void show_zone(signed long z) {
    signed long a = z < 0 ? -z : z;
    printf("UTC%c%ld", z < 0 ? '-' : '+', a / 3600);
    if (a % 3600) printf(":%02ld", a % 3600 / 60);
}

/* how far the RTC (whole seconds) is from the network's time, in ms */
static void show_diff(time_t rtc, const struct timespec *net) {
    signed long ms = (signed long)(rtc - net->tv_sec) * 1000L - net->tv_nsec / 1000000L;
    signed long a = ms < 0 ? -ms : ms;
    if (a < 1000) {
        printf("the RTC is within a second (%ld ms)\n", ms);
        return;
    }
    printf("the RTC is %ld.%03ld s %s\n", a / 1000, a % 1000, ms < 0 ? "slow" : "fast");
}

int main(int argc, char **argv) {
    const char *server = 0;
    signed long tz = 0;
    struct timespec nt, rt;
#ifndef NTPTIME_CHECK
    unsigned long wait_us, t0, since;
    const net_info_t *ni;
#endif

    putchar(14);                        /* upper and lower case */
    printf("ntptime: network time (SNTP)\n\n");
    if (argc > 1 && argv[1][0]) server = argv[1];
    if (argc > 2) tz = zone(argv[2]);

#ifdef NTPTIME_CHECK
    (void)server;
    tz = zone("-5");
    nt.tv_sec = 849700000L;             /* 2026-12-04 11:46:40 UTC */
    nt.tv_nsec = 250000000L;
    rt.tv_sec = nt.tv_sec + tz - 3;     /* an RTC 3.25 s slow */
#else
    if (net_init()) {
        printf("no network (net_init: errno %d)\n", errno);
        return 1;
    }
    printf("dhcp...");
    if (net_dhcp()) {
        printf(" no answer (errno %d)\n", errno);
        return 1;
    }
    ni = net_info();
    {
        struct in_addr a;
        a.s_addr = ni->ip;
        printf(" %s\n", inet_ntoa(a));
    }
    if (server) {
        printf("server: %s\n", server);
    } else if (ni->ntp) {
        struct in_addr a;
        a.s_addr = ni->ntp;
        printf("server: %s (dhcp's)\n", inet_ntoa(a));
    } else {
        printf("server: pool.ntp.org\n");
    }
    net_timeout(5 * CLOCKS_PER_SEC);
    if (net_sntp(server, &nt)) {
        printf("no time from the server (errno %d)\n", errno);
        return 1;
    }
    t0 = clock_us();                    /* (the answer's time) */
    clock_gettime(CLOCK_REALTIME, &rt);
#endif
    nt.tv_sec += tz;                    /* the RTC's zone */

    printf("network: %s.%03ld ", when(nt.tv_sec), nt.tv_nsec / 1000000L);
    show_zone(tz);
    printf("\nrtc:     %s\n", when(rt.tv_sec));
    show_diff(rt.tv_sec, &nt);

#ifdef NTPTIME_CHECK
    /* (the times as the dates and clock times they are) */
    if (!strcmp(when(nt.tv_sec), "2026-12-04 06:46:40") && !strcmp(when(rt.tv_sec), "2026-12-04 06:46:37"))
        printf("\nntptime check ok\n");
    else
        printf("\nntptime check failed\n");
    return 0;
#else
    printf("\nset the RTC to the network's time? (y/n) ");
    if ((cgetc() | 0x20) != ('y' | 0x20)) {
        printf("no\n");
        return 0;
    }
    printf("yes\n");
    /* the network's time now: the answer's and the time since (clock_us),
     * then the start of its next second waited for */
    since = clock_us() - t0 + (unsigned long)nt.tv_nsec / 1000UL;
    nt.tv_sec += (time_t)(since / 1000000UL) + 1;
    wait_us = 1000000UL - since % 1000000UL;
    t0 = clock_us();
    while (clock_us() - t0 < wait_us) {
    }
    nt.tv_nsec = 0;
    if (clock_settime(CLOCK_REALTIME, &nt)) {
        printf("clock_settime: errno %d\n", errno);
        return 1;
    }
    clock_gettime(CLOCK_REALTIME, &rt);
    printf("rtc:     %s\n", when(rt.tv_sec));
    return 0;
#endif
}
