/* negq_hw.c — what NEGQ ($42 $42 $42) does on a real MEGA65
 *
 * clock() (2^24 - the KERNAL's frame counter, by NEGQ) stepped back by 255
 * on hardware whenever the counter's low byte was 0, as if only A were
 * negated. This runs NEGQ on known values and logs each result beside the
 * 32-bit two's complement; the log goes to the PC as UDP broadcasts
 * (net_hw_peer.py writes them out).
 *
 *     cc45 -O2 src/test/hw/negq_hw.c -o negqhw.prg
 *     etherload -5 -r negqhw.prg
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

/* Q = v, NEGQ, the result back */
asm("    .global _negq_test\n"
    "proc _negq_test\n"
    "    .zp_uses $10, $11, $12, $13\n"
    "    .reg_clobbers A, X, Y, Z\n"
    "    .flag_clobbers C, N, Z, V\n"
    "    ldq $10\n"
    "    negq\n"
    "    rts\n"
    "    .func_flags zp_call, leaf\n"
    "endproc\n");
__fastcall__ unsigned long negq_test(unsigned long v);

int main(void) {
    static const unsigned long v[6] = {1UL, 0x00D9FA01UL, 0x00D9FA00UL, 0x12345678UL, 0x80000000UL, 0x000000FFUL};
    unsigned char i, bad = 0;
    unsigned long r, want;
    putchar(14);
    printf("\nNEGQ ON THE MEGA65\n");
    net_init();
    lprintf("NEGQ: VALUE -> RESULT (WANT), A 32-BIT TWO'S COMPLEMENT\n");
    for (i = 0; i < 6; i++) {
        r = negq_test(v[i]);
        want = 0UL - v[i];
        if (r != want) bad++;
        lprintf("%08lX -> %08lX (%08lX) %s\n", v[i], r, want, r == want ? "OK" : "WRONG");
        printf("%08lX -> %08lX (%08lX) %s\n", v[i], r, want, r == want ? "OK" : "WRONG");
    }
    lprintf("%u OF 6 WRONG\n", bad);
    printf("%u OF 6 WRONG. SENDING THE LOG...\n", bad);
    send_log();
    printf("SENT. A KEY ENDS\n");
    while (!kbhit()) { }
    cgetc();
    return 0;
}
