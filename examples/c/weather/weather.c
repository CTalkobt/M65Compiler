/* weather.c — the weather in a line, from wttr.in over plain HTTP (<http.h>)
 *
 *     RUN "WEATHER" : REM LONDON
 *     RUN "WEATHER" : REM NEW+YORK
 *
 * http_get("http://wttr.in/LONDON?format=3"): wttr.in answers with one line,
 * the place, a weather symbol (an emoji, UTF-8) and the temperature,
 * "London: <cloud> +7°C". The symbols are shown as words and ° as a space
 * (PETSCII has neither). No HTTP_HTTPS: plain HTTP alone links no TLS.
 * -DCITY='"..."' when there is no BASIC line (etherload -r); -DWEATHER_LOG
 * as wget's.
 */
#include <http.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

static char url[80];
static unsigned long cp;                /* a UTF-8 character's code point */
static unsigned char more;              /* its continuation bytes to come */

__attribute__((noinline)) static void outs(const char *p) {
    while (*p) putchar(*p++);
}

#ifdef WEATHER_LOG
static signed int log_s = -1;
static struct sockaddr_in log_to;
static char log_b[90];
static unsigned char log_n;
#define LOG_CH(c) (log_n < sizeof log_b - 1 ? (void)(log_b[log_n++] = (char)(c)) : (void)0)
#else
#define LOG_CH(c) ((void)0)
#endif

static void out(char c) {
    putchar(c);
#ifdef WEATHER_LOG
    {
        unsigned char u = (unsigned char)c;
        LOG_CH(u >= 0x41 && u <= 0x5A ? u + 0x20 : u >= 0xC1 && u <= 0xDA ? u - 0x80 : u);
    }
#endif
}

static void words(const char *p) {
    while (*p) out(*p++);
}

/* wttr.in's symbols as words */
static void symbol(unsigned long c) {
    switch (c) {
    case 0x2600: words("sunny"); break;
    case 0x2601: words("cloudy"); break;
    case 0x26C5: words("partly cloudy"); break;
    case 0x1F324: words("mostly sunny"); break;
    case 0x1F325: words("mostly cloudy"); break;
    case 0x1F326: words("showers"); break;
    case 0x1F327: words("rain"); break;
    case 0x1F328: case 0x2744: words("snow"); break;
    case 0x26C8: case 0x1F329: words("thunder"); break;
    case 0x1F32B: words("fog"); break;
    case 0x2728: words("clear"); break;
    case 0x1F319: words("clear night"); break;
    case 0xB0: out(' '); break;         /* the degree sign */
    case 0xFE0F: break;                 /* (a variation selector) */
    default: out('?'); break;
    }
}

static signed int page(void *ctx, const unsigned char *d, unsigned int n) {
    unsigned char b;
    (void)ctx;
    while (n--) {
        b = *d++;
        if (more) {                     /* UTF-8: the continuation bytes */
            cp = cp << 6 | (b & 0x3F);
            if (!--more) symbol(cp);
        } else if (b >= 0xF0) {
            cp = b & 0x07;
            more = 3;
        } else if (b >= 0xE0) {
            cp = b & 0x0F;
            more = 2;
        } else if (b >= 0xC0) {
            cp = b & 0x1F;
            more = 1;
        } else if (b == 10 || (b >= 32 && b < 127)) {
            out(b == 10 ? '\n' : http_petscii(b));
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *city = argc > 1 && argv[1][0] ? argv[1] : 0;
    signed int status;
    putchar(14);
#ifdef CITY
    if (!city) city = CITY;
#endif
    if (!city) {
        outs("usage: RUN \"WEATHER\" : REM city\n");
        return 1;
    }
    strcpy(url, "http://wttr.in/");
    strncat(url, city, 40);
    strcat(url, "?format=3");
    outs("dhcp...\n");
    if (net_init() || net_dhcp()) {
        outs("no network\n");
        return 1;
    }
#ifdef WEATHER_LOG
    log_s = socket(AF_INET, SOCK_DGRAM, 0);
    log_to.sin_family = AF_INET;
    log_to.sin_port = htons(6666);
    log_to.sin_addr.s_addr = inet_addr(WEATHER_LOG);
#endif
    status = http_get(url, page, 0);
    if (status != 200) {
        outs(status < 0 ? "failed\n" : "no answer\n");
#ifdef WEATHER_LOG
        words(status < 0 ? "failed" : "status not 200");
#endif
    }
#ifdef WEATHER_LOG
    LOG_CH(10);
    sendto(log_s, log_b, log_n, 0, (struct sockaddr *)&log_to, sizeof log_to);
    log_n = 0;
    words("--END--");
    LOG_CH(10);
    sendto(log_s, log_b, log_n, 0, (struct sockaddr *)&log_to, sizeof log_to);
#endif
    return status != 200;
}
