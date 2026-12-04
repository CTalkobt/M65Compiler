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
 * shell. ssh_send / ssh_recv: the shell's input and its output (stderr's
 * too); ssh_recv returns 0 once the channel has closed, and with a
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
 * refused), ECONNREFUSED (the channel or the shell refused), ENOTCONN (a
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
 *   $0400-$08B0  the client's (1201 bytes: ssh_core.s45)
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

#endif
