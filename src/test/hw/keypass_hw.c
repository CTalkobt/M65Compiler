/* keypass_hw.c — <crypto.h>'s AES-256-CTR and bcrypt_pbkdf, <ssh.h>'s keys
 * with a passphrase (#941), on a MEGA65: test_bcrypt_xemu.c's checks, then
 * timed: a bcrypt hash (bcrypt_pbkdf, 32 bytes, 1 round), and an ssh-keygen
 * key (-a 1 -N secret) read with ssh_key_parse_pass. Results to the PC
 * (net_log, UDP 6666):
 *
 *     src/test/hw/run_hw.sh src/test/hw/keypass_hw.c
 */
#include <net.h>
#include <ssh.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define main test_main
#include "../../test-resources/test_bcrypt_xemu.c"
#undef main

static const char key_text[] =
    a"-----BEGIN OPENSSH PRIVATE KEY----- "
    a"b3BlbnNzaC1rZXktdjEAAAAACmFlczI1Ni1jdHIAAAAGYmNyeXB0AAAAGAAAABBfklq10M "
    a"/sO+M2kFrgzfSDAAAAAQAAAAEAAAAzAAAAC3NzaC1lZDI1NTE5AAAAIO60RNNzLXTI1lZo "
    a"MNB6NS/6gPSKe3JV3uvxqt0ROx+PAAAAkHNU+OAB5AivE9vbXyTMCi1h+zl0Jza2eUmpB3 "
    a"r0gB0zk9mnW37M61PDSeFH9sRGEAFR7aGKzlT2i4+DFm4VlQG3heO0j7AoV3NatDQvpoev "
    a"opNQptbBaqcJ0/ZCnFq0rIGWO9jE5DpV2XI+jOo3RdRkES9J1N3dggg+MUXsQUy3NZg3dT "
    a"fuveSQ7xe6rbAwPQ== "
    a"-----END OPENSSH PRIVATE KEY----- ";
static const unsigned char seed0[4] = {0xa1, 0xdf, 0x8e, 0xaf};

static char text[sizeof key_text];
static ssh_key_t k;
static char comment[20];

/* hundredths of a second from clock ticks */
static unsigned long cs(clock_t t) {
    return t * 100 / CLOCKS_PER_SEC;
}

int main(void) {
    clock_t t;
    signed int r;
    unsigned char i, ok = 1;
    r = net_init();
    if (!r) r = net_dhcp();
    if (r) printf("NO NETWORK\n");
#ifdef PC_IP
    net_log_to(inet_addr(PC_IP), 6666);
#endif
    net_log("--- keypass_hw (#941)");
    test_main();
    for (i = 0; i < 5; i++)
        if (OUT[i] != 1) ok = 0;
    net_log("test_bcrypt: %02x %02x %02x %02x %02x %02x: %s", OUT[0], OUT[1], OUT[2], OUT[3], OUT[4], OUT[5],
            ok && OUT[5] == 0xAA ? "pass" : "FAIL");

    t = clock();
    r = bcrypt_pbkdf(pw, 8, salt, 4, key, 32, 1);
    t = clock() - t;
    net_log("bcrypt hash: %d, %lu.%02lu s", r, cs(t) / 100, cs(t) % 100);

    memcpy(text, key_text, sizeof key_text);
    t = clock();
    r = ssh_key_parse_pass(&k, text, sizeof key_text - 1, comment, sizeof comment, "secret");
    t = clock() - t;
    net_log("ssh-keygen key, 1 round: %d, %s, comment %s, %lu.%02lu s", r,
            !memcmp(k.seed, seed0, 4) ? "seed ok" : "SEED WRONG", comment, cs(t) / 100, cs(t) % 100);
    net_log("--END--");
    return 0;
}
