/* qflags_hw.c — the flags the quad instructions set on a real MEGA65
 *
 * The 45GS02's quad instructions are said to set N and Z from the 32-bit
 * result (xemu does). <net.h>'s TCP lost every ACK of 1460 bytes ($5B4)
 * after SBCQ / BMI on hardware, as if N came from A (the low byte) alone.
 * This runs SBCQ, CMPQ, ADCQ, LDQ, INQ and DEQ on chosen values and logs
 * the result and N Z C beside what a 32-bit operation gives; the log goes
 * to the PC as UDP broadcasts (net_hw_peer.py writes them out).
 *
 *     cc45 -O2 src/test/hw/qflags_hw.c -o qflagshw.prg
 *     etherload -5 -r qflagshw.prg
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

/* op 0 SBCQ (a - b), 1 CMPQ (a ? b), 2 ADCQ (a + b), 3 LDQ a, 4 INQ (a + 1),
 * 5 DEQ (a - 1): the result into qres, the flags (P) returned */
static unsigned long qa, qb, qres;
static unsigned char qop;
asm("    .global _qtest\n"
    "    .extern _qa, _qb, _qres, _qop\n"
    "proc _qtest\n"
    "    .reg_clobbers A, X, Y, Z\n"
    "    .flag_clobbers C, N, Z, V\n"
    "    lda _qop\n"
    "    beq @sbc\n"
    "    cmp #1\n"
    "    beq @cmp\n"
    "    cmp #2\n"
    "    beq @adc\n"
    "    cmp #3\n"
    "    beq @ld\n"
    "    cmp #4\n"
    "    beq @in\n"
    "    cmp #6\n"
    "    beq @sbcst\n"
    "    cmp #7\n"
    "    beq @ldst\n"
    "    ldq _qa\n"
    "    deq\n"
    "    bra @out\n"
    "@sbc:\n"
    "    ldq _qa\n"
    "    sec\n"
    "    sbcq _qb\n"
    "    bra @out\n"
    "@cmp:\n"
    "    ldq _qa\n"
    "    cmpq _qb\n"
    "    bra @out\n"
    "@adc:\n"
    "    ldq _qa\n"
    "    clc\n"
    "    adcq _qb\n"
    "    bra @out\n"
    "@ld:\n"
    "    ldq _qb\n"
    "    ldq _qa\n"
    "    bra @out\n"
    "@in:\n"
    "    ldq _qa\n"
    "    inq\n"
    "@out:\n"
    "    php\n"
    "    stq _qres\n"
    "    pla\n"
    "    rts\n"
    "@sbcst:\n"                       /* SBCQ, then STQ: the flags after the store */
    "    ldq _qa\n"
    "    sec\n"
    "    sbcq _qb\n"
    "    stq _qres\n"
    "    php\n"
    "    pla\n"
    "    rts\n"
    "@ldst:\n"                        /* LDQ, then STQ */
    "    ldq _qa\n"
    "    stq _qres\n"
    "    php\n"
    "    pla\n"
    "    rts\n"
    "    .func_flags zp_call\n"
    "endproc\n");
__fastcall__ unsigned char qtest(void);

static const char *const names[8] = {"SBCQ", "CMPQ", "ADCQ", "LDQ ", "INQ ", "DEQ ", "SBCQ+STQ", "LDQ+STQ"};

static void one(unsigned char op, unsigned long a, unsigned long b) {
    unsigned char p, n, z, c, wn, wz, wc;
    unsigned long want = 0;
    qop = op;
    qa = a;
    qb = b;
    p = qtest();
    n = (p & 0x80) ? 1 : 0;
    z = (p & 0x02) ? 1 : 0;
    c = (p & 0x01) ? 1 : 0;
    switch (op) {
    case 0: case 1: case 6: want = a - b; wc = a >= b; break;
    case 7: want = a; wc = c; break;
    case 2: want = a + b; wc = want < a; break;
    case 3: want = a; wc = c; break;
    case 4: want = a + 1; wc = c; break;
    default: want = a - 1; wc = c; break;
    }
    wn = (want & 0x80000000UL) ? 1 : 0;
    wz = want == 0;
    lprintf("%s %08lX %08lX -> %08lX N%u Z%u C%u  WANT N%u Z%u C%u %s\n", names[op], a, b,
            op == 1 ? want : qres, n, z, c, wn, wz, wc,
            (n == wn && z == wz && c == wc) ? "OK" : "DIFF");
}

int main(void) {
    putchar(14);
    printf("\nQUAD FLAGS ON THE MEGA65...\n");
    net_init();
    lprintf("QUAD FLAGS: OP A B -> RESULT N Z C, AND A 32-BIT OPERATION'S\n");
    one(0, 0x7797B80DUL, 0x7797B259UL);     /* 1460 ($5B4): <net.h>'s lost ACK */
    one(0, 0x00000600UL, 0x00000000UL);     /* low byte 0, the rest not */
    one(0, 0x00000000UL, 0x00000001UL);     /* -1 */
    one(0, 0x80000000UL, 0x00000000UL);
    one(1, 0x000005B4UL, 0x00000000UL);
    one(1, 0x00000100UL, 0x00000100UL);
    one(1, 0x00000100UL, 0x00000200UL);
    one(2, 0x000000FFUL, 0x00000001UL);     /* $100: low byte 0 */
    one(2, 0xFFFFFFFFUL, 0x00000001UL);     /* 0, carry */
    one(3, 0x00000080UL, 0x00000001UL);     /* low byte negative, value positive */
    one(3, 0x00000100UL, 0x00000001UL);     /* low byte 0, value not */
    one(3, 0x80000000UL, 0x00000001UL);
    one(4, 0x000000FFUL, 0);
    one(4, 0xFFFFFFFFUL, 0);
    one(5, 0x00000100UL, 0);
    one(5, 0x00000001UL, 0);
    one(6, 0x38DC933DUL, 0x38DC8D3DUL);     /* $600: <net.h>'s lost ACK, then STQ */
    one(6, 0x00000258UL, 0x00000000UL);     /* $258: the one that worked */
    one(6, 0x00000080UL, 0x00000000UL);     /* low byte negative, value positive */
    one(6, 0x00000000UL, 0x00000001UL);     /* -1 */
    one(7, 0x00000100UL, 0);
    one(7, 0x00000080UL, 0);
    one(7, 0x80000000UL, 0);
    printf("SENDING THE LOG...\n");
    send_log();
    printf("SENT. A KEY ENDS\n");
    while (!kbhit()) { }
    cgetc();
    return 0;
}
