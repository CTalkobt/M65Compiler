/* test_ssh_keypass_xemu.c — <ssh.h>'s keys with a passphrase (#941), on a
 * D81 test_xemu.sh makes: PCKEYP, test_ssh_keypass_pc.seq (ssh-keygen -t
 * ed25519 -a 1 -N secret -C pass@pc); the program writes MYKEYP (rounds 1,
 * passphrase "megasecret"), which test_xemu.sh then reads with the PC's
 * ssh-keygen -y -P megasecret.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] ssh_key_parse_pass of ssh-keygen's text: seed, public key, comment;
 *       progress called after each of its 2 hashes
 *   [1] the same text: another passphrase EACCES (seed cleared, comment
 *       ""), NULL EACCES, ssh_key_parse EACCES
 *   [2] ssh_key_format_pass (rounds 1) parses back with the passphrase;
 *       ssh_key_parse EACCES; rounds 0 writes SSH_KEY_ROUNDS; an
 *       unencrypted text read by ssh_key_parse_pass as it is; NULL pass:
 *       ssh_key_format's text; a size too small EMSGSIZE (before the KDF)
 *   [3] ssh_key_load_pass of PCKEYP; ssh_key_save_pass (MYKEYP) loads back
 *   [4] $AA sentinel
 */
#include <crypto.h>
#include <errno.h>
#include <ssh.h>
#include <stdio.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static const unsigned char pc_seed[32] = {0xa1, 0xdf, 0x8e, 0xaf, 0xee, 0xa9, 0x22, 0xd7, 0x4c, 0xdc, 0x3d, 0x51, 0xd2, 0x67, 0xb5, 0xf1, 0x76, 0xf3, 0x9d, 0x06, 0x42, 0xdc, 0x0c, 0x09, 0xb1, 0x71, 0xff, 0x95, 0xab, 0x95, 0x88, 0xdb};
static const unsigned char pc_pub[32] = {0xee, 0xb4, 0x44, 0xd3, 0x73, 0x2d, 0x74, 0xc8, 0xd6, 0x56, 0x68, 0x30, 0xd0, 0x7a, 0x35, 0x2f, 0xfa, 0x80, 0xf4, 0x8a, 0x7b, 0x72, 0x55, 0xde, 0xeb, 0xf1, 0xaa, 0xdd, 0x11, 0x3b, 0x1f, 0x8f};
static const char pc_text[] =
    a"-----BEGIN OPENSSH PRIVATE KEY----- "
    a"b3BlbnNzaC1rZXktdjEAAAAACmFlczI1Ni1jdHIAAAAGYmNyeXB0AAAAGAAAABBfklq10M "
    a"/sO+M2kFrgzfSDAAAAAQAAAAEAAAAzAAAAC3NzaC1lZDI1NTE5AAAAIO60RNNzLXTI1lZo "
    a"MNB6NS/6gPSKe3JV3uvxqt0ROx+PAAAAkHNU+OAB5AivE9vbXyTMCi1h+zl0Jza2eUmpB3 "
    a"r0gB0zk9mnW37M61PDSeFH9sRGEAFR7aGKzlT2i4+DFm4VlQG3heO0j7AoV3NatDQvpoev "
    a"opNQptbBaqcJ0/ZCnFq0rIGWO9jE5DpV2XI+jOo3RdRkES9J1N3dggg+MUXsQUy3NZg3dT "
    a"fuveSQ7xe6rbAwPQ== "
    a"-----END OPENSSH PRIVATE KEY----- ";

static ssh_key_t k, k2;
static char text[700], comment[40];
static unsigned int calls, total;

static void progress(unsigned int done, unsigned int all) {
    if (done == ++calls) total = all;
}

static unsigned int load_pc(void) {
    memcpy(text, pc_text, sizeof pc_text);
    return sizeof pc_text - 1;
}

static unsigned char cleared(void) {
    return !k2.seed[0] && !memcmp(k2.seed, k2.seed + 1, 31);
}

int main(void) {
    unsigned char i, r[4];
    signed int n;
    for (i = 0; i < 5; i++) OUT[i] = 0;

    bcrypt_pbkdf_set_progress(progress);
    n = ssh_key_parse_pass(&k, text, load_pc(), comment, sizeof comment, "secret");
    bcrypt_pbkdf_set_progress(0);
    r[0] = n == 0 && !memcmp(k.seed, pc_seed, 32) && !memcmp(k.pub, pc_pub, 32) && !strcmp(comment, "pass@pc") &&
           calls == 2 && total == 2;
    if (!r[0]) printf("parse %d %d %u\n", n, errno, calls);

    memset(&k2, 0x55, sizeof k2);
    r[1] = ssh_key_parse_pass(&k2, text, load_pc(), comment, sizeof comment, "secrets") == -1 && errno == EACCES &&
           cleared() && !comment[0];
    r[1] = r[1] && ssh_key_parse_pass(&k2, text, load_pc(), 0, 0, 0) == -1 && errno == EACCES;
    r[1] = r[1] && ssh_key_parse(&k2, text, load_pc(), 0, 0) == -1 && errno == EACCES;

    n = ssh_key_format_pass(text, sizeof text, &k, "MEGA65 Key", "megasecret", 1);
    memset(&k2, 0, sizeof k2);
    r[2] = n > 0 && ssh_key_parse_pass(&k2, text, n, comment, sizeof comment, "megasecret") == 0 &&
           !memcmp(&k, &k2, sizeof k) && !strcmp(comment, "MEGA65 Key");
    n = ssh_key_format_pass(text, sizeof text, &k, "x", "megasecret", 1);
    r[2] = r[2] && n > 0 && ssh_key_parse(&k2, text, n, 0, 0) == -1 && errno == EACCES;
    n = ssh_key_format(text, sizeof text, &k, "plain");
    memset(&k2, 0, sizeof k2);
    r[2] = r[2] && ssh_key_parse_pass(&k2, text, n, comment, sizeof comment, "unused") == 0 &&
           !memcmp(&k, &k2, sizeof k) && !strcmp(comment, "plain");
    n = ssh_key_format_pass(text, sizeof text, &k, "plain", 0, 0);
    r[2] = r[2] && n > 0 && ssh_key_parse(&k2, text, n, 0, 0) == 0;
    errno = 0;
    r[2] = r[2] && ssh_key_format_pass(text, 300, &k, "x", "megasecret", 1) == -1 && errno == EMSGSIZE;

    memset(&k2, 0, sizeof k2);
    r[3] = ssh_key_load_pass(&k2, comment, sizeof comment, "pckeyp", 8, "secret") == 0 &&
           !memcmp(k2.seed, pc_seed, 32) && !strcmp(comment, "pass@pc");
    memset(&k2, 0, sizeof k2);
    r[3] = r[3] && ssh_key_save_pass(&k, "mega65@home", "mykeyp", 8, "megasecret", 1) == 0 &&
           ssh_key_save_public(k.pub, "mega65@home", "mykeyp.pub", 8) == 0 &&
           ssh_key_load_pass(&k2, comment, sizeof comment, "mykeyp", 8, "megasecret") == 0 &&
           !memcmp(&k, &k2, sizeof k) && !strcmp(comment, "mega65@home");

    for (i = 0; i < 4; i++) OUT[i] = r[i];
    OUT[4] = 0xAA;
    return 0;
}
