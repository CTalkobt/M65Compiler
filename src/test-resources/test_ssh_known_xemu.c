/* test_ssh_known_xemu.c — <ssh.h>'s known-hosts file (#914), on a disk
 *
 * Drive 8 has HOSTS, src/test-resources/test_ssh_known_hosts.seq: OpenSSH
 * known_hosts lines (a comment, a hashed name, an ssh-rsa line, two names on
 * a line in mixed case with a tab and spaces, a port, an @revoked line, a host
 * with two keys, a line over 160 characters). Key A is 00 01 .. 1F, key B
 * 32 x A5 (no connection: c.hostkey set by hand).
 * Results at $C0C0 (01 = pass):
 *   [0] alpha.example, key A: KNOWN (its name in another case in the file)
 *   [1] 192.168.1.5 (the line's second name), key A: KNOWN
 *   [2] alpha.example port 2222: key A CHANGED, key B KNOWN
 *   [3] beta.example (@revoked only), other.example (ssh-rsa only),
 *       longname.example (its line too long): NEW
 *   [4] delta.example (two lines): key A and key B both KNOWN
 *   [5] a file that is not there: NEW
 *   [6] NEWHOSTS made by ssh_known_host_add (gamma.example, key A), then
 *       [gamma.example]:2200 key B appended: both KNOWN, gamma.example with
 *       key B CHANGED
 *   [7] NEWHOSTS's bytes: OpenSSH's two lines exactly
 *   [8] epsilon.example appended to HOSTS: KNOWN, alpha.example still KNOWN
 *   [9] $AA sentinel
 */
#include <ssh.h>
#include <stdio.h>
#include <string.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static ssh_t c;
static unsigned char got[200];

static void key_a(void) {
    unsigned char i;
    for (i = 0; i < 32; i++) c.hostkey[i] = i;
}

static void key_b(void) { memset(c.hostkey, 0xA5, 32); }

static signed int k(const char *file, const char *host, unsigned int port) {
    return ssh_known_host(&c, file, 8, host, port);
}

static const unsigned char want[] =
    a"gamma.example ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZGhscHR4f\n"
    a"[gamma.example]:2200 ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIKWlpaWlpaWlpaWlpaWlpaWlpaWlpaWlpaWlpaWlpaWl\n";

int main(void) {
    fd_t fd;
    signed int n;
    key_a();
    OUT[0] = k("hosts", "alpha.example", 22) == SSH_HOST_KNOWN;
    OUT[1] = k("hosts", "192.168.1.5", 22) == SSH_HOST_KNOWN;
    OUT[2] = k("hosts", "alpha.example", 2222) == SSH_HOST_CHANGED;
    key_b();
    OUT[2] = OUT[2] && k("hosts", "alpha.example", 2222) == SSH_HOST_KNOWN;
    key_a();
    OUT[3] = k("hosts", "beta.example", 22) == SSH_HOST_NEW && k("hosts", "other.example", 22) == SSH_HOST_NEW &&
             k("hosts", "longname.example", 22) == SSH_HOST_NEW;
    OUT[4] = k("hosts", "delta.example", 22) == SSH_HOST_KNOWN;
    key_b();
    OUT[4] = OUT[4] && k("hosts", "delta.example", 22) == SSH_HOST_KNOWN;
    OUT[5] = k("nofile", "alpha.example", 22) == SSH_HOST_NEW;

    key_a();
    OUT[6] = k("newhosts", "gamma.example", 22) == SSH_HOST_NEW &&
             ssh_known_host_add(&c, "newhosts", 8, "gamma.example", 22) == 0;
    key_b();
    OUT[6] = OUT[6] && ssh_known_host_add(&c, "newhosts", 8, "gamma.example", 2200) == 0 &&
             k("newhosts", "gamma.example", 2200) == SSH_HOST_KNOWN && k("newhosts", "gamma.example", 22) == SSH_HOST_CHANGED;
    key_a();
    OUT[6] = OUT[6] && k("newhosts", "gamma.example", 22) == SSH_HOST_KNOWN;

    n = -1;
    if ((fd = cbm_open_ext(8, "newhosts,s,r", 0, 0xFF)) >= 0) {
        n = cbm_read(fd, got, sizeof got);
        cbm_close(fd);
    }
    OUT[7] = n == (signed int)(sizeof want - 1) && memcmp(got, want, sizeof want - 1) == 0;

    OUT[8] = ssh_known_host_add(&c, "hosts", 8, "epsilon.example", 22) == 0 &&
             k("hosts", "epsilon.example", 22) == SSH_HOST_KNOWN && k("hosts", "alpha.example", 22) == SSH_HOST_KNOWN;
    OUT[9] = 0xAA;
    return 0;
}
