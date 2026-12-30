/* sshexec_hw.c — a channel without a terminal (#1126) and its stderr
 * (#1127) on a real MEGA65 against OpenSSH, reported to the PC
 *
 * The server: examples/mega65/c/sshterm's container (port 2222, user "tester",
 * password "Secret1"; its sshd has "Subsystem sftp internal-sftp", so there
 * is no sftp-server to start from a shell):
 *
 *     cd examples/mega65/c/sshterm && docker build -t cc45-sshd-test . &&
 *         docker run -d --name cc45-sshd -p 2222:22 cc45-sshd-test
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/sshexec_hw.c -o sshexec.prg -Wl,--stack-page=0x1B
 *     etherload -5 -r sshexec.prg
 *
 * One connection a check (about 5 s each to connect):
 *   1. ssh_exec "echo hi": "hi\n", exit status 0
 *   2. ssh_subsystem "sftp": SFTP's INIT (version 3) answered with VERSION 3
 *   3. ssh_subsystem "nonesuch": -1 ECONNREFUSED
 *   4. ssh_exec "cat", "hello" sent, ssh_eof: cat ends, "hello" back,
 *      exit status 0
 *   5. ssh_exec "echo out; echo err >&2", ssh_recv_stderr called first:
 *      "out\n" from ssh_recv, "err\n" from ssh_recv_stderr
 *   6. the same without ssh_recv_stderr: "out\n" only
 * A line "<n>. <what> PASS" or "... FAIL" for each goes to the PC as a UDP
 * datagram (port 6666), then "--END--".
 */
#include <net.h>
#include <ssh.h>
#include <string.h>
#include <errno.h>

NET_FRAME_SIZE(590);

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static ssh_t c;
static in_addr_t pc;
static unsigned char out[64], err[64];
static unsigned int on, en;

/* the log: a line a datagram, ASCII (cc45's strings are PETSCII: their
 * shifted capitals made ASCII's) */
static signed int ls;
static struct sockaddr_in la;
static char lb[120];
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

/* "<what> PASS|FAIL r <r> errno <e> exit <x>" */
static void verdict(const char *what, unsigned char ok, signed int r) {
    L(what);
    L(ok ? " PASS" : " FAIL");
    L(" R ");
    N(r);
    L(" ERRNO ");
    N(r < 0 ? errno : 0);
    L(" EXIT ");
    N(c.exit_status);
    E();
}

/* connected and logged in: 0, or -1 */
static signed int login(void) {
    struct sockaddr_in a;
    signed int s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = pc;
    if (connect(s, (struct sockaddr *)&a, sizeof a)) return -1;
    if (ssh_connect(&c, s)) return -1;
    return ssh_auth_password(&c, "tester", "Secret1");
}

static void bye(void) {
    ssh_close(&c);
    closesocket(c.s);
}

/* the channel read to its end: its output into out, stderr into err when
 * keep (ssh_recv_stderr called first); the last ssh_recv's result */
static signed int drain(unsigned char keep) {
    signed int r, m;
    on = en = 0;
    if (keep) ssh_recv_stderr(&c, err, sizeof err);
    for (;;) {
        r = ssh_recv(&c, out + on, sizeof out - on);
        if (r < 0 && errno == EAGAIN && keep) {
            m = ssh_recv_stderr(&c, err + en, sizeof err - en);
            if (m > 0) en += (unsigned int)m;
            continue;
        }
        if (r <= 0 || (on += (unsigned int)r) == sizeof out) return r;
    }
}

int main(void) {
    static const unsigned char init[] = {0, 0, 0, 5, 1, 0, 0, 0, 3};    /* SSH_FXP_INIT, version 3 */
    signed int r;
    unsigned char k;
    if (net_init() || net_dhcp()) return 1;
    pc = inet_addr(PC_IP);
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = pc;
    L("--- SSHEXEC_HW OPENSSH ON THE PC, PORT 2222");
    E();

    r = login();
    r = r ? r : ssh_exec(&c, "echo hi");
    r = r ? r : drain(0);
    verdict("1. EXEC ECHO", r == 0 && on == 3 && !memcmp(out, a"hi\n", 3) && c.exit_status == 0, r);
    bye();

    r = login();
    r = r ? r : ssh_subsystem(&c, "sftp");
    if (!r && ssh_send(&c, init, sizeof init) != sizeof init) r = -1;
    for (on = 0; !r && on < 9; on += (unsigned int)k) {                 /* VERSION: length, 2, version */
        k = 0;
        r = ssh_recv(&c, out + on, 9 - on);
        if (r > 0) {
            k = (unsigned char)r;
            r = 0;
        } else if (r == 0) {
            r = -1;
        }
    }
    verdict("2. SUBSYSTEM SFTP", r == 0 && out[4] == 2 && out[5] == 0 && out[6] == 0 && out[7] == 0 && out[8] == 3, r);
    bye();

    r = login();
    r = r ? r : ssh_subsystem(&c, "nonesuch");
    verdict("3. SUBSYSTEM NONESUCH", r == -1 && errno == ECONNREFUSED, r);
    bye();

    r = login();
    r = r ? r : ssh_exec(&c, "cat");
    if (!r && ssh_send(&c, a"hello", 5) != 5) r = -1;
    r = r ? r : ssh_eof(&c);
    r = r ? r : drain(0);
    verdict("4. EXEC CAT EOF", r == 0 && on == 5 && !memcmp(out, a"hello", 5) && c.exit_status == 0, r);
    bye();

    r = login();
    r = r ? r : ssh_exec(&c, "echo out; echo err >&2");
    r = r ? r : drain(1);
    verdict("5. STDERR KEPT", r == 0 && on == 4 && !memcmp(out, a"out\n", 4) && en == 4 && !memcmp(err, a"err\n", 4), r);
    bye();

    r = login();
    r = r ? r : ssh_exec(&c, "echo out; echo err >&2");
    r = r ? r : drain(0);
    verdict("6. STDERR PASSED OVER", r == 0 && on == 4 && !memcmp(out, a"out\n", 4), r);
    bye();

    L("--END--");
    E();
    return 0;
}
