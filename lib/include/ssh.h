/* SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-cc45-runtime-exception */
/* ssh.h — an SSH-2 client over a connected TCP socket (#912)
 *
 *   s = socket(AF_INET, SOCK_STREAM, 0);  connect(s, ...);   (port 22)
 *   ssh_t c;
 *   if (ssh_connect(&c, s) == 0) {
 *       ssh_fingerprint(&c, fp);          the host key: trust it or not
 *       if (ssh_auth_password(&c, "user", "secret") == 0 &&
 *           ssh_shell(&c, "vt100", 80, 25) == 0) {
 *           ssh_send(&c, "ls\r", 3);
 *           while ((n = ssh_recv(&c, buf, sizeof buf)) > 0) ...
 *       }
 *       ssh_close(&c);
 *   }
 *   closesocket(s);
 *
 * One set of algorithms (RFC 4253's transport with these):
 *   key exchange   curve25519-sha256 (RFC 8731), OpenSSH's strict key
 *                  exchange (kex-strict-c-v00@openssh.com) when offered
 *   host key       ssh-ed25519 (RFC 8709), the signature verified
 *   cipher         chacha20-poly1305@openssh.com (both ways)
 * <crypto.h> does the work: x25519, ed25519_verify, sha256, chacha20,
 * poly1305. Connecting takes about 5 s on a MEGA65 (two X25519s and an
 * Ed25519 verification).
 *
 * ssh_connect: the version lines, the key exchange, the server's host key
 * and its signature of the exchange hash checked, the keys, then the
 * ssh-userauth service. The host key is not compared with anything: the
 * program decides whether to trust it, by its fingerprint (ssh_fingerprint:
 * SHA-256 of the key's blob, the 32 bytes OpenSSH shows in base64 as
 * "SHA256:...") or c.hostkey, or by a known-hosts file (ssh_known_host,
 * below).
 * ssh_auth_password: the password method (RFC 4252). ssh_shell: a session
 * channel, a pseudo-terminal of the type and size given (no modes), a
 * shell (or ssh_exec / ssh_subsystem: a channel without one, below).
 * ssh_send / ssh_recv: the shell's input and its output (stderr's too); ssh_recv returns 0 once the channel has closed, and with a
 * non-blocking socket (net_nonblock, after ssh_shell) -1 EAGAIN while
 * nothing has come. ssh_close: the channel closed and a disconnect sent.
 *
 * The user name, password and terminal type are cc45's strings, PETSCII:
 * they are sent with their letters as ASCII (unshifted $41-$5A small,
 * shifted $C1-$DA capitals; $61-$7A, ASCII's small letters, as they are).
 * What the shell sends and what ssh_send is given are the bytes as they
 * are (ASCII, a terminal's).
 *
 * Errors: -1 and errno: EPROTO (the server's answer is not the protocol's,
 * it offers none of the algorithms above, a disconnect), EBADMSG (a packet
 * that fails its authentication, a host key signature that does not
 * verify), EMSGSIZE (a packet over SSH_PACKET_MAX; the user name and
 * password together over about 200 characters), EACCES (the password
 * refused), ECONNREFUSED (the channel, the shell or the command refused), ENOTCONN (a
 * call out of order), ENOMEM (no far memory for the buffer), and the
 * socket's errors (ECONNRESET when it closes).
 *
 * The packets that come go into a buffer in far memory, SSH_BUFFER_SIZE
 * bytes: far_malloc'd in bank 5, else 4, from ssh_connect to ssh_close or a
 * failed ssh_connect; the data of the shell stays there until ssh_recv
 * copies it out. In bank 0 the library has about 1.2 KB of BSS, shared by
 * all connections (one call at a time). Library: stdlib_asm/ssh_core.s45
 * (the socket's I/O: ssh_io.s45).
 */
#ifndef _SSH_H
#define _SSH_H

#define SSH_PACKET_MAX 34996            /* the largest packet taken (RFC 4253: 35000 with its length) */
#define SSH_BUFFER_SIZE 35328UL         /* the far buffer: a packet, its tag and 256 bytes */

/* SSH_LOW_RAM; at file scope in one of the program's files: the client's
 * work areas below the program instead of in its BSS, 3.7 KB (with
 * NET_FRAME_SIZE(590), a terminal (<vt100.h>) fits bank 0 beside them):
 *   $0400-$08B2  the client's (1203 bytes: ssh_core.s45)
 *   $08C0-$0C22  X25519's (867: fe25519.s45)
 *   $0C40-$0F2F  Ed25519's (752: ed25519.s45)
 *   $1170-$1332  SHA-512's (451: sha512_core.s45)
 *   $1340-$14F6  SHA-256's (439: sha_core.s45)
 * and the program's base page at $1C00 (after NET_FRAME_SIZE(590)'s frames
 * at $1600). These are BASIC 65's run-time stack, the text screen at $0800
 * and BASIC's variables, so a program with them:
 *   - moves the screen first (vt_screen in <vt100.h>) and then does not
 *     print through the KERNAL (putchar, printf, puts write at $0800, and
 *     the editor's scrolling uses its DMA list at $1400);
 *   - does not return to BASIC: it ends with a reset, or runs until the
 *     machine is switched off. (BASIC's interrupt work, PLAY and the
 *     sprites, is off while a SYS runs: $1104 bit 0.)
 * The program's own stack can be the 8-bit one in page 1 (-fno-stack16). */
#define SSH_LOW_RAM                                                                                  \
    asm(".global ___ssh_ram, ___fe_ram, ___ed_ram, ___s5_ram, ___s2_ram, __zp_page, __zp_page_isr\n" \
        "___ssh_ram = $0400\n___fe_ram = $08C0\n___ed_ram = $0C40\n___s5_ram = $1170\n"             \
        "___s2_ram = $1340\n__zp_page = $1C00\n__zp_page_isr = $1C00\n")


typedef struct {
    signed int s;                       /* the TCP socket */
    unsigned char state;                /* 0 closed, 1 keys, 2 user, 3 channel open */
    unsigned char strict;               /* strict key exchange */
    unsigned long seq_out, seq_in;      /* packet numbers */
    unsigned char k_out[64], k_in[64];  /* chacha20-poly1305's keys (main, length) */
    unsigned char hostkey[32];          /* the server's Ed25519 public key */
    unsigned char session_id[32];
    unsigned long rchan;                /* the server's channel number, */
    unsigned long rwin;                 /*   its window, */
    unsigned int rmax;                  /*   its largest packet */
    unsigned int used;                  /* data taken since our window was last opened */
    unsigned char eof;                  /* the channel's end has come */
    unsigned char reply;                /* a channel request's answer: 1 yes, 2 no */
    signed long exit_status;            /* the shell's, -1 until it has come */
    unsigned char buf[3];               /* the far buffer (far_ptr_t: bank, address) */
    unsigned int rn, rlen;              /* a packet coming: bytes in, its length */
    unsigned char lenb[4];              /*   its length's bytes as they came */
    unsigned int data, left;            /* data come and not yet taken: in the buffer at data */
    unsigned char tty;                  /* the channel has a terminal (ssh_shell) */
    unsigned char ext;                  /* 1: the data waiting is stderr; $40 our EOF sent; $80 stderr kept */
} ssh_t;

__fastcall__ signed int ssh_connect(ssh_t *c, signed int s);
__fastcall__ void ssh_fingerprint(const ssh_t *c, unsigned char fp[32]);
__fastcall__ signed int ssh_auth_password(ssh_t *c, const char *user, const char *password);

/* A known-hosts file (#914): OpenSSH's known_hosts lines, ASCII, in a
 * sequential file on a drive ("host ssh-ed25519 AAAA...", "[host]:port ..."
 * for a port other than 22), so lines copy to and from a PC's. After
 * ssh_connect, ssh_known_host(&c, "KNOWN_HOSTS", 8, "host", 22):
 *   SSH_HOST_KNOWN    a line for the host has the key the server showed
 *   SSH_HOST_NEW      no line for the host (or no file): ask the user (its
 *                     fingerprint), then ssh_known_host_add to keep it
 *   SSH_HOST_CHANGED  lines for the host, none with this key: someone may
 *                     be answering in the server's place; refuse
 *   -1                errno EIO (a drive error)
 * The host is cc45's string (its letters compared as ASCII, without regard
 * to case); several names on a line (comma-separated) are each compared;
 * comments, '@' markers, hashed names ('|1|') and other key types are passed
 * over. ssh_known_host_add appends the host's line (the file made when there
 * is none): 0, or -1 (EIO). The host may also be ASCII. Assembly
 * (ssh_known.s45, about 1.5 KB, linked only when used), with the KERNAL's
 * own calls: logical files 13 and 14, and 15 (the drive's command channel),
 * which it closes at the end unless it was open already, and so the drive's
 * other files: call it with no other file open on the drive. Its buffers
 * are the client's work area, which is free between ssh_* calls. */
#define SSH_HOST_KNOWN   0
#define SSH_HOST_NEW     1
#define SSH_HOST_CHANGED 2
__fastcall__ signed int ssh_known_host(const ssh_t *c, const char *file, unsigned char device, const char *host,
                                     unsigned int port);
__fastcall__ signed int ssh_known_host_add(const ssh_t *c, const char *file, unsigned char device, const char *host,
                                         unsigned int port);
__fastcall__ signed int ssh_shell(ssh_t *c, const char *term, unsigned int cols, unsigned int rows);
/* The terminal's new size after ssh_shell (window-change, RFC 4254 6.7):
 * 0, or -1 (ENOTCONN before the shell, or the socket's error) */
__fastcall__ signed int ssh_window(ssh_t *c, unsigned int cols, unsigned int rows);
__fastcall__ signed int ssh_send(ssh_t *c, const void *buf, unsigned int len);
__fastcall__ signed int ssh_recv(ssh_t *c, void *buf, unsigned int len);
__fastcall__ signed int ssh_close(ssh_t *c);

/* A channel without a terminal (#1126), for programs whose output is a
 * protocol or a file (sftp, scp), in place of ssh_shell after the login:
 *   ssh_exec(&c, "scp -t dir")      a command (an exec request, RFC 4254
 *                                   6.5): no pseudo-terminal, so the bytes
 *                                   are not changed (line ends, echo,
 *                                   control keys)
 *   ssh_subsystem(&c, "sftp")       a subsystem (the same with a subsystem
 *                                   request)
 *   ssh_eof(&c)                     the end of what is sent (CHANNEL_EOF,
 *                                   RFC 4254 5.3): the command sees the end
 *                                   of its input; ssh_send fails after it
 *                                   (ENOTCONN), ssh_recv goes on
 * 0, or -1: ECONNREFUSED (the channel, the command or the subsystem
 * refused: ssh_close then), EMSGSIZE (a command over about 230 characters),
 * ENOTCONN (not logged in, or a channel open already), EPROTO, the socket's.
 * The command and the name are cc45's strings, their letters sent as ASCII
 * as the user name's (above); other bytes as they are. c.exit_status is the
 * command's once it has come (before ssh_recv's 0).
 *
 * Its stderr (#1127): on such a channel ssh_recv gives the command's output
 * only. What comes on stderr is passed over, unless the program takes it
 * with ssh_recv_stderr(&c, buf, len): what has come on stderr, without
 * waiting: its bytes, or 0 when none is waiting. Its first call keeps
 * stderr from then on (call it once after ssh_exec to keep it all): while
 * stderr waits, ssh_recv fails with EAGAIN, so a loop
 *   n = ssh_recv(&c, buf, sizeof buf);
 *   if (n < 0 && errno == EAGAIN) {
 *       m = ssh_recv_stderr(&c, err, sizeof err);   (0: the socket's EAGAIN)
 *       ...
 *   }
 * takes both. (A packet is kept until it is taken: the far buffer holds
 * one.) On ssh_shell's channel stderr comes through ssh_recv, with the rest,
 * as a terminal shows it, and ssh_recv_stderr gives 0. */
__fastcall__ signed int ssh_exec(ssh_t *c, const char *command);
__fastcall__ signed int ssh_subsystem(ssh_t *c, const char *name);
__fastcall__ signed int ssh_eof(ssh_t *c);
__fastcall__ signed int ssh_recv_stderr(ssh_t *c, void *buf, unsigned int len);

/* Logging in with a key (#939, RFC 4252 7): ssh_auth_publickey(&c, user,
 * &key) after ssh_connect, as ssh_auth_password (and after a refused one on
 * the same connection): the request signed with the key (ed25519_sign,
 * about 3 s) and sent at once. 0, or -1: EACCES (the server does not take
 * the key: another method may follow), EMSGSIZE (a user name over 56
 * characters), ENOTCONN, EPROTO, the socket's. The key is an ssh_key_t
 * (below; ssh_key_load reads a file); the server has its public line in
 * ~/.ssh/authorized_keys. stdlib_asm/ssh_pubkey.s45, linked only when used
 * (with ed25519_sign.s45); declared after ssh_key_t. */

/* Ed25519 key pairs in OpenSSH's forms (#938): for logging in with a key
 * and for ssh-keygen / ssh-copy-id's work on the MEGA65.
 *   ssh_key_generate(&k)       a new key: 32 random bytes (crypto_random),
 *                              its public key (ed25519_public, about 3 s)
 *   ssh_key_public_line(out, size, k.pub, comment)
 *                              "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI... comment",
 *                              the line authorized_keys takes: its length, or
 *                              -1 (EMSGSIZE: size below 82 + the comment)
 *   ssh_key_format(out, size, &k, comment)
 *                              the private key file's text, OpenSSH's
 *                              "-----BEGIN OPENSSH PRIVATE KEY-----" form
 *                              (openssh-key-v1, unencrypted: cipher and KDF
 *                              "none"): its length (about 400 + 4/3 of the
 *                              comment), or -1 (EMSGSIZE; EINVAL for a
 *                              comment over 128 characters)
 *   ssh_key_parse(&k, text, len, comment, csize)
 *                              the key from such a text (ssh-keygen -t
 *                              ed25519 -N '''s too; CR LF line ends taken):
 *                              0, or -1 EINVAL (not the format),
 *                              EACCES (the key has a passphrase: below) or
 *                              EOPNOTSUPP (another cipher or key type); the
 *                              key's comment into comment (csize bytes, may
 *                              be NULL). text is cleared after.
 * and on a drive, sequential files of these texts:
 *   ssh_key_save(&k, comment, "id_ed25519", 8)       the private key
 *   ssh_key_save_public(k.pub, comment, "id_ed25519.pub", 8)  its line
 *   ssh_key_load(&k, comment, csize, "id_ed25519", 8)
 *                              0, or -1: EIO (a drive error), ENOENT (no
 *                              such file), ssh_key_parse's errors (the
 *                              file read 64 bytes at a time: any length)
 * Keys with a passphrase (#941), as ssh-keygen writes them by default
 * (cipher aes256-ctr, KDF bcrypt):
 *   ssh_key_parse_pass(&k, text, len, comment, csize, pass)
 *   ssh_key_load_pass(&k, comment, csize, "id_ed25519", 8, pass)
 *                              as ssh_key_parse / ssh_key_load, a key with a
 *                              passphrase decrypted with pass (a key without
 *                              one read as it is): EACCES when pass is
 *                              another (or NULL, ""), EINVAL for one over 128
 *                              characters, ENOMEM (no far memory for
 *                              bcrypt's 4 KB), EOPNOTSUPP (rounds over 65535)
 *   ssh_key_format_pass(out, size, &k, comment, pass, rounds)
 *   ssh_key_save_pass(&k, comment, "id_ed25519", 8, pass, rounds)
 *                              as ssh_key_format / ssh_key_save, the key
 *                              protected by pass (NULL or "": none) with a
 *                              random salt; rounds 0: SSH_KEY_ROUNDS (4).
 *                              The text is about 40 bytes longer.
 * The passphrase is cc45's string, its letters converted as the comment's
 * (ssh-keygen's "secret" is typed secret). Slow by design: bcrypt_pbkdf
 * (crypto.h) takes 2 x rounds hashes of about 6.1 s, so a key takes
 * 12 s a round to read or write: 49 s at 4 rounds, 3.3 minutes at
 * ssh-keygen's 16 (ssh-keygen -a sets it, and ssh-keygen -p -a 4 -f key
 * changes a key's); bcrypt_pbkdf_set_progress(fn) shows the progress. A
 * key with a passphrase is read in two passes over its text (the file read
 * twice). stdlib/ssh_keypass.c, ssh_keyloadp.c, ssh_keywpass.c,
 * ssh_keykdf.c and stdlib_asm/ssh_keydec.s45, with crypto.h's
 * bcrypt_pbkdf, AES-256-CTR and SHA-512 (about 11 KB with Blowfish's
 * 4.2 KB of state, and 4 KB of far memory), linked only when used.
 * File names are written in lower case (cc45's PETSCII: "id_ed25519" is the
 * DOS's ID_ED25519). A file is replaced when it exists ("@0:"). The text is ASCII, so the files
 * copy to and from a PC as they are (disk45 extract / add); the comment is
 * cc45's string, its letters converted as the user name's above. The seed
 * is the secret: the library clears its copies (ssh_key_save's 640-byte
 * buffer, ssh_key_format's, ssh_key_load's 64 bytes). Reading is
 * stdlib_asm/ssh_keyrd.s45 (#1019: the text decoded and checked as it comes,
 * the key's fixed bytes compared, about 1 KB), with stdlib/ssh_keyparse.c,
 * ssh_keyload.c, ssh_keyopen.c (<stdio.h>'s cbm_open_ext, cbm_read): a
 * program that only reads a key does not link the writing (stdlib/ssh_key.c,
 * ssh_keyfile.c, 5.5 KB). */
typedef struct {
    unsigned char seed[32];             /* the private key */
    unsigned char pub[32];              /* its public key */
} ssh_key_t;
__fastcall__ signed int ssh_auth_publickey(ssh_t *c, const char *user, const ssh_key_t *key);
void ssh_key_generate(ssh_key_t *k);
signed int ssh_key_public_line(char *out, unsigned int size, const unsigned char pub[32], const char *comment);
signed int ssh_key_format(char *out, unsigned int size, const ssh_key_t *k, const char *comment);
signed int ssh_key_parse(ssh_key_t *k, char *text, unsigned int len, char *comment, unsigned int csize);
signed int ssh_key_save(const ssh_key_t *k, const char *comment, const char *file, unsigned char device);
signed int ssh_key_save_public(const unsigned char pub[32], const char *comment, const char *file,
                               unsigned char device);
signed int ssh_key_load(ssh_key_t *k, char *comment, unsigned int csize, const char *file, unsigned char device);
#define SSH_KEY_ROUNDS 4                /* ssh_key_format_pass's rounds by default */
signed int ssh_key_parse_pass(ssh_key_t *k, char *text, unsigned int len, char *comment, unsigned int csize,
                              const char *pass);
signed int ssh_key_load_pass(ssh_key_t *k, char *comment, unsigned int csize, const char *file,
                             unsigned char device, const char *pass);
signed int ssh_key_format_pass(char *out, unsigned int size, const ssh_key_t *k, const char *comment,
                               const char *pass, unsigned int rounds);
signed int ssh_key_save_pass(const ssh_key_t *k, const char *comment, const char *file, unsigned char device,
                             const char *pass, unsigned int rounds);

#endif
