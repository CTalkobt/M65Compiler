/* sshcopyid.c — ssh-copy-id on the MEGA65: a public key into a server's
 * ~/.ssh/authorized_keys, so that SSH logs in with the key afterwards
 *
 *     RUN "SSHCOPYID"
 *
 * It asks for the host (a.b.c.d, ":port" after it if not 22), the user,
 * the public key's file on drive 8 (sshkeygen's "id_ed25519.pub", or one
 * a PC made) and the password (not shown), starts the network (DHCP),
 * connects, shows the server's host key (its SHA-256: compare it with what
 * the server's admin gives you), logs in with the password and in a shell
 * runs what ssh-copy-id runs:
 *
 *     mkdir -p ~/.ssh && chmod 700 ~/.ssh && touch ~/.ssh/authorized_keys &&
 *     chmod 600 ~/.ssh/authorized_keys && echo '<the line>' >> ~/.ssh/authorized_keys
 *
 * (the line added only when it is not there yet), and tells whether it
 * worked. Then a key press resets the machine.
 *
 * Fitting bank 0 as examples/c/sshterm does: SSH_LOW_RAM puts the SSH and
 * cryptography work areas below the program (BASIC's run-time stack, the
 * KERNAL's screen at $0800, BASIC's variables), so the text goes to a
 * <vt100.h> screen in bank 5, and the program ends with a reset;
 * MEGA65_RAM_C000 (<mega65.h>) gives it $C000-$CFFF too.
 *
 * -DDEMO (make demo-prg, run by demo.sh): no keyboard and no disk; against
 * the OpenSSH container on PC_IP (examples/c/sshterm's: port 2222, user
 * "tester", password "Secret1"): a test key's line (its seed $20 ... $3F,
 * compiled in) copied, then a second connection logs in with that key
 * (ssh_auth_publickey). Each step's result goes to the PC as a UDP datagram
 * (port 6666).
 */
#include <net.h>
#include <ssh.h>
#include <vt100.h>
#include <input.h>
#include <far_ptr.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <mega65.h>
#ifdef DEMO
#include <crypto.h>
#endif

#define DRIVE 8

#pragma cc45 no_stack16
NET_FRAME_SIZE(590);
NET_SOCKETS(3, 1024);                 /* (the demo: its UDP socket and two connections) */
SSH_LOW_RAM;
MEGA65_RAM_C000;                    /* $C000-$CFFF the program's too */
#pragma cc45 max_inline_ir_size(0)  /* msg() and the like called, not copied */
#pragma section("low1", 0x1AA0)
#pragma section("low2", 0x1D00)

__section("low1") static ssh_t c;
__section("low1") static vt_t vt;
__section("low2") static char line[160];        /* the public key's line, ASCII */
__section("low2") static unsigned char buf[96];
__section("low2") static char seen[16];

/* ASCII text (a"...") on the screen */
static void msg(const char *s) {
    vt_write(&vt, (const unsigned char *)s, (unsigned int)strlen(s));
}

static void num(unsigned int v) {
    char d[6];
    unsigned char i = 5;
    d[5] = 0;
    do {
        d[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    msg(d + i);
}

#ifdef DEMO
#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
static const char demo_line[] = a"ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAICmsuuFBvMrwsi4alNNNC8c2HlJtC/4SyJeUvJMilm3X sshcopyid-demo";
__section("low2") static ssh_key_t key;
static signed int ls;
__section("low2") static struct sockaddr_in la;

/* a line to the PC (cc45's capitals are ASCII's) */
static void report(const char *s) {
    static char lb[64];
    unsigned char n = 0, ch;
    while ((ch = (unsigned char)*s++) != 0 && n < sizeof lb) lb[n++] = (char)(ch >= 0xC1 && ch <= 0xDA ? ch & 0x7F : ch);
    sendto(ls, lb, n, 0, (struct sockaddr *)&la, sizeof la);
}
#else
#define report(s) ((void)0)
__section("low2") static char host[24], user[32], pass[64], file[20];

/* a line typed: in ASCII (show 1), PETSCII (2: a file name) or not shown
 * (0: the password); RETURN ends it */
static void ask(const char *prompt, char *to, unsigned char size, unsigned char show) {
    unsigned char k, i = 0;
    char ch;
    msg(prompt);
    while ((k = input_key()) != CH_RETURN) {
        if (k == CH_DELETE) {
            if (i) {
                i--;
                if (show) msg(a"\b \b");
            }
        } else if ((k >= 0x20 && k < 0x80) || (k >= 0xC1 && k <= 0xDA)) {
            if (i < size - 1) {
                ch = (char)k;
                if (k >= 0x41 && k <= 0x5A) ch = (char)(k + 0x20);
                else if (k >= 0xC1) ch = (char)(k - 0x80);
                to[i++] = show == 2 ? (char)k : ch;
                if (show) vt_write(&vt, (const unsigned char *)&ch, 1);
            }
        }
    }
    to[i] = 0;
    msg(a"\r\n");
}

/* the public key's line from its file (before the network: the KERNAL's
 * disk calls still have their memory) */
static unsigned char read_line(void) {
    static char dosname[32];
    signed int n;
    unsigned char i;
    fd_t fd;
    if (!file[0]) strcpy(file, "id_ed25519.pub");
    strcpy(dosname, "0:");
    strcat(dosname, file);
    strcat(dosname, ",s,r");
    fd = cbm_open_ext(DRIVE, dosname, CBM_T_SEQ, 0xFF);
    if (fd < 0) return 0;
    if (cbm_drive_status(DRIVE) >= 20) {
        cbm_close(fd);
        return 0;
    }
    n = cbm_read(fd, line, sizeof line - 1);
    cbm_close(fd);
    line[n > 0 ? n : 0] = 0;
    for (i = 0; line[i]; i++)               /* its line's end */
        if (line[i] == 0x0A || line[i] == 0x0D) line[i] = 0;
    return !memcmp(line, a"ssh-", 4) && !strchr(line, '\'');
}
#endif

/* the end: a key (the demo: a moment), the VIC's screen back at $0800,
 * the KERNAL's reset (BASIC's memory set up again) */
static void finish(void) {
#ifdef DEMO
    unsigned int i;
    for (i = 0; i < 300; i++) net_poll();
#else
    msg(a"\r\n[press a key]");
    while (input_key())
        ;
    while (!input_key())
        ;
#endif
    vt_screen(0x0800UL);
    asm("sei");
    asm("jmp ($FFFC)");
}

static void fail(const char *what) {
    msg(a"\r\n");
    msg(what);
    msg(a" failed (errno ");
    num((unsigned int)errno);
    msg(a")\r\n");
    report(what);
    report(" FAILED");
    report("--END--");
    finish();
}

static signed int open_ssh(in_addr_t ip, unsigned int port) {
    struct sockaddr_in a;
    signed int s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = ip;
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) fail(a"tcp connect");
    if (ssh_connect(&c, s)) fail(a"ssh_connect");
    return s;
}

/* ssh-copy-id's command with the line, then "COPIED 42" (worked out by the
 * shell: its echo of the command line has $((6*7))); what comes shown */
static unsigned char copy(void) {
    static const char p1[] = a"umask 077; mkdir -p ~/.ssh && chmod 700 ~/.ssh && touch ~/.ssh/authorized_keys && "
                             a"chmod 600 ~/.ssh/authorized_keys && { grep -qxF '";
    static const char p2[] = a"' ~/.ssh/authorized_keys || echo '";
    static const char p3[] = a"' >> ~/.ssh/authorized_keys; } && echo COPIED $((6*7)); exit\r";
    unsigned char ok = 0;
    signed int n, k;
    unsigned int len = (unsigned int)strlen(line);
    if (ssh_shell(&c, "xterm", vt.w, vt.h)) return 0;
    ssh_send(&c, p1, sizeof p1 - 1);
    ssh_send(&c, line, len);
    ssh_send(&c, p2, sizeof p2 - 1);
    ssh_send(&c, line, len);
    ssh_send(&c, p3, sizeof p3 - 1);
    while ((n = ssh_recv(&c, buf, sizeof buf)) > 0) {
        vt_write(&vt, buf, (unsigned int)n);
        for (k = 0; k < n; k++) {
            memmove(seen, seen + 1, sizeof seen - 1);
            seen[sizeof seen - 1] = (char)buf[k];
            if (!memcmp(seen + sizeof seen - 9, a"COPIED 42", 9)) ok = 1;
        }
    }
    return ok && c.exit_status == 0;
}

int main(void) {
    far_ptr_t scr;
    unsigned char fp[32], i;
    unsigned int port = 22;
    signed int s;
    in_addr_t ip;
#ifndef DEMO
    char *p;
#endif

    /* from here on BASIC's memory is the program's: no way back but a reset */
    scr = far_malloc(2048, BANK5);
    if (!scr.bytes[0]) return 1;
    vt_screen(((unsigned long)scr.bytes[0] << 16) | ((unsigned int)scr.bytes[2] << 8) | scr.bytes[1]);
    vt_init(&vt);
    msg(a"sshcopyid: a public key into a server's authorized_keys\r\n\n");
#ifdef DEMO
    strcpy(line, demo_line);
#else
    ask(a"host (a.b.c.d[:port]): ", host, sizeof host, 1);
    ask(a"user: ", user, sizeof user, 1);
    ask(a"public key file on drive 8 (return: id_ed25519.pub): ", file, sizeof file, 2);
    if (!read_line()) fail(a"reading the public key's file");
    ask(a"password: ", pass, sizeof pass, 0);
    if ((p = strchr(host, ':')) != 0) {
        *p++ = 0;
        for (port = 0; *p >= '0' && *p <= '9'; p++) port = port * 10 + (unsigned int)(*p - '0');
    }
#endif
    msg(a"dhcp...");
    if (net_init() || net_dhcp()) fail(a"network");
#ifdef DEMO
    ip = inet_addr(PC_IP);
    port = 2222;
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = ip;
    report("--- SSHCOPYID DEMO");
#else
    ip = inet_addr(host);
#endif
    msg(a" connecting...");
    s = open_ssh(ip, port);
    ssh_fingerprint(&c, fp);
    msg(a"\r\nthe server's host key, sha256:\r\n");
    for (i = 0; i < 32; i++) {
        buf[0] = (unsigned char)a"0123456789abcdef"[fp[i] >> 4];
        buf[1] = (unsigned char)a"0123456789abcdef"[fp[i] & 15];
        vt_write(&vt, buf, 2);
    }
    msg(a"\r\n");
#ifdef DEMO
    i = ssh_auth_password(&c, "tester", "Secret1") == 0;
#else
    i = ssh_auth_password(&c, user, pass) == 0;
    memset(pass, 0, sizeof pass);
#endif
    if (!i) fail(a"password login");
    report("1. PASSWORD LOGIN YES");
    i = copy();
    ssh_close(&c);
    closesocket(s);
    if (!i) fail(a"copying the key");
    msg(a"\r\nthe key is in authorized_keys: ssh logs in with it now\r\n");
    report("2. COPIED YES");
#ifdef DEMO
    /* a login with the key: the copy worked (first the network polled a
     * moment: the first connection's socket freed) */
    for (s = 0; s < 200; s++) net_poll();
    for (i = 0; i < 32; i++) key.seed[i] = (unsigned char)(0x20 + i);
    ed25519_public(key.pub, key.seed);
    s = open_ssh(ip, port);
    i = ssh_auth_publickey(&c, "tester", &key) == 0;
    memset(&key, 0, sizeof key);
    report(i ? "3. KEY LOGIN YES" : "3. KEY LOGIN NO");
    ssh_close(&c);
    closesocket(s);
    report("--END--");
#endif
    finish();
    return 0;
}
