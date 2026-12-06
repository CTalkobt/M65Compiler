# sshterm

An SSH terminal on the MEGA65: `<ssh.h>` (SSH-2, curve25519, ed25519, chacha20-poly1305) and `<vt100.h>` (an xterm of
80 x 25) in one program in bank 0, no overlays.

```
RUN "SSHTERM"
```

It asks for the host (`a.b.c.d`, with `:port` after it if not 22), the user and a private key's file on drive 8
(RETURN: none), starts the network (DHCP), connects, shows the server's host key (its SHA-256 in hex: compare with
`ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub -E sha256` on the server), logs in and opens a shell. The key is an
Ed25519 key without a passphrase in OpenSSH's file format: `ssh-keygen -t ed25519 -N ''` on a PC, copied to the disk
as a SEQ file (`cp ~/.ssh/id_ed25519 key.seq; disk45 add sshterm.d81 key.seq ID_ED25519`), with its `.pub` line in the server's `~/.ssh/authorized_keys`.
Without a key, or when the server refuses it, it asks for the password (not shown). The cursor keys,
F1-F4, RUN/STOP (Ctrl-C) and CTRL+letter go to the shell; vi, less, top and colours work. When the shell ends the program
resets the MEGA65.

To fit bank 0 it takes memory BASIC would otherwise use (`SSH_LOW_RAM`; the screen moved to bank 5 with `vt_screen`;
its buffers at `$1AA0` and `$1D00`; `$C000`-`$CFFF` as RAM with `<mega65.h>`'s `MEGA65_RAM_C000`), so it never returns to BASIC: it resets the machine at the end, or after an error
and a key. Host names are not looked up (DNS would not fit beside the terminal): give the address.

```
make              Build sshterm.prg and sshterm.d81
make demo         The demo on a MEGA65 (below)
make clean        Remove build artifacts
```

## The demo (checking it on a MEGA65)

`make test` only builds this example: it needs a network and an SSH server, which xemu does not give it. To check it on
real hardware, `demo.sh` (`make demo`) runs it unattended:

1. OpenSSH in a container on the PC (this directory's `Dockerfile`, port 2222, user `tester`, password `Secret1`, and
   a test key in `authorized_keys`: its seed `$40`...`$5F` is compiled into the demo),
   started unless something already listens on port 2222;
2. `sshterm_demo.prg` (`-DDEMO`) built with the PC's address (`./demo.sh a.b.c.d`, else the default route's);
3. sent with mega65-tools' `etherload -5 -r`;
4. its results (UDP port 6666) shown and checked: the key login (about 3 s), `stty size` 25 80, then 30 100 after `ssh_window`, the `ls --color`
   and vi screens as the terminal shows them, the shell's exit status 0. Exit status 0 when everything passed.

Needs docker, etherload and a firewall letting TCP 2222 and UDP 6666 in.

More: [doc/examples](../../../doc/examples/README.md#sshterm).
