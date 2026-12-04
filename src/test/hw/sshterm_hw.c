/* sshterm_hw.c — an SSH session in the terminal, one program in bank 0, on
 * a real MEGA65 against OpenSSH (#913)
 *
 * The server: the OpenSSH container of ssh_hw.c (port 2222, user "tester").
 *
 *     cc45 -O2 '-DPC_IP="192.168.1.96"' src/test/hw/sshterm_hw.c -o sshterm.prg
 *     etherload -5 -r sshterm.prg
 *
 * The client's work areas below the program (<ssh.h> SSH_LOW_RAM), the
 * screen in bank 5 (vt_screen), the frames at $1600 (NET_FRAME_SIZE(590)),
 * the 8-bit stack in page 1. A shell as xterm of 80 x 25, shown by
 * vt_write, its queries answered (vt_reply); to the PC as UDP datagrams
 * (port 6666):
 *   1. "stty size": 25 80
 *   2. ssh_window(&c, 100, 30), "stty size": 30 100 (then 80 x 25 again)
 *   3. "ls --color=always -l /etc | head -30", the screen (25 lines)
 *   4. vi on a file of 60 lines, G (its end), the screen, :q
 * With -DINTERACTIVE, instead of 1-4, the keyboard is the terminal's
 * (input_key, vt_key) until the shell ends. The program does not return
 * to BASIC (SSH_LOW_RAM took its memory): with "--END--" sent it shows the
 * last screen for 3 seconds, points the VIC at $0800 again and resets the
 * machine through the KERNAL's reset vector (a cold start).
 */
#include <net.h>
#include <ssh.h>
#include <vt100.h>
#include <input.h>
#include <far_ptr.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#pragma cc45 no_stack16
NET_FRAME_SIZE(590);
SSH_LOW_RAM;

#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif

static unsigned char buf[160];
static unsigned char seen[48];              /* the last bytes, for "30 100" */
static ssh_t c;
static vt_t vt;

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

/* The end: the screen for 3 s, the VIC's screen back at $0800, then the
 * KERNAL's reset (it sets up BASIC's memory, which SSH_LOW_RAM took, again) */
static void finish(void) {
    unsigned long t0 = clock_us();
    while (clock_us() - t0 < 3000000UL)
        ;
    vt_screen(0x0800UL);
    asm("sei");
    asm("jmp ($FFFC)");
}

/* what the shell sends, through the terminal, its queries answered: 0
 * when the channel has closed */
static unsigned char pump(void) {
    signed int r;
    unsigned char k, out[12];
    unsigned int i;
    r = ssh_recv(&c, buf, sizeof buf);
    if (r > 0) {
        vt_write(&vt, buf, (unsigned int)r);
        for (i = 0; i < (unsigned int)r; i++) {
            memmove(seen, seen + 1, sizeof seen - 1);
            seen[sizeof seen - 1] = buf[i];
        }
        if ((k = vt_reply(&vt, out)) != 0) ssh_send(&c, out, k);
        return 1;
    }
    if (r < 0 && errno == EAGAIN) {
        net_poll();
        return 1;
    }
    return 0;
}

/* cmd sent, then what comes for ms milliseconds */
static void run(const unsigned char *cmd, unsigned int n, unsigned int ms) {
    unsigned long t0 = clock_us();
    memset(seen, 0, sizeof seen);
    if (n) ssh_send(&c, cmd, n);
    while ((clock_us() - t0) / 1000 < ms)
        if (!pump()) break;
}

#ifndef INTERACTIVE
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
#endif

int main(void) {
#ifndef INTERACTIVE
    static const unsigned char size[] = a"stty size\r";
    static const unsigned char lsc[] = a"ls --color=always -l /etc | head -30\r";
    static const unsigned char vi[] = a"seq 1 60 | sed 's/^/vi line /' > /tmp/x; vi /tmp/x\r";
    static const unsigned char vig[] = a"G";
    static const unsigned char viq[] = a":q\r";
    static const unsigned char bye[] = a"exit\r";
#endif
    struct sockaddr_in a;
    in_addr_t pc;
    far_ptr_t scr;
    signed int s, r;
    scr = far_malloc(2048, BANK5);
    if (!scr.bytes[0]) return 1;
    vt_screen(((unsigned long)scr.bytes[0] << 16) | ((unsigned int)scr.bytes[2] << 8) | scr.bytes[1]);
    vt_init(&vt);
    if (net_init() || net_dhcp()) return 1;
    pc = inet_addr(PC_IP);
    ls = socket(AF_INET, SOCK_DGRAM, 0);
    la.sin_family = AF_INET;
    la.sin_port = htons(6666);
    la.sin_addr.s_addr = pc;
    L("--- SSHTERM_HW");
    E();
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(2222);
    a.sin_addr.s_addr = pc;
    if (connect(s, (struct sockaddr *)&a, sizeof a)) {
        L("TCP CONNECT FAILED");
        E();
        finish();
    }
    r = ssh_connect(&c, s);
    if (!r) r = ssh_auth_password(&c, "tester", "Secret1");
    if (!r) r = ssh_shell(&c, "xterm", vt.w, vt.h);
    L("SHELL ");
    N(r);
    L(" ERRNO ");
    N(r ? errno : 0);
    E();
    if (r) finish();
    net_nonblock(s, 1);
#ifdef INTERACTIVE
    {
        unsigned char key, out[4], n;
        while (pump()) {
            if ((key = input_key()) != 0 && (n = vt_key(&vt, key, out)) != 0) ssh_send(&c, out, n);
        }
    }
#else
    run(0, 0, 1500);
    run(size, sizeof size - 1, 1000);
    found("1. STTY SIZE 25 80", a"25 80");
    r = ssh_window(&c, 100, 30);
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
#endif
    L("EXIT ");
    N(c.exit_status);
    E();
    ssh_close(&c);
    closesocket(s);
    L("--END--");
    E();
    finish();
    return 0;
}
