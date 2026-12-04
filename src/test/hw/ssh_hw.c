/* ssh_hw.c — <ssh.h> on a real MEGA65 against OpenSSH, reported to the PC
 * (#912)
 *
 * The server: OpenSSH in a container on the PC (port 2222), with a user
 * "tester", password "Secret1" (a test account of the container only):
 *
 *     FROM alpine:latest
 *     RUN apk add --no-cache openssh openssh-server-pam && \
 *         adduser -D -s /bin/sh tester && echo 'tester:Secret1' | chpasswd && \
 *         ssh-keygen -A && \
 *         printf 'PasswordAuthentication yes\nKbdInteractiveAuthentication no\n' >> /etc/ssh/sshd_config
 *     CMD ["/usr/sbin/sshd", "-D", "-e"]
 *
 *     docker build -t cc45-sshd-test . && docker run -d -p 2222:22 cc45-sshd-test
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/ssh_hw.c -o sshhw.prg -Wl,--stack-page=0x1B
 *     etherload -5 -r sshhw.prg
 *
 * (The network stack, the cryptography and the client fill bank 0: the
 * frames at $1600 (NET_FRAME_SIZE), the stack in page $1B, the base page
 * at $1C00.)
 *
 * 1. ssh_connect (its time), the host key's fingerprint (compare with
 *    ssh-keygen -lf the container's /etc/ssh/ssh_host_ed25519_key.pub), a
 *    wrong password (EACCES), then the right one on the same connection, a
 *    shell (vt100, 80 x 25) told "seq 1 3000; echo HELLO $((6*7)); exit 3":
 *    about 14 KB back in packets of up to 32 KB, the end of it, the exit
 *    status.
 * 2. A second connection, the socket non-blocking after ssh_shell:
 *    "sleep 1; echo DONE; exit": ssh_recv's EAGAINs counted while it
 *    sleeps, then DONE and the end.
 * Every step's result goes to the PC as a UDP datagram (port 6666).
 */
#include <net.h>
#include <ssh.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_FRAME_SIZE(590);
#ifdef ZP_LOW                           /* the base page below the program */
asm(".global __zp_page, __zp_page_isr\n__zp_page = $1C00\n__zp_page_isr = $1C00\n");
#endif

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static unsigned char buf[200];
static char tail[49];                   /* the last 48 bytes come */
static unsigned long total;
static unsigned int again;
static ssh_t c;

/* the log: lines built here, a UDP datagram each (net_log's printf is
 * 2.5 KB this program has not got); the text is ASCII (capitals: cc45's
 * strings are PETSCII, whose unshifted letters are ASCII's capitals) */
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

/* "<what> <r> ERRNO <e>" */
static void R(const char *what, signed int r) {
    L(what);
    L(" ");
    N(r);
    L(" ERRNO ");
    N(r < 0 ? errno : 0);
}

/* the shell's output to its end, non-blocking or not: the last bytes kept */
static void drain(void) {
    signed int r;
    unsigned int i;
    unsigned char ch;
    unsigned long t0 = clock_us();
    total = 0;
    again = 0;
    for (;;) {
        r = ssh_recv(&c, buf, sizeof buf);
        if (r < 0 && errno == EAGAIN) {
            again++;
            net_poll();
            continue;
        }
        if (r <= 0) break;
        total += (unsigned long)r;
        for (i = 0; i < (unsigned int)r; i++) {
            ch = buf[i];
            if (ch < 32 || ch > 126) ch = '.';
            memmove(tail, tail + 1, 47);
            tail[47] = (char)ch;
        }
    }
    R("RECV", r);
    L(": ");
    N(total);
    L(" BYTES, EAGAIN ");
    N(again);
    L(", MS ");
    N((clock_us() - t0) / 1000);
    L(", EXIT ");
    N(c.exit_status);
    E();
    lp = 0;
    lb[0] = '|';
    memcpy(lb + 1, tail, 48);
    lp = 49;
    E();
}

static unsigned char session(in_addr_t pc, const char *pass) {
    struct sockaddr_in a;
    unsigned char fp[32], i;
    signed int r;
    unsigned long t0;
    signed int s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = pc;
    if (connect(s, (struct sockaddr *)&a, sizeof a)) {
        R("TCP CONNECT", -1);
        E();
        return 0;
    }
    t0 = clock_us();
    r = ssh_connect(&c, s);
    R("SSH_CONNECT", r);
    L(" MS ");
    N((clock_us() - t0) / 1000);
    E();
    if (r) return 0;
    ssh_fingerprint(&c, fp);
    L("FINGERPRINT ");
    for (i = 0; i < 32; i++) {
        lb[lp++] = "0123456789abcdef"[fp[i] >> 4];
        lb[lp++] = "0123456789abcdef"[fp[i] & 15];
    }
    E();
    if (pass) {
        R("AUTH WRONG", ssh_auth_password(&c, "tester", pass));
        L(" (EACCES 8)");
        E();
    }
    r = ssh_auth_password(&c, "tester", "Secret1");
    r = r ? r : ssh_shell(&c, "vt100", 80, 25);
    R("AUTH AND SHELL", r);
    E();
    return r == 0;
}

int main(void) {
    static const unsigned char cmd1[] = a"seq 1 3000; echo HELLO $((6*7)); exit 3\r";
    static const unsigned char cmd2[] = a"sleep 1; echo DONE; exit\r";
    in_addr_t pc;
    if (net_init() || net_dhcp()) return 1;
    pc = inet_addr(PC_IP);
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = pc;
    L("--- SSH_HW 1. OPENSSH ON THE PC, PORT 2222");
    E();
    if (session(pc, "wrong")) {
        R("SEND", ssh_send(&c, cmd1, sizeof cmd1 - 1));
        E();
        drain();
    }
    R("SSH_CLOSE", ssh_close(&c));
    E();
    closesocket(c.s);
    L("2. NON-BLOCKING");
    E();
    if (session(pc, 0)) {
        net_nonblock(c.s, 1);
        R("SEND", ssh_send(&c, cmd2, sizeof cmd2 - 1));
        E();
        drain();
    }
    R("SSH_CLOSE", ssh_close(&c));
    E();
    closesocket(c.s);
    L("--END--");
    E();
    return 0;
}
