# chat

UDP messages between the MEGA65 and a PC (or another MEGA65) over the Ethernet port (`<net.h>`). The peer and the
port (6000 unless given) come from the BASIC line, after `:REM` (in `main`'s `argc` / `argv`):

```
RUN "CHAT" : REM 192.168.1.96
RUN "CHAT" : REM 192.168.1.96, 7000
```

It starts the network (DHCP), looks the name up (DNS), binds a UDP socket to the port and serves the keyboard and the
network in one loop: `net_select` waits for the socket and `NET_KEYBOARD` together. A line typed goes to the peer as a
datagram when RETURN is pressed; each datagram that comes is shown with its sender above the line being typed. The
text is ASCII on the wire (the keyboard's PETSCII letters converted). RUN/STOP ends it. On the PC:

```
nc -u -p 6000 <the MEGA65's address> 6000
```

```
make              Build chat.prg and chat.d81
make demo         The unattended check on a MEGA65 (demo.sh; etherload, UDP port 6000 open on the PC)
make clean        Remove build artifacts
```

Without a disk: send it with `etherload -r chat.prg` and type `RUN : REM 192.168.1.96`.

More: [doc/examples](../../../doc/examples/README.md#chat).
