# Networking with `<net.h>`

The MEGA65 has an Ethernet port, and the library has a TCP/IP stack for it: `<net.h>`, with the socket calls
you know from POSIX (`socket`, `bind`, `listen`, `accept`, `connect`, `send`, `recv`, `sendto`, `recvfrom`),
DHCP, DNS, ARP, ICMP and a `poll()`-like `net_select`. This page builds an **echo server**, first for one client,
then for several at once and for UDP as well. Then it builds a client, and covers the memory the stack uses
and where to go next. A C64 Ultimate has `<net.h>`'s sockets too, over the Ultimate's own TCP/IP (section 8). The build commands are run as written by `make test` (`src/test/test_guides.py`).

The reference is `lib/include/net.h` (every call and its errors) and `net.h` in
[stdlib.md](../architecture/stdlib.md#12-other-library-backed-headers) (how the stack works).
[getting-started-c.md](getting-started-c.md) covers the first steps with cc45.

## 1. What you need

- **A MEGA65 with a network cable** to a network with a DHCP server (a home router).
- **A way to send it programs**: mega65-tools' `etherload` over the same cable, through
  [deploy45](../bin/deploy45.md), or a disk image on its SD card.
- **A PC on the same network** to talk to it, with `nc` (netcat).

xemu emulates the Ethernet controller, but exchanges frames only with a TAP device (`-ethertap`, set up as
root). Run without one, `net_dhcp` finds no server, so these programs are run on a MEGA65. The library's own
tests run the stack in xemu on a simulated network instead (`src/test-resources/tcp_sim.h`).

## 2. A TCP echo server

An echo server (RFC 862, port 7) sends back everything it receives. `echo1.c` serves one client at a time:

<!-- guide: file echo1.c -->
```c
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define PORT 7                          /* the echo protocol's port (RFC 862) */

static unsigned char buf[256];

int main(void)
{
    struct sockaddr_in a;
    struct in_addr me;
    socklen_t len;
    signed int l, c, n;

    putchar(14);                        /* upper and lower case */
    if (net_init() || net_dhcp()) {
        printf("no network: %s\n", strerror(errno));
        return 1;
    }
    me.s_addr = net_info()->ip;
    printf("echo server at %s, port %u\n", inet_ntoa(me), PORT);

    l = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);            /* sin_addr INADDR_ANY: our address */
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1)) {
        printf("listen: %s\n", strerror(errno));
        return 1;
    }
    net_timeout(0);                     /* blocking calls wait for ever */

    for (;;) {
        len = sizeof a;
        c = accept(l, (struct sockaddr *)&a, &len);
        if (c < 0) continue;
        printf("%s connected\n", inet_ntoa(a.sin_addr));
        while ((n = recv(c, buf, sizeof buf, 0)) > 0)
            send(c, buf, n, 0);
        closesocket(c);
        printf("closed\n");
    }
}
```

Step by step:

- **`net_init()`** resets the controller and waits for the PHY's link (up to about 4 s). **`net_dhcp()`** gets an
  address, a mask, the gateway and a DNS server from the network. A fixed configuration is
  `net_config(ip, mask, gateway, dns)` instead. Both return 0, or -1 with `errno` set (`strerror` knows the
  network's codes).
- **`net_info()`** holds what DHCP gave. Addresses (`in_addr_t`) and ports (`sin_port`) are in network byte
  order, as in POSIX: `htons(7)`, `inet_addr("192.168.1.1")`, `inet_ntoa`.
- **`socket(AF_INET, SOCK_STREAM, 0)`**, **`bind`** to port 7 (`sin_addr` left 0: `INADDR_ANY`) and
  **`listen`**: the socket now takes connections. The backlog is 1 to 3, the connections not yet accepted.
- **`accept`** gives each connection as a new socket, and the client's address. **`recv`** returns what has
  come, 0 when the client has closed its side. **`send`** queues data to go out. **`closesocket`** (not
  `close`, which is for files) sends our FIN.
- **`net_timeout(0)`**: a blocking call (`accept`, `recv`, `connect`, `net_dhcp`, `gethostbyname`) waits at
  most `net_timeout` frames, 5 seconds at first, then fails with `ETIMEDOUT`. 0 means it waits for ever.

There is no background task and, by default, no interrupt: the stack runs when the program calls it. A
blocking call runs it while it waits; otherwise call `net_poll()` often (every frame is enough). It takes the
frames waiting, answers ARP and pings, moves TCP's data and renews the DHCP lease.

Build it:

<!-- guide: run -->
```console
$ cc45 -O2 echo1.c -o echo1.prg
$ deploy45 --dry-run m65ether echo1.prg
etherload -5 -r echo1.prg
```

The second command shows what deploy45 runs. Without `--dry-run` it sends the program to the MEGA65, resets it to
MEGA65 mode and starts it. The MEGA65 must be waiting for it, with its Ethernet loader started (see
[deploy45.md](../bin/deploy45.md#mega65-over-ethernet-m65ether) and the MEGA65 Book's chapter on data transfer):

```console
$ deploy45 m65ether echo1.prg
```

The MEGA65's screen shows its address after a few seconds:

```
echo server at 192.168.1.50, port 7
```

On the PC, connect to it and type. Each line comes back:

```console
$ nc 192.168.1.50 7
hello
hello
```

Ctrl-C ends `nc`; the MEGA65 prints `closed` and waits for the next client. A second `nc` started while the
first is connected waits: `echo1.c` reads one connection until it closes.

## 3. Several clients at once, and UDP: `net_select`

`net_select` waits on several sockets at once, as `poll()` does. Each `net_pollfd_t` entry has a socket, what
to wait for (`NET_READ`, `NET_WRITE`) and, after the call, `revents`: what is ready. A listening socket is
readable when `accept` has a connection waiting, a TCP socket when `recv` would not wait (data, the client's
FIN, an error), a UDP socket when a datagram has come. The entry `NET_KEYBOARD` is readable while a key is
waiting, so a key can stop the server. Entries with any other negative `fd` are passed over, which makes free
places in the table.

`echo.c` serves up to four TCP clients and answers UDP on the same port:

<!-- guide: file echo.c -->
```c
#define NET_MAX_SOCKETS 6               /* the listener, the UDP socket, 4 clients */
#define NET_SOCK_BUF    1024
#include <net.h>
#include <input.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>

NET_SOCKETS(NET_MAX_SOCKETS, NET_SOCK_BUF);

#define PORT    7
#define FIRST   3                       /* fds[0] keyboard, fds[1] TCP listener, fds[2] UDP */
#define ENTRIES (NET_MAX_SOCKETS + 1)

static net_pollfd_t fds[ENTRIES];
static unsigned char buf[512];

static signed int open_socket(signed int type)
{
    struct sockaddr_in a;
    signed int s = socket(AF_INET, type, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a)) return -1;
    if (type == SOCK_STREAM && listen(s, 3)) return -1;
    return s;
}

static void new_client(void)
{
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    unsigned char i;
    signed int c = accept(fds[1].fd, (struct sockaddr *)&from, &len);
    if (c < 0) return;
    for (i = FIRST; i < ENTRIES; i++) {
        if (fds[i].fd < 0) {
            fds[i].fd = c;
            fds[i].events = NET_READ;
            printf("%s:%u connected\n", inet_ntoa(from.sin_addr), ntohs(from.sin_port));
            return;
        }
    }
    closesocket(c);                     /* (no entry free) */
}

static void echo_udp(void)
{
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    signed int n = recvfrom(fds[2].fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &len);
    if (n >= 0) sendto(fds[2].fd, buf, n, 0, (struct sockaddr *)&from, len);
}

static void echo_tcp(net_pollfd_t *e)
{
    signed int n = recv(e->fd, buf, sizeof buf, 0);
    if (n > 0 && send(e->fd, buf, n, 0) == n) return;
    closesocket(e->fd);                 /* 0: the client closed; -1: an error */
    e->fd = -1;
    printf("closed\n");
}

int main(void)
{
    struct in_addr me;
    unsigned char i;
    clock_t t;

    putchar(14);
    if (net_init() || net_dhcp()) {
        printf("no network: %s\n", strerror(errno));
        return 1;
    }
    fds[0].fd = NET_KEYBOARD;
    fds[1].fd = open_socket(SOCK_STREAM);
    fds[2].fd = open_socket(SOCK_DGRAM);
    if (fds[1].fd < 0 || fds[2].fd < 0) {
        printf("socket: %s\n", strerror(errno));
        return 1;
    }
    for (i = 0; i < ENTRIES; i++) {
        fds[i].events = NET_READ;
        if (i >= FIRST) fds[i].fd = -1;   /* free: net_select passes it over */
    }
    me.s_addr = net_info()->ip;
    printf("echo server at %s, port %u (a key stops it)\n", inet_ntoa(me), PORT);

    while (!(fds[0].revents & NET_READ)) {
        net_select(fds, ENTRIES, NET_FOREVER);
        if (fds[1].revents) new_client();
        if (fds[2].revents) echo_udp();
        for (i = FIRST; i < ENTRIES; i++)
            if (fds[i].fd >= 0 && fds[i].revents) echo_tcp(&fds[i]);
    }
    input_key();                        /* (the key that stopped it) */

    for (i = 1; i < ENTRIES; i++)
        if (fds[i].fd >= 0) closesocket(fds[i].fd);
    for (t = clock(); clock() - t < 50; )
        net_poll();                     /* a second for the FINs to go */
    return 0;
}
```

- **`NET_SOCKETS(n, buf)`** at file scope chooses the number of sockets (1 to 12; 4 if not given) and the size
  of each one's receive and send rings (512 to 16384 bytes; 1536 if not given). Here there are six: the
  listener, the UDP socket and four clients, each with 1 KB rings. A connection `accept` returns takes a socket
  of its own. `NET_MAX_SOCKETS` and `NET_SOCK_BUF`, defined before `#include <net.h>`, give the same numbers to
  the program's own code.
- **UDP** (`SOCK_DGRAM`): `recvfrom` gives one datagram and its sender, and `sendto` answers it. TCP and UDP
  ports are separate, so both sockets bind port 7.
- After `net_select`, `recv` and `accept` on a ready socket return at once. `send` copies into the socket's
  send ring and waits only when that is full (a client that sends without ever reading).
- A client's FIN or an error makes its socket readable: `recv` returns 0 or -1 and the entry is freed.
- At the end, the sockets are closed and `net_poll` runs for a second (50 frames), so that the FINs are sent
  before the program returns to BASIC.

<!-- guide: run -->
```console
$ cc45 -O2 echo.c -o echo.prg
```

```console
$ deploy45 m65ether echo.prg
```

Now several `nc` sessions can be open at once, in different terminals:

```console
$ nc 192.168.1.50 7
$ nc -u 192.168.1.50 7
```

## 4. A client

`client.c` connects to a server, sends a line and prints what comes back until the server closes:

<!-- guide: file client.c -->
```c
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>

#ifndef SERVER
#define SERVER "192.168.1.96"           /* the PC, unless the BASIC line names one */
#endif
#define PORT 2000

static const char hello[] = a"hello from the MEGA65\n";   /* a"": ASCII */
static unsigned char buf[128];

static char petscii(unsigned char c)    /* an ASCII character for the screen */
{
    if (c >= 0x61 && c <= 0x7A) return (char)(c - 0x20);
    if (c >= 0x41 && c <= 0x5A) return (char)(c + 0x80);
    if (c == 0x0A) return '\n';
    return (char)c;
}

int main(int argc, char **argv)
{
    const char *host = argc > 1 && argv[1][0] ? argv[1] : SERVER;
    struct hostent *h;
    struct sockaddr_in a;
    signed int s, n, i;
    clock_t t;

    putchar(14);
    if (net_init() || net_dhcp()) {
        printf("no network: %s\n", strerror(errno));
        return 1;
    }
    h = gethostbyname(host);            /* a name by DNS, or "a.b.c.d" as it is */
    if (!h) {
        printf("%s: %s\n", host, strerror(errno));
        return 1;
    }
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    memcpy(&a.sin_addr.s_addr, h->h_addr, 4);

    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&a, sizeof a)) {
        printf("connect: %s\n", strerror(errno));
        return 1;
    }
    send(s, hello, sizeof hello - 1, 0);

    net_timeout(0);                     /* recv waits for ever */
    while ((n = recv(s, buf, sizeof buf, 0)) > 0)
        for (i = 0; i < n; i++) putchar(petscii(buf[i]));
    closesocket(s);
    for (t = clock(); clock() - t < 50; )
        net_poll();                     /* a second for our FIN to go */
    printf("closed\n");
    return 0;
}
```

- **`gethostbyname`** asks the DNS server for a name's address (`"www.example.com"`), or takes `"a.b.c.d"` as it
  is. The last answer is kept for its time to live.
- **`connect`** sends the SYN and waits for the handshake: -1 with `ECONNREFUSED` when nothing listens on that
  port, `ETIMEDOUT` when nothing answers.
- **Text is PETSCII**: cc45's string literals are PETSCII unless prefixed or switched (`a"..."` is ASCII,
  as is everything after `#pragma encoding ascii`; see [cc45.md](../bin/cc45.md#string-and-character-encodings)).
  A PC expects ASCII, so `hello` is an ASCII literal, and what comes back is turned into PETSCII for the
  screen. In PETSCII, lower-case letters are `$41`-`$5A` and upper-case ones `$C1`-`$DA` (with `putchar(14)`'s
  character set), and `\n` is `$0D`. An echo server needs none of this: it sends back the bytes it received.
- **The server's address** comes from the BASIC line, `RUN "CLIENT" : REM 192.168.1.96`, through `main`'s
  `argv`. `etherload -r` starts the program without one, so `-DSERVER` sets the default when the program is
  built:

<!-- guide: run -->
```console
$ cc45 -O2 '-DSERVER="192.168.1.96"' client.c -o client.prg
```

On the PC (here 192.168.1.96), listen on port 2000, then send the program:

```console
$ nc -l 2000
hello from the MEGA65
```

What you type into `nc` appears on the MEGA65's screen. Ctrl-C ends `nc`, which closes the connection, and the
program prints `closed`.

## 5. Memory and tuning

- **The sockets' rings** are in bank 4, below `$50000`: `n` × 2 × `buf` bytes, `$4D000`-`$4FFFF` by default.
  `net_init` reserves them from the far heap, so call it before the program uses `far_malloc`. A larger ring
  gives TCP a larger window, and so faster bulk transfers. A program that only pings or asks DNS can use
  `NET_SOCKETS(1, 512)`.
- **The frame buffers**: the frame received is at `$1600`, in memory BASIC 65 leaves to programs, and the frame
  sent is in the program's BSS (1516 bytes). `NET_FRAME_SIZE(590)` puts both at `$1600`, which takes nothing
  from the program. TCP segments are then at most 536 bytes. `NET_FRAMES_AT(n, addr)` and
  `NET_FRAMES_IN_BSS(n)` place them elsewhere.
- **A program busy elsewhere** (drawing, disk I/O) does not call `net_poll`, and the controller holds only a few
  frames. `net_irq(1)` has an interrupt copy each frame into a ring in far memory as it arrives, and
  `net_poll` takes them from there.
- **Not waiting**: `net_nonblock(s, 1)` makes calls on `s` return -1 with `EAGAIN` (a `connect`:
  `EINPROGRESS`) instead of waiting. A game loop can then call `net_poll` and its sockets once a frame.
- **Closed connections** wait 30 s in TIME_WAIT before their socket is free again. When no socket is free,
  `socket` (and a SYN to a listener) take back one of those.
- **Debug output**: `net_log("x=%d", x)` sends a line by UDP to port 6666 (the whole network, or
  `net_log_to(ip, port)`), which `nc -lu 6666` on the PC shows. `net_stats()` counts the frames received,
  sent and dropped.
- **Return values** are `signed int`: plain `int` is unsigned in cc45, so keep results in a `signed int` before
  comparing them with 0.

## 6. More examples

The examples in `examples/mega65/c/` use the same stack. Each has a `Makefile` that builds the program and a disk
with it:

| Example | What it shows |
|---------|---------------|
| [ping](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/ping/ping.c) | `net_ping`: ICMP echo timed in microseconds, as the `ping` command; DNS |
| [traceroute](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/traceroute/traceroute.c) | `net_ping_ttl`: the routers on the way to a host, from their ICMP errors |
| [chat](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/chat/chat.c) | UDP both ways: `sendto` / `recvfrom`, the keyboard and the socket in one loop with `net_select` |
| [fortune](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/fortune/fortune.c) | A TCP server for telnet: `listen` / `accept`, several connections at once with `net_select` |
| [ntptime](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/ntptime/ntptime.c) | `net_sntp`: the time from an NTP server, the RTC set from it (as `ntpdate`), with a time zone |
| [wget](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/wget/wget.c) | `<http.h>`: a page over HTTP or HTTPS, redirects and chunked transfers, saved to a file on the disk |
| [weather](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/weather/weather.c) | `<http.h>`: a line of plain HTTP from wttr.in |
| [https_get](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/https_get/https_get.c) | `<tls.h>`: a TLS 1.3 connection over a TCP socket by hand, and an HTTP request over it |
| [sshterm](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/sshterm/sshterm.c) | `<ssh.h>` and `<vt100.h>`: an SSH terminal, a shell on another machine in 80 x 25; logs in with a key or a password |
| [sshkeys](https://github.com/CTalkobt/m65compiler-examples/blob/main/mega65/c/sshkeys/README.md) | `<ssh.h>`'s keys: an Ed25519 key pair in OpenSSH's files (sshkeygen), a public key into a server's `authorized_keys` (sshcopyid) |

The protocols above TCP have headers of their own: `<http.h>` (an HTTP/1.1 client), `<tls.h>` (a TLS 1.3
client; it does not check the server's certificate), `<ssh.h>` (an SSH-2 client: password or Ed25519 key login, OpenSSH key files) and
`<crypto.h>` (the ciphers and hashes they use). They are described in
[stdlib.md](../architecture/stdlib.md#12-other-library-backed-headers).

## 7. When it does not work

| Symptom | Cause |
|---------|-------|
| `no network: ...` at the start, in xemu | xemu has no TAP device: run it on a MEGA65 |
| `net_dhcp` fails with `ETIMEDOUT` | No cable, no link yet, or no DHCP server: `net_link()` says whether the PHY has a link; `net_config` sets an address by hand |
| `connect` fails with `ECONNREFUSED` | Nothing listens on that port (or a firewall refuses it) |
| The PC cannot reach the MEGA65 | They are on different networks, or the PC's firewall drops the answers; `ping` the MEGA65's address first (`net_poll` answers pings) |
| `socket` fails with `EMFILE` | Every socket is in use, counting connections from `accept`: more with `NET_SOCKETS` |
| Letters swapped or odd characters | ASCII text shown as PETSCII, or the other way round (section 4) |
| Frames lost while the program is busy | Call `net_poll` more often, or `net_irq(1)` |

## 8. On a C64 Ultimate

`cc45 --target=c64` links a `<net.h>` for a C64 Ultimate (or an Ultimate 64) that runs no stack on the C64: the
Ultimate does TCP/IP, through its Command Interface's network target (the menu's "Command Interface" on; see
[getting-started-c64.md](getting-started-c64.md#4-the-c64s-hardware)). `net_init` fails with `EIO` without the
interface; `net_dhcp` returns 0 once the Ultimate has an address (its menu sets DHCP or a fixed one);
`net_info`, `net_config`, `socket`, `connect`, `send`, `recv` (up to 240 bytes a call), `sendto` / `recvfrom`
(a UDP socket talks to one peer), `closesocket`, `net_nonblock` and `net_timeout` work as above. There are 4
sockets; `bind`, `listen` and `accept` fail with `EOPNOTSUPP`, so no servers. `net_connect_host` connects by
name, the Ultimate resolving it (there is no `gethostbyname`, DNS, ping, `net_select` or IPv6). `<http.h>`'s
`http_get` works over it (`http://` only).

<!-- guide: file u64get.c -->
```c
#include <net.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

static const char req[] = a"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n";
static unsigned char buf[240];

int main(void)
{
    signed int s, n;

    if (net_init() || net_dhcp()) {
        printf("no network: %s\n", strerror(errno));
        return 1;
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || net_connect_host(s, a"example.com", 80)) {
        printf("connect: %s\n", strerror(errno));
        return 1;
    }
    send(s, req, sizeof req - 1, 0);
    while ((n = recv(s, buf, sizeof buf, 0)) > 0)
        printf("%d bytes\n", n);
    closesocket(s);
    return 0;
}
```

<!-- guide: run -->
```console
$ cc45 --target=c64 -O2 u64get.c -o u64get.prg
```

`deploy45 u64 -i HOST u64get.prg` sends it to the Ultimate and runs it ([deploy45.md](../bin/deploy45.md#ultimate-64-u64)).
