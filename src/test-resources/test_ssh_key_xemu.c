/* test_ssh_key_xemu.c — <ssh.h>'s Ed25519 key files (#938), on a D81 with
 * keys ssh-keygen made on a PC (test_xemu.sh puts them there):
 *   PCKEY   test_ssh_key_pc.seq (ssh-keygen -t ed25519 -N '' -C pc@host)
 *   ENCKEY  test_ssh_key_enc.seq (the same with a passphrase)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] PCKEY loads: its seed, public key and comment
 *   [1] its public key line is ssh-keygen's .pub line
 *   [2] ENCKEY: EACCES (a passphrase: test_ssh_keypass_xemu.c, #941); a
 *       missing file ENOENT; a changed text EINVAL
 *   [3] ssh_key_format's text parses back to the key (and its comment); a
 *       comment cut to csize, a text cut short (EINVAL), CR LF line ends
 *   [4] a key saved (MYKEY, MYKEY.PUB) loads back; test_xemu.sh then checks
 *       MYKEY with the PC's ssh-keygen -y against MYKEY.PUB
 *   [5] ssh_key_generate: the public key is ed25519_public's of the seed
 *   [6] $AA sentinel
 */
#include <crypto.h>
#include <errno.h>
#include <ssh.h>
#include <stdio.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static const unsigned char pc_seed[32] = {0xae, 0x72, 0xf7, 0x88, 0x1f, 0x62, 0xd1, 0x2f, 0x2f, 0xb8, 0x52, 0x61, 0x60, 0xf0, 0xcc, 0xf4, 0x3d, 0xbf, 0x0e, 0xdb, 0x0f, 0xc1, 0x32, 0xcc, 0x71, 0x6c, 0x89, 0x3a, 0x64, 0x73, 0xf5, 0x59};
static const unsigned char pc_pub[32] = {0xe6, 0x41, 0x50, 0x66, 0xb8, 0xe2, 0x57, 0xda, 0xbe, 0x8c, 0x81, 0xd8, 0x41, 0xcc, 0x8b, 0xe9, 0xbc, 0x9d, 0xa4, 0xc9, 0x04, 0x12, 0xa5, 0x8c, 0x18, 0x93, 0xb1, 0x9a, 0xe5, 0x67, 0xa1, 0x42};
static const char pc_line[] = a"ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIOZBUGa44lfavoyB2EHMi+m8naTJBBKljBiTsZrlZ6FC pc@host";

static ssh_key_t k, k2;
static char text[1024], comment[40];

int main(void) {
    unsigned char i, r[6];
    signed int n;
    unsigned int j, m;
    for (i = 0; i < 7; i++) OUT[i] = 0;   /* (read back as ROM: r[] keeps them) */

    n = ssh_key_load(&k, comment, sizeof comment, "pckey", 8);
    r[0] = n == 0 && !memcmp(k.seed, pc_seed, 32) && !memcmp(k.pub, pc_pub, 32) && !strcmp(comment, "pc@host");
    if (!r[0]) printf("load %d %d\n", n, errno);

    n = ssh_key_public_line(text, sizeof text, k.pub, "pc@host");
    r[1] = n == sizeof pc_line - 1 && !memcmp(text, pc_line, n) && !text[n];

    r[2] = 1;
    if (ssh_key_load(&k2, 0, 0, "enckey", 8) != -1 || errno != EACCES) r[2] = 0;
    if (ssh_key_load(&k2, 0, 0, "nokey", 8) != -1 || errno != ENOENT) r[2] = 0;
    n = ssh_key_format(text, sizeof text, &k, "x");
    text[60] ^= 2;                                  /* a base64 character */
    if (ssh_key_parse(&k2, text, n, 0, 0) != -1 || errno != EINVAL) r[2] = 0;
    if (ssh_key_public_line(text, 81, k.pub, 0) != -1) r[2] = 0;

    n = ssh_key_format(text, sizeof text, &k, "MEGA65 Key");
    memset(&k2, 0, sizeof k2);
    r[3] = n > 0 && ssh_key_parse(&k2, text, n, comment, sizeof comment) == 0 &&
             !memcmp(&k, &k2, sizeof k) && !strcmp(comment, "MEGA65 Key");
    /* (#1019) the comment cut to its buffer; the text cut short; a CR LF
     * text */
    n = ssh_key_format(text, sizeof text, &k, "MEGA65 Key");
    r[3] = r[3] && ssh_key_parse(&k2, text, n, comment, 5) == 0 && !strcmp(comment, "MEGA");
    n = ssh_key_format(text, sizeof text, &k, "MEGA65 Key");
    r[3] = r[3] && ssh_key_parse(&k2, text, n - 40, comment, sizeof comment) == -1 && errno == EINVAL &&
           !comment[0] && !k2.seed[0] && !memcmp(k2.seed, k2.seed + 1, 31);
    n = ssh_key_format(text, 500, &k, "MEGA65 Key");
    for (j = 0, m = 0; j < (unsigned int)n; j++) {  /* the LFs made CR LF, in text + 500 */
        if (text[j] == 0x0A) text[500 + m++] = 0x0D;
        text[500 + m++] = text[j];
    }
    memset(&k2, 0, sizeof k2);
    r[3] = r[3] && n > 0 && m < 524 && ssh_key_parse(&k2, text + 500, m, comment, sizeof comment) == 0 &&
           !memcmp(&k, &k2, sizeof k);

    memset(&k2, 0, sizeof k2);
    r[4] = ssh_key_save(&k, "mega65@home", "mykey", 8) == 0 &&
             ssh_key_save_public(k.pub, "mega65@home", "mykey.pub", 8) == 0 &&
             ssh_key_save(&k, "mega65@home", "mykey", 8) == 0 &&   /* replaced */
             ssh_key_load(&k2, comment, sizeof comment, "mykey", 8) == 0 && !memcmp(&k, &k2, sizeof k) &&
             !strcmp(comment, "mega65@home");

    ssh_key_generate(&k);
    ed25519_public(k2.pub, k.seed);
    r[5] = !memcmp(k.pub, k2.pub, 32) && memcmp(k.seed, k2.seed, 32);

    for (i = 0; i < 6; i++) OUT[i] = r[i];
    printf("%u %u %u %u %u %u\n", r[0], r[1], r[2], r[3], r[4], r[5]);
    OUT[6] = 0xAA;
    return 0;
}
