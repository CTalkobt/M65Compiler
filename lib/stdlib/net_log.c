/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* net_log.c — <net.h>'s net_log: a line of text to the network, as Linux's
 * netconsole (#855 follow-up)
 *
 * The line formatted (vsnprintf: 120 characters at most), the program's
 * PETSCII turned into ASCII (letters both ways, the rest kept when it is
 * printable ASCII, else '?'), sent as one UDP datagram to net_log_to's
 * address and port: broadcast, port 6666 (netconsole's) at first. A UDP
 * socket is opened for the line and closed after (<net.h> has 4: one kept
 * would leave a listening program none to accept on). `nc -lu 6666` on a
 * PC on the network shows the lines; so does src/test/hw/net_hw_peer.py.
 */

#include <net.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static in_addr_t log_ip = INADDR_BROADCAST;
static unsigned int log_port = 6666;

__fastcall__ void net_log_to(in_addr_t ip, unsigned int port) {
    log_ip = ip;
    log_port = port;
}

signed int net_log(const char *fmt, ...) {
    static char line[122];
    struct sockaddr_in to;
    va_list ap;
    unsigned char i, c;
    signed int n, s;
    va_start(ap, fmt);
    n = vsnprintf(line, 121, fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if (n > 120) n = 120;
    for (i = 0; i < (unsigned char)n; i++) {
        c = (unsigned char)line[i];
        if (c >= 0xC1 && c <= 0xDA) c = (unsigned char)(c - 0x80);       /* PETSCII capitals */
        else if (c >= 0x41 && c <= 0x5A) c = (unsigned char)(c + 0x20);  /* PETSCII small letters */
        else if (c == 0x0D) c = 0x0A;
        else if (c < 0x20 || c > 0x7E) c = '?';
        line[i] = (char)c;
    }
    if (n == 0 || line[n - 1] != 0x0A) line[n++] = 0x0A;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(log_port);
    to.sin_addr.s_addr = log_ip;
    s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    n = sendto(s, line, (unsigned int)n, 0, (struct sockaddr *)&to, sizeof to);
    closesocket(s);
    return n;
}
