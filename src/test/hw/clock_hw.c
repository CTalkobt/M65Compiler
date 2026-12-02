/* clock_hw.c — clock() on a real MEGA65: is it monotonic? (#855)
 *
 * clock() is 2^24 minus the KERNAL's decrementing frame counter at
 * $110C-$110E. On hardware <net.h> saw it run backwards. For 10 s this
 * samples it once a frame (the VIC-IV's frame counter $D7FA as the
 * reference) and logs each step that is not +1 with the raw bytes; the log
 * goes to the PC as UDP broadcasts (net_hw_peer.py writes them out).
 *
 *     cc45 -O2 src/test/hw/clock_hw.c -o clockhw.prg
 *     etherload -5 -r clockhw.prg
 */
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <conio.h>

#define REG(a) (*(volatile unsigned char *)(a))

static char logbuf[8000];
static unsigned int loglen;

static void lprintf(const char *fmt, ...) {
    static char line[120];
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

static void send_log(void) {
    struct sockaddr_in to;
    static unsigned char d[124];
    unsigned int i = 0, j, n;
    unsigned char f;
    signed int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(4567);
    to.sin_addr.s_addr = INADDR_BROADCAST;
    while (i <= loglen) {
        for (j = i; j < loglen && logbuf[j] != '\n'; j++) { }
        n = j - i;
        if (n > 120) n = 120;
        d[0] = 0xD5;
        d[1] = 0x10;
        memcpy(d + 2, logbuf + i, n);
        if (j >= loglen) {
            memcpy(d + 2 + n, "--END--", 7);
            n += 7;
        }
        sendto(s, d, n + 2, 0, (struct sockaddr *)&to, sizeof to);
        f = REG(0xD7FA);                /* a frame between datagrams */
        while (REG(0xD7FA) == f) net_poll();
        i = j + 1;
    }
    closesocket(s);
}

int main(void) {
    clock_t c, prev;
    unsigned char f, a, x, y;
    unsigned int frames, odd = 0, back = 0;
    putchar(14);
    printf("\nCLOCK() ON THE MEGA65: SAMPLING 10 S...\n");
    net_init();                         /* (as the network programs do, before sampling) */
    lprintf("CLOCK() SAMPLED EACH FRAME ($D7FA), STEPS OTHER THAN +1:\n");
    lprintf("$D06F %02X (BIT 7: 60 HZ)\n", REG(0xD06F));
    f = REG(0xD7FA);
    while (REG(0xD7FA) == f) { }
    prev = clock();
    for (frames = 0; frames < 500; frames++) {
        f = REG(0xD7FA);
        while (REG(0xD7FA) == f) { }
        c = clock();
        a = REG(0x110C);
        x = REG(0x110D);
        y = REG(0x110E);
        if (c != prev + 1) {
            odd++;
            if ((signed long)(c - prev) < 0) back++;
            if (odd <= 60)
                lprintf("FRAME %u: %lu -> %lu (%ld)  $110C-E %02X %02X %02X\n", frames, prev, c,
                        (signed long)(c - prev), a, x, y);
        }
        prev = c;
    }
    lprintf("%u FRAMES, %u STEPS NOT +1, %u BACKWARDS\n", frames, odd, back);
    printf("%u FRAMES, %u STEPS NOT +1, %u BACKWARDS. SENDING THE LOG...\n", frames, odd, back);
    send_log();
    printf("SENT. A KEY ENDS\n");
    while (!kbhit()) { }
    cgetc();
    return 0;
}
