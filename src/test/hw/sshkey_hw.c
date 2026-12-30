/* sshkey_hw.c — <ssh.h>'s ssh_auth_publickey (#939) on a real MEGA65
 * against OpenSSH, reported to the PC
 *
 * The server: examples/mega65/c/sshterm's container (its Dockerfile: OpenSSH on
 * port 2222, a user "tester" whose ~/.ssh/authorized_keys has the line of
 * the key with the seed $40, $41, ... $5F:
 *     ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAICVDuS/xCVURR2rcg2nbbdyTNmWhGXjdoUBO4QZsqVWd sshterm-demo
 * a test key of that container only).
 *
 *     cd examples/mega65/c/sshterm && docker build -t cc45-sshd-test . && docker run -d -p 2222:22 cc45-sshd-test
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/sshkey_hw.c -o sshkey.prg
 *     etherload -5 -r sshkey.prg
 *
 * Each step's result to the PC as a UDP datagram (port 6666):
 *   1. ssh_connect;
 *   2. a key the server does not know (seed $60 ...): -1 EACCES (8);
 *   3. on the same connection the known key: 0 (and how long the signing
 *      and the server's answer took);
 *   4. a shell told "echo KEY $((6*7)); exit 5": "KEY 42" back, exit
 *      status 5;
 *   then --END--. The public keys come from ed25519_public on the MEGA65.
 * SSH_LOW_RAM (as sshterm): the program ends with a reset, not in BASIC.
 */
#include <net.h>
#include <ssh.h>
#include <crypto.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#pragma cc45 no_stack16
NET_FRAME_SIZE(590);
SSH_LOW_RAM;

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static ssh_t c;
static ssh_key_t key;
static unsigned char buf[128];
static char seen[24];
static signed int ls;
static struct sockaddr_in la;
static char lb[100];
static unsigned char lp;

/* the log: ASCII lines, a datagram each (cc45's capitals are ASCII's) */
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

/* "what r errno" */
static void R(const char *what, signed long r) {
    L(what);
    L(" ");
    N(r);
    L(" ERRNO ");
    N(errno);
    E();
}

/* ssh_auth_publickey with the key whose seed is first, first + 1, ... */
static signed int keylogin(unsigned char first) {
    unsigned char i;
    for (i = 0; i < 32; i++) key.seed[i] = (unsigned char)(first + i);
    ed25519_public(key.pub, key.seed);
    return ssh_auth_publickey(&c, "tester", &key);
}

int main(void) {
    static const unsigned char cmd[] = a"echo KEY $((6*7)); exit 5\r";
    struct sockaddr_in a;
    signed int s, r, n, i;
    unsigned long t0;
    unsigned char found = 0;
    if (net_init() || net_dhcp()) return 1;
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = inet_addr(PC_IP);
    L("--- SSHKEY_HW: PUBLIC-KEY LOGIN AGAINST OPENSSH, PORT 2222");
    E();
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = la.sin_addr.s_addr;
    s = socket(AF_INET, SOCK_STREAM, 0);
    r = connect(s, (struct sockaddr *)&a, sizeof a);
    r = r ? r : ssh_connect(&c, s);
    R("1. SSH_CONNECT", r);
    if (!r) {
        R("2. KEY WRONG (EACCES 8)", keylogin(0x60));
        t0 = clock_us();
        r = keylogin(0x40);
        L("3. KEY LOGIN MS ");
        N((signed long)((clock_us() - t0) / 1000));
        L(" ->");
        R("", r);
        r = r ? r : ssh_shell(&c, "vt100", 80, 25);
        r = r ? r : (ssh_send(&c, cmd, sizeof cmd - 1) == (signed int)(sizeof cmd - 1) ? (signed int)0 : -1);
        while (!r && (n = ssh_recv(&c, buf, sizeof buf)) > 0)
            for (i = 0; i < n; i++) {
                memmove(seen, seen + 1, sizeof seen - 1);
                seen[sizeof seen - 1] = (char)buf[i];
                if (!memcmp(seen + sizeof seen - 8, a"\nKEY 42\r", 8) || !memcmp(seen + sizeof seen - 7, a"KEY 42\r", 7)) found = 1;
            }
        L(found ? "4. KEY 42 YES, EXIT " : "4. KEY 42 NO, EXIT ");
        N(c.exit_status);
        E();
        ssh_close(&c);
    }
    closesocket(s);
    L("--END--");
    E();
    {   /* a moment for the datagrams, then a reset (SSH_LOW_RAM took BASIC's memory) */
        unsigned long w = clock_us();
        while (clock_us() - w < 500000UL)
            net_poll();
    }
    asm("sei");
    asm("jmp ($FFFC)");
    return 0;
}
