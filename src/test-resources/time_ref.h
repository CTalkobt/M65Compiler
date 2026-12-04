/* time_ref.h — the C time functions the assembly replaced (stdlib/strftime.c
 * and rtc.c before the rewrite), as references: test_time_asm_xemu.c checks
 * the library's against them; compiled signed by default, as the library's
 * C is (-fsigned-default) */
#include <time.h>
#include <string.h>

#pragma cc45 signed_default


static const char *const sf_day_names[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};
static const char *const sf_mon_names[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};

static char *sf_out;
static unsigned int sf_room;       /* bytes left before the NUL's */
static unsigned char sf_full;

static void sf_put(char c) {
    if (!sf_room) {
        sf_full = 1;
        return;
    }
    *sf_out++ = c;
    sf_room--;
}

static void sf_puts_n(const char *s, unsigned char n) {
    while (*s && n--) sf_put(*s++);
}

/* v in at least width digits, padded with pad (0: none) */
static void sf_num(long v, unsigned char width, char pad) {
    char d[11];
    int n = 0;
    if (v < 0) {
        sf_put('-');
        v = -v;
        if (width) width--;
    }
    do {
        d[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (pad && width-- > n) sf_put(pad);
    while (n) sf_put(d[--n]);
}

/* 52 or 53: the ISO weeks of year y */
static int sf_iso_weeks(long y) {
    long p = (y + y / 4 - y / 100 + y / 400) % 7;
    long q = ((y - 1) + (y - 1) / 4 - (y - 1) / 100 + (y - 1) / 400) % 7;
    return (p == 4 || q == 3) ? 53 : 52;
}

/* The ISO week (1-53) of tm; *year its ISO year */
static int sf_iso_week(const struct tm *tm, long *year) {
    long y = tm->tm_year + 1900L;
    int wd = (tm->tm_wday + 6) % 7 + 1;          /* Monday 1 ... Sunday 7 */
    int w = (tm->tm_yday + 1 - wd + 10) / 7;
    if (w < 1) {
        y--;
        w = sf_iso_weeks(y);
    } else if (w > sf_iso_weeks(y)) {
        y++;
        w = 1;
    }
    *year = y;
    return w;
}

static void sf_format(const char *f, const struct tm *tm);

/* (sf_conv and sf_format call each other: %c, %D... are formats themselves) */
#pragma cc45 recurse
static void sf_conv(char c, const struct tm *tm) {
    long y = tm->tm_year + 1900L, iy;
    int h12 = tm->tm_hour % 12;
    if (!h12) h12 = 12;
    switch (c) {
    case 'a': sf_puts_n(sf_day_names[tm->tm_wday % 7], 3); break;
    case 'A': sf_puts_n(sf_day_names[tm->tm_wday % 7], 99); break;
    case 'h':
    case 'b': sf_puts_n(sf_mon_names[tm->tm_mon % 12], 3); break;
    case 'B': sf_puts_n(sf_mon_names[tm->tm_mon % 12], 99); break;
    case 'c': sf_format("%a %b %e %H:%M:%S %Y", tm); break;
    case 'C': sf_num(y / 100, 2, '0'); break;
    case 'd': sf_num(tm->tm_mday, 2, '0'); break;
    case 'D': sf_format("%m/%d/%y", tm); break;
    case 'e': sf_num(tm->tm_mday, 2, ' '); break;
    case 'F': sf_format("%Y-%m-%d", tm); break;
    case 'g': sf_iso_week(tm, &iy); sf_num(iy % 100, 2, '0'); break;
    case 'G': sf_iso_week(tm, &iy); sf_num(iy, 0, 0); break;
    case 'H': sf_num(tm->tm_hour, 2, '0'); break;
    case 'I': sf_num(h12, 2, '0'); break;
    case 'j': sf_num(tm->tm_yday + 1, 3, '0'); break;
    case 'm': sf_num(tm->tm_mon + 1, 2, '0'); break;
    case 'M': sf_num(tm->tm_min, 2, '0'); break;
    case 'n': sf_put('\n'); break;
    case 'p': sf_puts_n(tm->tm_hour < 12 ? "AM" : "PM", 2); break;
    case 'r': sf_format("%I:%M:%S %p", tm); break;
    case 'R': sf_format("%H:%M", tm); break;
    case 'S': sf_num(tm->tm_sec, 2, '0'); break;
    case 't': sf_put('\t'); break;
    case 'T': sf_format("%H:%M:%S", tm); break;
    case 'u': sf_num((tm->tm_wday + 6) % 7 + 1, 0, 0); break;
    case 'U': sf_num((tm->tm_yday + 7 - tm->tm_wday) / 7, 2, '0'); break;
    case 'V': sf_num(sf_iso_week(tm, &iy), 2, '0'); break;
    case 'w': sf_num(tm->tm_wday, 0, 0); break;
    case 'W': sf_num((tm->tm_yday + 7 - (tm->tm_wday + 6) % 7) / 7, 2, '0'); break;
    case 'x': sf_format("%m/%d/%y", tm); break;
    case 'X': sf_format("%H:%M:%S", tm); break;
    case 'y': sf_num(y % 100, 2, '0'); break;
    case 'Y': sf_num(y, 0, 0); break;
    case 'z': sf_puts_n("+0000", 5); break;
    case 'Z': break;
    case '%': sf_put('%'); break;
    default: sf_put('%'); sf_put(c); break;
    }
}

#pragma cc45 recurse
static void sf_format(const char *f, const struct tm *tm) {
    char c;
    while ((c = *f++) != 0) {
        if (c != '%') {
            sf_put(c);
            continue;
        }
        c = *f++;
        if (c == 'E' || c == 'O') c = *f++;
        if (!c) {
            sf_put('%');
            break;
        }
        sf_conv(c, tm);
    }
}

unsigned int ref_strftime(char *restrict s, unsigned int max, const char *restrict fmt,
                      const struct tm *restrict tm) {
    if (!max) return 0;
    sf_out = s;
    sf_room = max - 1;
    sf_full = 0;
    sf_format(fmt, tm);
    *sf_out = 0;
    if (sf_full) {
        *s = 0;
        return 0;
    }
    return (unsigned int)(sf_out - s);
}



/* MEGA65 RTC I2C registers at $FFD71xx (directly mapped)
 * BCD-encoded per VHDL (mega65r3_i2c.vhdl / mega65r4_i2c.vhdl):
 *   $FFD7110: seconds (BCD)
 *   $FFD7111: minutes (BCD)
 *   $FFD7112: hours (BCD, 24h mode)
 *   $FFD7113: day of month (BCD)
 *   $FFD7114: month (BCD)
 *   $FFD7115: year (BCD, 00-99)
 *   $FFD7116: day of week (1-7)
 */


/* Days from 2000-01-01 to y-m-d (m 1-12) */
static long ref_days_from_civil(long y, int m, unsigned char d) {
    long era, yoe, doy, doe;
    if (m <= 2) y--;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153L * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 730425L;   /* 730425: 0000-03-01 to 2000-01-01 */
}

/* The date and time of t seconds after 2000-01-01 into *tm */
static void ref_tm_from_time(time_t t, struct tm *tm) {
    long days = t / 86400L;
    long secs = t % 86400L;
    long z, era, doe, yoe, y, doy, mp;
    int m, d;
    if (secs < 0) { secs += 86400L; days--; }
    tm->tm_hour = (int)(secs / 3600);
    tm->tm_min = (int)(secs / 60 % 60);
    tm->tm_sec = (int)(secs % 60);
    /* 2000-01-01 was a Saturday */
    tm->tm_wday = (int)((days % 7 + 13) % 7);
    z = days + 730425L;
    era = (z >= 0 ? z : z - 146096L) / 146097L;
    doe = z - era * 146097L;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096L) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    if (m <= 2) y++;
    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = m - 1;
    tm->tm_mday = d;
    tm->tm_yday = (int)(days - ref_days_from_civil(y, 1, 1));
    tm->tm_isdst = 0;
}

/* Static buffer for localtime/gmtime */
static struct tm ref_tm_buf;

struct tm *ref_gmtime(time_t *timer) {
    ref_tm_from_time(*timer, &ref_tm_buf);
    return &ref_tm_buf;
}


/* struct tm to time_t. Fields out of range are carried (tm_mon 12 is January
 * of the next year, tm_mday 0 the last day of the previous month, negative
 * values count back), and *tm is rewritten normalized with tm_wday/tm_yday */
time_t ref_mktime(struct tm *tm) {
    long y = tm->tm_year + 1900L;
    long mon = tm->tm_mon;
    time_t t;
    y += mon / 12;
    mon %= 12;
    if (mon < 0) { mon += 12; y--; }
    t = ref_days_from_civil(y, (int)mon + 1, 1) + tm->tm_mday - 1;
    t = t * 86400L + tm->tm_hour * 3600L + tm->tm_min * 60L + tm->tm_sec;
    ref_tm_from_time(t, tm);
    return t;
}

