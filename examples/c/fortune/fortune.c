/* fortune.c — a small TCP server on the MEGA65: a fortune, then an echo
 *
 *     RUN "FORTUNE"
 *     RUN "FORTUNE" : REM 2323
 *
 * It starts the network (DHCP) and listens on port 23 (or the port given
 * after ":REM"), so that a PC reaches it with
 *
 *     telnet <the MEGA65's address>
 *
 * Each connection is greeted with a fortune; then each line typed comes
 * back, until "quit" (or the client closes). Up to three connections at
 * once (a fourth is told "Busy"): net_select waits for the listening socket (readable when accept
 * has a connection), each connection and the keyboard together. The
 * telnet client's option negotiation (IAC ...) is answered "no" to
 * everything, so it stays in its line-by-line mode. RUN/STOP ends the
 * server.
 *
 * -DDEMO (make demo-prg, run by demo.sh): its address is sent to PC_IP's UDP
 * port 6666 ("FORTUNE a.b.c.d") every 2 s until the first connection, so
 * that the PC knows where to connect.
 */
#include <net.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <conio.h>
#include <time.h>

#ifdef DEMO
#ifndef PC_IP
#define PC_IP "192.168.1.96"
#endif
#endif
/* five sockets: the listener, three connections and one more to tell a
 * fourth "Busy" (its rings 1 KB each way: 10 KB of bank 4) */
NET_SOCKETS(5, 1024);
#define CLIENTS 3
#define IAC 255
#define WILL 251
#define WONT 252
#define DO 253
#define DONT 254
#define SB 250
#define SE 240

/* the fortunes, ASCII (a"...": sent as they are) */
static const char *const fortunes[] = {
    a"The best time to plant a tree was twenty years ago. The second best is now.",
    a"A program without bugs is a program nobody has used yet.",
    a"8 bits were enough for everybody. Then came the 45GS02.",
    a"Measure twice, cut once. Debug forever.",
    a"Today is a good day to save your work.",
    a"There are 10 kinds of people: those who read binary and those who do not.",
    a"The shortest path between two points is under construction.",
    a"A watched download never finishes.",
    a"Every expert was once a beginner who did not give up.",
    a"READY.",
};
#define NFORTUNES (sizeof fortunes / sizeof fortunes[0])

static const char hello[] = a"\r\nHello from a MEGA65! Your fortune:\r\n\r\n  ";
static const char howto[] = a"\r\n\r\nType a line and it comes back; \"quit\" ends.\r\n";
static const char bye[] = a"Bye!\r\n";

typedef struct {
    signed int s;                       /* -1: free */
    unsigned char iac;                  /* the telnet command being read: 0 none, 1 IAC, the verb, 2 SB */
    unsigned char n;                    /* the line's bytes (for "quit") */
    unsigned char line[8];
    struct in_addr from;
} client_t;

static client_t cl[CLIENTS];
static struct in_addr myip;
static unsigned char buf[256], out[512];    /* (out: a 255 doubled) */

static void send_text(signed int s, const char *t) {
    send(s, t, (unsigned int)strlen(t), 0);
}

static void drop(client_t *c) {
    printf("%s: closed\n", inet_ntoa(c->from));
    closesocket(c->s);
    c->s = -1;
}

/* "quit" (any case) as the whole line */
static unsigned char is_quit(const client_t *c) {
    static const char q[] = a"quit";
    unsigned char i;
    if (c->n != 4) return 0;
    for (i = 0; i < 4; i++)
        if ((c->line[i] | 0x20) != (unsigned char)q[i]) return 0;
    return 1;
}

/* what came from a connection: telnet's commands answered and dropped, the
 * rest sent back; 1 when the connection is done */
static unsigned char serve(client_t *c, unsigned int n) {
    unsigned int i, o = 0, r = 0;
    unsigned char b;
    static unsigned char reply[3];
    for (i = 0; i < n; i++) {
        b = buf[i];
        if (c->iac == 1) {                  /* after IAC */
            c->iac = (b >= WILL && b <= DONT) ? b : (b == SB ? 2 : 0);
            if (b == IAC) {                 /* IAC IAC: a 255, sent back as one too */
                out[o++] = IAC;
                out[o++] = IAC;
            }
            continue;
        }
        if (c->iac >= WILL) {               /* the option: refused */
            reply[0] = IAC;
            reply[1] = (c->iac == DO || c->iac == DONT) ? WONT : DONT;
            reply[2] = b;
            if (c->iac == DO || c->iac == WILL) send(c->s, reply, 3, 0);
            c->iac = 0;
            continue;
        }
        if (c->iac == 2) {                  /* a subnegotiation, to IAC SE */
            if (b == IAC) c->iac = 3;
            continue;
        }
        if (c->iac == 3) {
            c->iac = b == SE ? 0 : 2;
            continue;
        }
        if (b == IAC) {
            c->iac = 1;
            continue;
        }
        out[o++] = b;
        if (b == 0x0A) {                    /* a line's end */
            if (is_quit(c)) r = 1;
            c->n = 0;
        } else if (b != 0x0D && b != 0) {
            if (c->n < sizeof c->line) c->line[c->n] = b;
            if (c->n < 255) c->n++;
        }
    }
    if (o) send(c->s, out, o, 0);
    if (r) send_text(c->s, bye);
    return (unsigned char)r;
}

int main(int argc, char **argv) {
    struct sockaddr_in me, from;
    socklen_t fl;
    unsigned int port = 23;
    signed int ls, s, n;
    unsigned char i, k;
    net_pollfd_t fds[CLIENTS + 2];

    putchar(14);                        /* upper and lower case */
    if (argc > 1 && argv[1][0]) port = (unsigned int)atoi(argv[1]);
    if (!port) port = 23;
    printf("fortune: a TCP server on port %u\n", port);
    printf("  RUN \"FORTUNE\" : REM port   to choose another\n");
    printf("  on the PC: telnet <mega65> %u\n\n", port);

    if (net_init()) {
        printf("fortune: no network (net_init: errno %d)\n", errno);
        return 1;
    }
    printf("dhcp...");
    if (net_dhcp()) {
        printf(" no answer (errno %d)\n", errno);
        return 1;
    }
    myip.s_addr = net_info()->ip;
    printf(" %s\n", inet_ntoa(myip));
    srand((unsigned int)clock_us());

    ls = socket(AF_INET, SOCK_STREAM, 0);
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(port);
    if (ls < 0 || bind(ls, (struct sockaddr *)&me, sizeof me) < 0 || listen(ls, 3) < 0) {
        printf("fortune: socket / bind / listen: errno %d\n", errno);
        return 1;
    }
    net_nonblock(ls, 1);
    for (i = 0; i < CLIENTS; i++) cl[i].s = -1;
    printf("listening (RUN/STOP ends)\n");
#ifdef DEMO
    {
        struct sockaddr_in pc;
        signed int us = socket(AF_INET, SOCK_DGRAM, 0);
        static char ann[32];
        unsigned char m;
        memset(&pc, 0, sizeof pc);
        pc.sin_family = AF_INET;
        pc.sin_port = htons(6666);
        pc.sin_addr.s_addr = inet_addr(PC_IP);
        strcpy(ann, "fortune ");          /* (ASCII's capitals: cc45's small letters) */
        strcat(ann, inet_ntoa(myip));
        m = (unsigned char)strlen(ann);
        fds[0].fd = ls;
        fds[0].events = NET_READ;
        do sendto(us, ann, m, 0, (struct sockaddr *)&pc, sizeof pc);
        while (net_select(fds, 1, 100) <= 0);
        closesocket(us);
    }
#endif

    for (;;) {
        fds[0].fd = ls;
        fds[0].events = NET_READ;
        fds[1].fd = NET_KEYBOARD;
        fds[1].events = NET_READ;
        for (i = 0; i < CLIENTS; i++) {
            fds[i + 2].fd = cl[i].s;        /* (-1: passed over) */
            fds[i + 2].events = NET_READ;
        }
        if (net_select(fds, CLIENTS + 2, NET_FOREVER) <= 0) continue;

        if (fds[1].revents & NET_READ) {
            k = (unsigned char)cgetc();
            if (k == 3) break;              /* RUN/STOP */
        }
        if (fds[0].revents & NET_READ) {
            fl = sizeof from;
            s = accept(ls, (struct sockaddr *)&from, &fl);
            if (s >= 0) {
                for (i = 0; i < CLIENTS && cl[i].s >= 0; i++)
                    ;
                if (i == CLIENTS) {
                    send_text(s, a"Busy, try again later.\r\n");
                    closesocket(s);
                } else {
                    cl[i].s = s;
                    cl[i].iac = 0;
                    cl[i].n = 0;
                    cl[i].from = from.sin_addr;
                    net_nonblock(s, 1);
                    printf("%s: connected\n", inet_ntoa(from.sin_addr));
                    send_text(s, hello);
                    send_text(s, fortunes[rand() % NFORTUNES]);
                    send_text(s, howto);
                }
            }
        }
        for (i = 0; i < CLIENTS; i++) {
            if (cl[i].s < 0 || !(fds[i + 2].revents & (NET_READ | NET_ERROR))) continue;
            n = recv(cl[i].s, buf, sizeof buf, 0);
            if (n > 0) {
                if (serve(&cl[i], (unsigned int)n)) drop(&cl[i]);
            } else if (n == 0 || errno != EAGAIN) {
                drop(&cl[i]);
            }
        }
    }
    for (i = 0; i < CLIENTS; i++)
        if (cl[i].s >= 0) closesocket(cl[i].s);
    closesocket(ls);
    printf("bye\n");
    return 0;
}
