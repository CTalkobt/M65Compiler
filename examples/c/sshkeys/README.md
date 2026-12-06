# sshkeys — SSH keys on the MEGA65

Two programs on one disk (`sshkeys.d81`):

```
RUN "SSHKEYGEN"
RUN "SSHCOPYID"
```

**sshkeygen** makes an Ed25519 key pair (`<ssh.h>`'s `ssh_key_generate`: 32 bytes from the hardware's random numbers)
and writes it to drive 8 as OpenSSH writes it: the private key (default `id_ed25519`, `-----BEGIN OPENSSH PRIVATE
KEY-----`, no passphrase) and its public line (`id_ed25519.pub`, `ssh-ed25519 AAAA... comment`). A file of that name is
replaced only when you say so. It also shows the public line of a key file already on the disk (made here, or by
`ssh-keygen -t ed25519 -N ''` on a PC and copied as a SEQ file: `disk45 add disk.d81 key.seq ID_ED25519`). Either way it
shows the key's fingerprint as OpenSSH does (`SHA256:...`). The files are ASCII: `disk45 extract` copies them to a PC as
they are, and `ssh -i` takes the private key.

**sshcopyid** puts a public key into a server's `~/.ssh/authorized_keys`, as `ssh-copy-id` does: it asks for the host
(`a.b.c.d[:port]`), the user, the public key's file on drive 8 (default `id_ed25519.pub`) and the password, connects,
shows the server's host key (its SHA-256: compare it with what the server's admin gives you), logs in with the password
and runs ssh-copy-id's commands in a shell (the line added once). After that `examples/c/sshterm` logs in with the
private key.

sshcopyid fits bank 0 as sshterm does: the SSH work areas in BASIC's memory (`SSH_LOW_RAM`), its text on a `<vt100.h>`
screen in bank 5, `$C000`-`$CFFF` as RAM (`<mega65.h>`'s `MEGA65_RAM_C000`), and a reset at the end.

```
make              Build sshkeygen.prg, sshcopyid.prg and sshkeys.d81
make keygen-demo  sshkeygen_demo.prg: no keyboard, makes "demokey" (make test runs it in xemu)
make demo         sshcopyid's demo on a MEGA65 (below)
make clean        Remove build artifacts
```

## Checking them

`make test` runs `sshkeygen_demo.prg` in xemu on an empty disk and has OpenSSH's `ssh-keygen -y` read the private key
it wrote: the public key it works out must be the `.pub` line. sshcopyid is only built there (it needs a network and a
server). `demo.sh` (`make demo`) checks it on a MEGA65: `examples/c/sshterm`'s OpenSSH container (port 2222, user
`tester`, password `Secret1`) with the demo's key line taken out of `authorized_keys`, `sshcopyid_demo.prg` sent with
`etherload -5 -r`, then its results (UDP port 6666): the password login, the line copied, and a second connection logging
in with the key (its seed `$20`...`$3F` compiled in). Needs docker, etherload and a firewall letting TCP 2222 and UDP 6666
in.

More: [doc/examples](../../../doc/examples/README.md#sshkeys).
