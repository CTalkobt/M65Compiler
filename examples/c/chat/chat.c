/* chat.c — UDP messages between the MEGA65 and a PC (or another MEGA65)
 *
 *     RUN "CHAT" : REM 192.168.1.96
 *     RUN "CHAT" : REM 192.168.1.96, 7000
 *
 * The peer (a name or a.b.c.d) and the port (6000 if not given) come from
 * the BASIC line, after ":REM" (main's argc / argv). It starts the network
 * (DHCP), looks the name up (DNS), binds a UDP socket to the port and then
 * serves the keyboard and the network in one loop: net_select waits for
 * either (NET_KEYBOARD beside the socket). A line typed (RETURN) goes to the
 * peer as one datagram, ending in a line feed; each datagram that comes is
 * shown with its sender, the line being typed shown again under it. On the
 * PC:
 *
 *     nc -u -p 6000 <the MEGA65's address> 6000
 *
 * The text goes as ASCII both ways (the keyboard's PETSCII letters turned
 * into ASCII's, and back). DEL takes a character off the line; RUN/STOP
 * ends the program.
 *
 * -DDEMO (make demo-prg, run by demo.sh): no BASIC line and no keyboard;
 * the peer is PC_IP. It sends "hello from the MEGA65" every 2 s until a
 * datagram comes, answers each one with "echo: " and its text, and ends
 * after "bye".
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <conio.h>

#define LINE 76                         /* the longest line typed */

static signed int s;
static struct sockaddr_in peer;
static char line[LINE + 2];
static unsigned char len;
static unsigned char buf[512];

/* PETSCII (the lower-case set) <-> ASCII: the letters' cases swap places */
static unsigned char to_ascii(unsigned char c) {
    if (c >= 0x41 && c <= 0x5A) return (unsigned char)(c + 0x20);
    if (c >= 0xC1 && c <= 0xDA) return (unsigned char)(c - 0x80);
    return c;
}

static unsigned char to_petscii(unsigned char c) {
    if (c == 0x09) return ' ';
    if (c >= 0x61 && c <= 0x7A) return (unsigned char)(c - 0x20);
    if (c >= 0x41 && c <= 0x5A) return (unsigned char)(c + 0x80);
    if (c < 0x20 || c >= 0x7F) return '.';
    return c;
}

static const char *addr_text(in_addr_t a) {
    struct in_addr ia;
    ia.s_addr = a;
    return inet_ntoa(ia);
}

/* the line being typed, after its prompt */
static void prompt(void) {
    line[len] = 0;
    printf("> %s", line);
}

/* the prompt line taken off the screen (DEL back to its start) */
static void unprompt(void) {
    unsigned char i;
    for (i = 0; i < len + 2; i++) putchar(20);
}

/* a datagram that came, in place of the prompt line: its sender and text
 * (the line feed at its end left out), then the prompt again */
static void show(unsigned int n, const struct sockaddr_in *from) {
    unsigned int i;
    unprompt();
    printf("%s: ", addr_text(from->sin_addr.s_addr));
    for (i = 0; i < n; i++) {
        if ((buf[i] == 0x0A || buf[i] == 0x0D) && i + 1 >= n) break;
        putchar(buf[i] == 0x0A ? '\n' : to_petscii(buf[i]));
    }
    putchar('\n');
    prompt();
}

static void send_line(void) {
    unsigned char i;
    for (i = 0; i < len; i++) buf[i] = to_ascii((unsigned char)line[i]);
    buf[len] = 0x0A;
    putchar('\n');
    if (sendto(s, buf, len + 1, 0, (struct sockaddr *)&peer, sizeof peer) < 0)
        printf("(not sent: errno %d)\n", errno);
    len = 0;
    prompt();
}

#ifdef DEMO
#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
static char *demo_argv[] = {"CHAT", PC_IP};

/* a line sent as if typed (cc45's string: PETSCII) */
static void type_line(const char *t) {
    len = 0;
    while (*t && len < LINE) line[len++] = *t++;
    line[len] = 0;
    printf("%s", line);
    send_line();
}
#endif

static void key(unsigned char k) {
    if (k == 13) {
        send_line();
    } else if (k == 20) {               /* DEL */
        if (len) {
            len--;
            putchar(20);
        }
    } else if (((k >= 0x20 && k < 0x80) || (k >= 0xC1 && k <= 0xDA)) && len < LINE) {
        line[len++] = (char)k;
        putchar(k);
    }
}

int main(int argc, char **argv) {
    struct hostent *h;
    struct sockaddr_in me, from;
    socklen_t fl;
    unsigned int port;
    signed int n;
    net_pollfd_t fds[2];

    putchar(14);                        /* upper and lower case */
#ifdef DEMO
    argc = 2;
    argv = demo_argv;
#endif
    if (argc < 2 || !argv[1][0]) {
        printf("usage: RUN \"CHAT\" : REM host [, port]\n");
        printf("  e.g. RUN \"CHAT\" : REM 192.168.1.96\n");
        printf("  and on the PC: nc -u -p 6000 <mega65> 6000\n");
        return 1;
    }
    port = argc > 2 ? (unsigned int)atoi(argv[2]) : 6000;
    if (!port) port = 6000;

    if (net_init()) {
        printf("chat: no network (net_init: errno %d)\n", errno);
        return 1;
    }
    printf("dhcp...");
    if (net_dhcp()) {
        printf(" no answer (errno %d)\n", errno);
        return 1;
    }
    printf(" %s\n", addr_text(net_info()->ip));
    h = gethostbyname(argv[1]);
    if (!h) {
        printf("chat: %s: unknown host (errno %d)\n", argv[1], errno);
        return 1;
    }
    memset(&peer, 0, sizeof peer);
    peer.sin_family = AF_INET;
    peer.sin_port = htons(port);
    memcpy(&peer.sin_addr.s_addr, h->h_addr_list[0], 4);

    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(port);
    if (s < 0 || bind(s, (struct sockaddr *)&me, sizeof me) < 0) {
        printf("chat: socket / bind: errno %d\n", errno);
        return 1;
    }
    net_nonblock(s, 1);
    printf("chatting with %s, port %u (RUN/STOP ends)\n", addr_text(peer.sin_addr.s_addr), port);
    printf("on the PC: nc -u -p %u %s %u\n\n", port, addr_text(net_info()->ip), port);
    prompt();
#ifdef DEMO
    {
        unsigned char got = 0;
        for (;;) {
            fds[0].fd = s;
            fds[0].events = NET_READ;
            if (net_select(fds, 1, 100) <= 0) {     /* 2 s at 50 Hz */
                if (!got) type_line("hello from the MEGA65");
                continue;
            }
            fl = sizeof from;
            n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n <= 0) continue;
            got = 1;
            show((unsigned int)n, &from);
            {
                unsigned char i, m = (unsigned char)(n > (signed int)(LINE - 6) ? (signed int)(LINE - 6) : n);
                static const char ec[] = "echo: ";
                len = 0;
                for (i = 0; ec[i]; i++) line[len++] = ec[i];
                for (i = 0; i < m && buf[i] != 0x0A; i++) line[len++] = (char)to_petscii(buf[i]);
                line[len] = 0;
                printf("%s", line);
                send_line();
                if (m >= 3 && buf[0] == 0x62 && buf[1] == 0x79 && buf[2] == 0x65) break;   /* "bye" */
            }
        }
    }
#else
    for (;;) {
        fds[0].fd = s;
        fds[0].events = NET_READ;
        fds[1].fd = NET_KEYBOARD;
        fds[1].events = NET_READ;
        if (net_select(fds, 2, NET_FOREVER) <= 0) continue;
        if (fds[0].revents & NET_READ) {
            fl = sizeof from;
            n = recvfrom(s, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (n >= 0) show((unsigned int)n, &from);
        }
        if (fds[1].revents & NET_READ) {
            unsigned char k = (unsigned char)cgetc();
            if (k == 3) break;          /* RUN/STOP */
            key(k);
        }
    }
#endif
    closesocket(s);
    printf("\nbye\n");
    return 0;
}
