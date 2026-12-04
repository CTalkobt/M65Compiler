/* wget.c — a page over HTTP or HTTPS with <http.h>, shown or saved
 *
 *     RUN "WGET" : REM EXAMPLE.COM/
 *     RUN "WGET" : REM HTTPS://EXAMPLE.COM/
 *     RUN "WGET" : REM HTTPS://EXAMPLE.COM/, PAGE
 *
 * The URL (and a file name) come from the BASIC line after ":REM" (main's
 * argc / argv). It starts the network (DHCP), then http_get follows the
 * redirects, undoes chunked transfer coding and hands the page over a piece
 * at a time: each header line shown as it comes, then the page; with a file
 * name the page goes into a sequential file on drive 8 instead (its bytes as
 * they came) and only the headers are shown. HTTP_HTTPS links the TLS
 * client, so https:// works (the certificate is not checked: <tls.h>);
 * NET_FRAME_SIZE(590) and HTTP_BUFFERS_AT(0x1AA0) make room for it in bank
 * 0 (the network's and http's buffers in $1600-$1EFF, which BASIC 65 leaves
 * to programs), and the program prints with putchar instead of printf.
 *
 * -DWGET_LOG='"a.b.c.d"' also sends each line shown to that PC as a UDP
 * datagram to port 6666 (no file then: the room is the log's), and
 * -DURL='"..."' gets a page when there is no BASIC line (etherload -r),
 * -DSAVE_AS='"name"' saves it to that file then (small letters in C are
 * the unshifted ones BASIC's line has: the name NAME on the disk).
 */
#include <http.h>
#include <tls.h>                        /* (TLS_BUFFER_AT) */
#include <cbm.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

NET_FRAME_SIZE(590);                    /* both frame buffers at $1600-$1A9F */
#ifndef WGET_SOCKETS                    /* (2: DNS's and the connection; http_get waits */
#ifdef WGET_LOG                         /* for one a redirect left in TIME_WAIT; and the */
#define WGET_SOCKETS 3                  /* log's) */
#else
#define WGET_SOCKETS 2
#endif
#endif
NET_SOCKETS(WGET_SOCKETS, 1536);        /* (61 bytes of BSS a socket) */
HTTP_BUFFERS_AT(0x1AA0);                /* and http's after them, to $1D27 */
HTTP_HTTPS;
#pragma section("low", 0x1D28)          /* and the program's own buffers after http's */
TLS_BUFFER_AT(0x1D91);                  /* and TLS's 256 bytes after them, to $1E90 */

__section("low") static char line[81];
__section("low") static char name[24];
static unsigned char nline;
#define LFN 2                           /* the file's logical file number */
static unsigned char file;

#ifdef WGET_LOG
static void flush(void);

/* PETSCII text into the line (a new line at \n), so that it is logged too */
__attribute__((noinline)) static void outs(const char *p) {
    for (; *p; p++) {
        if (*p == '\n' || nline == sizeof line - 1) flush();
        if (*p != '\n') line[nline++] = *p;
    }
}
#else
__attribute__((noinline)) static void outs(const char *p) {
    while (*p) putchar(*p++);
}
#endif

static void outn(unsigned long v) {
    char d[11];
    unsigned char i = 10;
    d[10] = 0;
    do {
        d[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    outs(d + i);
}

#ifdef WGET_LOG
static signed int log_s = -1;
static struct sockaddr_in log_to;

/* a line to the PC (UDP 6666), in ASCII (PETSCII letters swapped back) */
static void log_line(const char *p) {
    static char b[90];
    unsigned char n = 0, u;
    if (log_s < 0) return;
    while (p[n] && n < sizeof b - 1) {
        u = (unsigned char)p[n];
        b[n++] = (char)(u >= 0x41 && u <= 0x5A ? u + 0x20 : u >= 0xC1 && u <= 0xDA ? u - 0x80 : u);
    }
    b[n++] = 10;
    sendto(log_s, b, n, 0, (struct sockaddr *)&log_to, sizeof log_to);
}
#endif

/* the line so far shown (and logged); a new one begun */
static void flush(void) {
    unsigned char i;
    line[nline] = 0;
    for (i = 0; i < nline; i++) putchar(line[i]);   /* (not outs: in the log build it fills line) */
    putchar('\n');
#ifdef WGET_LOG
    log_line(line);
#endif
    nline = 0;
}

/* ASCII text onto the screen, a line at a time (80 columns) */
static void show(const unsigned char *p, unsigned int n) {
    while (n--) {
        if (*p == 10 || nline == sizeof line - 1) flush();
        if (*p >= 32 && *p < 127) line[nline++] = http_petscii(*p);
        p++;
    }
}

static void header(void *ctx, const char *h) {
    (void)ctx;
    show((const unsigned char *)h, strlen(h));
    flush();
}

static signed int page(void *ctx, const unsigned char *data, unsigned int len) {
    (void)ctx;
    if (!file) {
        show(data, len);
        return 0;
    }
#ifndef WGET_LOG                        /* (the KERNAL's own calls: small) */
    if (cbm_k_chkout(LFN)) return 1;
    while (len--) cbm_k_bsout(*data++);
    cbm_k_clrch();
    return cbm_k_readst() & 0x83;       /* (an error: stop) */
#else
    return 1;
#endif
}

int main(int argc, char **argv) {
    const char *url;
    signed int status;

    putchar(14);
    url = argc > 1 && argv[1][0] ? argv[1] : 0;
#ifdef URL
    if (!url) url = URL;
#endif
    if (!url) {
        outs("usage: RUN \"WGET\" : REM url[, file]\n");
        return 1;
    }
#ifndef WGET_LOG
    {
        const char *p = argc > 2 && argv[2][0] ? argv[2] : 0;
#ifdef SAVE_AS
        if (!p) p = SAVE_AS;
#endif
        if (p) {                        /* the page into a file: "NAME,S,W" */
        unsigned char i;
        for (i = 0; p[i] && i < 16; i++) name[i] = p[i];
        memcpy(name + i, ",s,w", 5);    /* (unshifted s and w, as BASIC sends them) */
        cbm_k_setlfs(LFN, 8, 2);
        cbm_k_setnam(name);
        if (cbm_k_open() || cbm_drive_status(8)) {    /* (OPEN succeeds when the drive refuses) */
            cbm_k_close(LFN);
            outs("cannot open the file\n");
            return 1;
        }
        file = 1;
        }
    }
#endif
    outs("dhcp...\n");
    if (net_init() || net_dhcp()) {
        outs("no network\n");
        return 1;
    }
#ifdef WGET_LOG
    log_s = socket(AF_INET, SOCK_DGRAM, 0);
    log_to.sin_family = AF_INET;
    log_to.sin_port = htons(6666);
    log_to.sin_addr.s_addr = inet_addr(WGET_LOG);
    log_line("--- WGET");
#endif
    http_header = header;
    status = http_get(url, page, 0);
    if (nline) flush();
#ifndef WGET_LOG
    if (file) cbm_k_close(LFN);
#endif
    if (status < 0) {
        outs("failed, errno ");
        outn((unsigned long)errno);
        flush();
    } else {
        outs("-- status ");
        outn((unsigned long)status);
        outs(", ");
        outn(http_info()->received);
        outs(" bytes");
        if (file) outs(" saved");
        flush();
    }
#ifdef WGET_LOG
    log_line("--END--");
#endif
    return status < 0;
}
