/* sshterm.c — an SSH terminal: <ssh.h> and <vt100.h> in one program in bank 0
 *
 *     RUN "SSHTERM"
 *
 * It asks for the host (a.b.c.d, ":port" after it if not 22), the user and
 * a private key's file on drive 8 (examples/c/sshkeys' sshkeygen makes one,
 * or copy ssh-keygen -t ed25519's, without a passphrase, to the disk;
 * RETURN: none), starts the network (DHCP), connects, shows the server's
 * host key (its SHA-256, in hex: compare with ssh-keygen -lf -E sha256),
 * logs in with the key (ssh_auth_publickey), or with a password (not
 * shown) when there is no key or the server refuses it, and opens a shell
 * as an xterm of 80 x 25. What the shell sends goes through the terminal (vt_write, its
 * queries answered by vt_reply), the keyboard goes to it (vt_key): cursor
 * keys, F1-F4, RUN/STOP as Ctrl-C, CTRL+letter as control codes.
 *
 * Fitting bank 0: SSH_LOW_RAM puts the client's and the cryptography's work
 * areas (3.7 KB) below the program, in BASIC's run-time stack, the old
 * screen at $0800 and BASIC's variables; the screen goes to bank 5
 * (vt_screen); NET_FRAME_SIZE(590) puts the frames at $1600; the 8-bit
 * stack in page 1; MEGA65_RAM_C000 (<mega65.h>) adds $C000-$CFFF to the
 * program's RAM. So once the terminal is up the program does not return
 * to BASIC: when the shell ends (or the connection fails) it shows the
 * screen for a moment (an error: until a key), points the VIC at $0800
 * again and resets the machine.
 *
 * -DDEMO: no BASIC line, no keyboard; the automatic run that checks the
 * terminal against OpenSSH in a container on a PC (demo.sh does it all,
 * see README.md): user "tester", port 2222 of PC_IP, a test key's login
 * (its seed $40 ... $5F compiled in; the container's authorized_keys has its
 * public key), each step's result to the PC as a UDP datagram (port 6666):
 *   0. the key login, its time
 *   1. "stty size": 25 80
 *   2. ssh_window(&c, 100, 30), "stty size": 30 100 (then 80 x 25 again)
 *   3. "ls --color=always -l /etc | head -30", the screen (25 lines)
 *   4. vi on a file of 60 lines, G (its end), the screen, :q
 *   then the shell's exit status and "--END--".
 */
#include <net.h>
#include <ssh.h>
#include <vt100.h>
#include <input.h>
#include <far_ptr.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <mega65.h>
#ifdef DEMO
#include <crypto.h>
#endif

#pragma cc45 no_stack16
NET_FRAME_SIZE(590);
SSH_LOW_RAM;
MEGA65_RAM_C000;
/* msg() and the like called, not copied into each caller: 900 bytes */
#pragma cc45 max_inline_ir_size(0)
/* the program's own buffers below it too: after the frames ($1600-$1A9F)
 * and the base page ($1C00) */
#pragma section("low1", 0x1AA0)
#pragma section("low2", 0x1D00)

__section("low1") static ssh_t c;
__section("low1") static vt_t vt;
__section("low2") static unsigned char buf[160];
__section("low2") static ssh_key_t key;

/* ASCII text (a"...") on the terminal */
static void msg(const unsigned char *s) {
    vt_write(&vt, s, (unsigned int)strlen((const char *)s));
}

static void num(unsigned long v) {
    unsigned char d[11], i = 10;
    d[10] = 0;
    do {
        d[--i] = (unsigned char)('0' + v % 10);
        v /= 10;
    } while (v);
    msg(d + i);
}

/* The end: wait (ms, or for a key when 0), the VIC's screen back at $0800,
 * then the KERNAL's reset (it sets up BASIC's memory, which SSH_LOW_RAM
 * took, again) */
static void finish(unsigned int ms) {
    unsigned long t0 = clock_us();
#ifndef DEMO
    if (!ms) {
        msg(a"\r\n[press a key]");
        while (input_key())
            ;
        while (!input_key())
            ;
    }
#endif
    while ((clock_us() - t0) / 1000 < ms)
        ;
    vt_screen(0x0800UL);
    asm("sei");
    asm("jmp ($FFFC)");
}

#ifdef DEMO
#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
__section("low1") static unsigned char seen[48]; /* the last bytes, for "30 100" */
static signed int ls = -1;
__section("low2") static struct sockaddr_in la;
__section("low2") static char lb[100];
static unsigned char lp;
static void L(const char *s);
static void N(signed long v);
static void E(void);
#endif

/* what failed, errno, and the end (the demo: logged, reset after 5 s) */
static void fail(const unsigned char *what) {
    msg(a"\r\n");
    msg(what);
    msg(a" failed (errno ");
    num((unsigned long)errno);
    msg(a")");
#ifdef DEMO
    L((const char *)what);
    L(" FAILED, ERRNO ");
    N(errno);
    E();
    L("--END--");
    E();
    finish(5000);
#else
    finish(0);
#endif
}

#ifdef DEMO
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
    if (ls >= 0) sendto(ls, lb, lp, 0, (struct sockaddr *)&la, sizeof la);
    lp = 0;
}
#else
__section("low2") static char host[24], user[32], pass[64], kfile[20];

/* cc45's PETSCII in ASCII: letters swap case (PETSCII $41 is 'a') */
static char to_ascii(char ch) {
    unsigned char u = (unsigned char)ch;
    if (u >= 0x41 && u <= 0x5A) return (char)(u + 0x20);
    if (u >= 0xC1 && u <= 0xDA) return (char)(u - 0x80);
    return ch;
}

/* a line typed, in ASCII (show 1), as typed (2: a file name) or not shown
 * (0: the password); RETURN ends it */
static void ask(const unsigned char *prompt, char *to, unsigned char size, unsigned char show) {
    unsigned char key, i = 0;
    msg(prompt);
    while ((key = input_key()) != CH_RETURN) {
        if (key == CH_DELETE) {
            if (i) {
                i--;
                if (show) msg(a"\b \b");
            }
        } else if (key >= 0x20 && key < 0x80 || key >= 0xC1 && key <= 0xDA) {
            if (i < size - 1) {
                to[i] = to_ascii((char)key);
                if (show) vt_write(&vt, (const unsigned char *)to + i, 1);
                if (show == 2) to[i] = (char)key;
                i++;
            }
        }
    }
    to[i] = 0;
    msg(a"\r\n");
}
#endif

/* what the shell sends, through the terminal, its queries answered: 0
 * when the channel has closed */
static unsigned char pump(void) {
    signed int r;
    unsigned char k, out[12];
#ifdef DEMO
    unsigned int i;
#endif
    r = ssh_recv(&c, buf, sizeof buf);
    if (r > 0) {
        vt_write(&vt, buf, (unsigned int)r);
#ifdef DEMO
        for (i = 0; i < (unsigned int)r; i++) {
            memmove(seen, seen + 1, sizeof seen - 1);
            seen[sizeof seen - 1] = buf[i];
        }
#endif
        if ((k = vt_reply(&vt, out)) != 0) ssh_send(&c, out, k);
        return 1;
    }
    if (r < 0 && errno == EAGAIN) {
        net_poll();
        return 1;
    }
    return 0;
}

#ifdef DEMO
/* cmd sent, then what comes for ms milliseconds */
static void run(const unsigned char *cmd, unsigned int n, unsigned int ms) {
    unsigned long t0 = clock_us();
    memset(seen, 0, sizeof seen);
    if (n) ssh_send(&c, cmd, n);
    while ((clock_us() - t0) / 1000 < ms)
        if (!pump()) break;
}

/* "<what> YES / NO": the ASCII text s among the last bytes */
static void found(const char *what, const unsigned char *s) {
    unsigned char n = (unsigned char)strlen((const char *)s), i, ok = 0;
    for (i = 0; i + n <= sizeof seen; i++)
        if (!memcmp(seen + i, s, n)) ok = 1;
    L(what);
    L(ok ? " YES" : " NO");
    E();
}

/* the screen, a datagram a row: screen codes back to ASCII */
static void screen(void) {
    unsigned char x, y, v;
    for (y = 0; y < vt.h; y++) {
        lp = 0;
        lb[lp++] = '|';
        for (x = 0; x < vt.w && lp < sizeof lb; x++) {
            v = *(unsigned char __far *)(vt.scr + y * vt.stride + x) & 0x7F;
            if (v == 0) v = 0x40;
            else if (v <= 0x1A) v += 0x60;      /* small letters */
            else if (v >= 0x41 && v <= 0x5A) ;  /* capitals */
            else if (v == 0x5D) v = 0x7C;
            else if (v == 0x64) v = 0x5F;
            else if (v == 0x40) v = 0x2D;
            else if (v > 0x40) v = 0x23;
            lb[lp++] = (char)v;
        }
        E();
    }
}

int main(void) {
    static const unsigned char size[] = a"stty size\r";
    static const unsigned char lsc[] = a"ls --color=always -l /etc | head -30\r";
    static const unsigned char vi[] = a"seq 1 60 | sed 's/^/vi line /' > /tmp/x; vi /tmp/x\r";
    static const unsigned char vig[] = a"G";
    static const unsigned char viq[] = a":q\r";
    static const unsigned char bye[] = a"exit\r";
#else
int main(void) {
    unsigned char key, out[4], n;
    unsigned int port = 22;
    char *p;
#endif
    struct sockaddr_in a;
    far_ptr_t scr;
    signed int s, r;
#ifdef DEMO
    unsigned long t0;
#endif
#ifndef DEMO
    unsigned char fp[32];
#endif

    /* from here on BASIC's memory is the program's: no way back but a reset */
    scr = far_malloc(2048, BANK5);
    if (!scr.bytes[0]) return 1;
    vt_screen(((unsigned long)scr.bytes[0] << 16) | ((unsigned int)scr.bytes[2] << 8) | scr.bytes[1]);
    vt_init(&vt);

#ifndef DEMO
    msg(a"ssh terminal\r\n\n");
    ask(a"host (a.b.c.d[:port]): ", host, sizeof host, 1);
    ask(a"user: ", user, sizeof user, 1);
    ask(a"private key file on drive 8 (return: a password): ", kfile, sizeof kfile, 2);
    /* the key read before the network starts */
    if (kfile[0] && ssh_key_load(&key, 0, 0, kfile, 8)) {
        msg(a"the key not read (errno ");
        num((unsigned long)errno);
        msg(a"): a password then\r\n");
        kfile[0] = 0;
    }
    if ((p = strchr(host, ':')) != 0) {
        *p++ = 0;
        for (port = 0; *p >= '0' && *p <= '9'; p++) port = port * 10 + (unsigned int)(*p - '0');
    }
#endif
    msg(a"dhcp...");
    if (net_init() || net_dhcp()) fail(a"network");
#ifdef DEMO
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = inet_addr(PC_IP);
    L("--- SSHTERM DEMO");
    E();
#endif
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
#ifdef DEMO
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = inet_addr(PC_IP);
#else
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(host);
#endif
    msg(a" connecting...");
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) fail(a"tcp connect");
    msg(a" ssh...");
    if (ssh_connect(&c, s)) fail(a"ssh_connect");
#ifndef DEMO
    ssh_fingerprint(&c, fp);
    msg(a"\r\nhost key sha256:\r\n");
    for (r = 0; r < 32; r++) {
        buf[0] = a"0123456789abcdef"[fp[r] >> 4];
        buf[1] = a"0123456789abcdef"[fp[r] & 15];
        vt_write(&vt, buf, 2);
    }
    msg(a"\r\n");
#endif
#ifdef DEMO
    for (r = 0; r < 32; r++) key.seed[r] = (unsigned char)(0x40 + r);
    ed25519_public(key.pub, key.seed);
    t0 = clock_us();
    r = ssh_auth_publickey(&c, "tester", &key);
    memset(&key, 0, sizeof key);
    t0 = (clock_us() - t0) / 1000;
    L("0. KEY LOGIN ");
    N(r);
    E();
    L("0. KEY LOGIN TOOK MS ");
    N((signed long)t0);
    E();
#else
    r = -1;
    if (kfile[0]) {
        msg(a"key login...");
        r = ssh_auth_publickey(&c, user, &key);
        memset(&key, 0, sizeof key);
        msg(r ? a" refused\r\n" : a" ok\r\n");
    }
    if (r) {
        ask(a"password: ", pass, sizeof pass, 0);
        r = ssh_auth_password(&c, user, pass);
        memset(pass, 0, sizeof pass);
    }
#endif
    if (r) fail(a"login");
    if (ssh_shell(&c, "xterm", vt.w, vt.h)) fail(a"ssh_shell");
    net_nonblock(s, 1);
#ifdef DEMO
    L("SHELL 0");
    E();
    run(0, 0, 1500);
    run(size, sizeof size - 1, 1000);
    found("1. STTY SIZE 25 80", a"25 80");
    ssh_window(&c, 100, 30);
    run(size, sizeof size - 1, 1000);
    found("2. STTY SIZE 30 100", a"30 100");
    ssh_window(&c, vt.w, vt.h);
    run(lsc, sizeof lsc - 1, 2000);
    L("3. LS");
    E();
    screen();
    run(vi, sizeof vi - 1, 2500);
    run(vig, 1, 1500);
    L("4. VI");
    E();
    screen();
    run(viq, sizeof viq - 1, 1000);
    run(bye, sizeof bye - 1, 1000);
    L("EXIT ");
    N(c.exit_status);
    E();
#else
    while (pump())
        if ((key = input_key()) != 0 && (n = vt_key(&vt, key, out)) != 0) ssh_send(&c, out, n);
#endif
    ssh_close(&c);
    closesocket(s);
#ifdef DEMO
    L("--END--");
    E();
#endif
    finish(3000);
    return 0;
}
