/* sshwin_hw.c — ssh_window on a real MEGA65 against OpenSSH, reported to
 * the PC (#913)
 *
 * The server: the OpenSSH container of ssh_hw.c (port 2222, user "tester").
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/sshwin_hw.c -o sshwin.prg -Wl,--stack-page=0x1B
 *     etherload -5 -r sshwin.prg
 *
 * A shell as xterm of 80 x 25, then (each answer to the PC as a UDP
 * datagram, port 6666):
 *   1. "stty size": 25 80
 *   2. ssh_window(&c, 100, 30), "stty size": 30 100
 *   3. ssh_window(&c, 80, 50), "stty size": 50 80
 * (<vt100.h> does not fit beside the network stack and the client in bank
 * 0; test_vt100_rec_xemu.c checks it against what programs send.)
 */
#include <net.h>
#include <ssh.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_FRAME_SIZE(590);
#ifdef ZP_LOW
asm(".global __zp_page, __zp_page_isr\n__zp_page = $1C00\n__zp_page_isr = $1C00\n");
#endif

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static unsigned char buf[200];
static unsigned char seen[160];             /* the last bytes, for "30 100" */
static ssh_t c;

static signed int ls;
static struct sockaddr_in la;
static char lb[100];
static unsigned char lp;

static void L(const char *s) {
    unsigned char ch;
    while ((ch = (unsigned char)*s++) && lp < sizeof lb) lb[lp++] = (char)(ch >= 0xC1 && ch <= 0xDA ? ch & 0x7F : ch);
}

static void N(signed long v) {
    char d[11];
    unsigned char k = 0;
    unsigned long u = (unsigned long)v;
    if (v < 0) {
        L("-");
        u = (unsigned long)-v;
    }
    do {
        d[k++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    while (k && lp < sizeof lb) lb[lp++] = d[--k];
}

static void E(void) {
    sendto(ls, lb, lp, 0, (struct sockaddr *)&la, sizeof la);
    lp = 0;
}

/* the shell's output for ms milliseconds, through the terminal */
static void run(const unsigned char *cmd, unsigned int n, unsigned int ms) {
    signed int r;
    unsigned long t0 = clock_us();
    unsigned int i;
    memset(seen, 0, sizeof seen);
    if (n) ssh_send(&c, cmd, n);
    while ((clock_us() - t0) / 1000 < ms) {
        r = ssh_recv(&c, buf, sizeof buf);
        if (r > 0) {
            for (i = 0; i < (unsigned int)r; i++) {
                memmove(seen, seen + 1, sizeof seen - 1);
                seen[sizeof seen - 1] = buf[i];
            }
        } else if (r < 0 && errno == EAGAIN) {
            net_poll();
        } else {
            break;
        }
    }
}

/* "<what> yes / no": the ASCII text s among the last bytes */
static void found(const char *what, const unsigned char *s) {
    unsigned char n = (unsigned char)strlen((const char *)s), i, ok = 0;
    for (i = 0; i + n <= sizeof seen; i++)
        if (!memcmp(seen + i, s, n)) ok = 1;
    L(what);
    L(ok ? " YES" : " NO");
    E();
}

int main(void) {
    static const unsigned char size[] = a"stty size\r";
    static const unsigned char bye[] = a"exit\r";
    struct sockaddr_in a;
    in_addr_t pc;
    signed int s, r;
    if (net_init() || net_dhcp()) return 1;
    pc = inet_addr(PC_IP);
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = pc;
    L("--- SSHWIN_HW");
    E();
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = pc;
    if (connect(s, (struct sockaddr *)&a, sizeof a)) {
        L("TCP CONNECT FAILED");
        E();
        return 0;
    }
    r = ssh_connect(&c, s);
    if (!r) r = ssh_auth_password(&c, "tester", "Secret1");
    if (!r) r = ssh_shell(&c, "xterm", 80, 25);
    L("SHELL ");
    N(r);
    L(" ERRNO ");
    N(r ? errno : 0);
    E();
    if (r) return 0;
    net_nonblock(s, 1);
    run(0, 0, 1500);
    run(size, sizeof size - 1, 1000);
    found("1. STTY SIZE 25 80", a"25 80");
    r = ssh_window(&c, 100, 30);
    L("SSH_WINDOW ");
    N(r);
    E();
    run(size, sizeof size - 1, 1000);
    found("2. STTY SIZE 30 100", a"30 100");
    r = ssh_window(&c, 80, 50);
    L("SSH_WINDOW ");
    N(r);
    E();
    run(size, sizeof size - 1, 1000);
    found("3. STTY SIZE 50 80", a"50 80");
    run(bye, sizeof bye - 1, 1000);
    L("EXIT ");
    N(c.exit_status);
    E();
    ssh_close(&c);
    closesocket(s);
    L("--END--");
    E();
    return 0;
}
