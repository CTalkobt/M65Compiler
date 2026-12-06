/* sshkeygen.c — ssh-keygen on the MEGA65: an Ed25519 key pair for SSH
 *
 *     RUN "SSHKEYGEN"
 *
 * 1. Makes a key pair (<ssh.h>'s ssh_key_generate: 32 bytes from the
 *    hardware's random numbers, the public key from them) and writes it to
 *    drive 8 as OpenSSH writes it: the private key (default name
 *    "id_ed25519", OpenSSH's "-----BEGIN OPENSSH PRIVATE KEY-----" form,
 *    no passphrase) and its public line ("id_ed25519.pub", "ssh-ed25519
 *    AAAA... comment"). A file of that name is replaced only when you say
 *    so.
 * 2. Shows the public line of a key file that is there (made here, or by
 *    ssh-keygen on a PC and copied to the disk: disk45 add).
 * Either way the key's fingerprint is shown as OpenSSH shows it
 * ("SHA256:..."). The files are ASCII, so they copy to a PC as they are
 * (disk45 extract) and ssh -i takes the private key. sshcopyid puts the
 * public line in a server's authorized_keys.
 *
 * -DDEMO (make demo-prg, for make test in xemu): no keyboard; makes the
 * key "demokey" (comment "mega65-demo"), loads it back and shows its line;
 * the test then has the PC's ssh-keygen read the files.
 */
#include <ssh.h>
#include <crypto.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define DRIVE 8

static ssh_key_t key;
static char line[200], name[24], pubname[28], comment[40], answer[8];

static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* OpenSSH's fingerprint: SHA256: and the SHA-256 of the key's blob in
 * base64 without its '=' */
static void fingerprint(const unsigned char pub[32]) {
    static const unsigned char head[] = {0, 0, 0, 11, 's', 's', 'h', '-', 'e', 'd', '2', '5', '5', '1', '9', 0, 0, 0, 32};
    static unsigned char ascii_head[sizeof head];
    sha256_ctx c;
    unsigned char h[33], i, k;
    unsigned long v;
    for (i = 0; i < sizeof head; i++) {         /* (cc45's letters are PETSCII: the blob's are ASCII) */
        k = head[i];
        ascii_head[i] = (unsigned char)(k >= 0x41 && k <= 0x5A ? k + 0x20 : k);
    }
    sha256_init(&c);
    sha256_update(&c, ascii_head, sizeof ascii_head);
    sha256_update(&c, pub, 32);
    sha256_final(&c, h);
    h[32] = 0;
    printf("SHA256:");
    for (i = 0; i < 33; i += 3) {
        v = ((unsigned long)h[i] << 16) | ((unsigned int)h[i + 1] << 8) | h[i + 2];
        for (k = 0; k < 4 && (i < 30 || k < 3); k++) putchar(b64[(unsigned char)(v >> (18 - 6 * k)) & 63]);
    }
    putchar('\n');
}

/* the public line (ASCII) on the screen: its letters in PETSCII */
static void show_line(const char *t) {
    unsigned char ch;
    while ((ch = (unsigned char)*t++) != 0) {
        if (ch >= 0x61 && ch <= 0x7A) ch = (unsigned char)(ch - 0x20);
        else if (ch >= 0x41 && ch <= 0x5A) ch = (unsigned char)(ch + 0x80);
        putchar(ch);
    }
    putchar('\n');
}

/* a line typed (the default when only RETURN) */
static void ask(const char *prompt, char *to, unsigned char size, const char *dflt) {
    static char in[80];
    printf("%s", prompt);
    if (dflt) printf(" [%s]", dflt);
    printf(": ");
    if (!gets(in)) in[0] = 0;
    if (!in[0] && dflt) strcpy(in, dflt);
    strncpy(to, in, size - 1);
    to[size - 1] = 0;
}

static unsigned char load_and_show(void) {
    if (ssh_key_load(&key, comment, sizeof comment, name, DRIVE)) {
        printf("%s: not read (errno %d%s)\n", name, errno,
               errno == ENOENT ? ": no such file" : errno == EOPNOTSUPP ? ": a passphrase, or not ed25519" : "");
        return 0;
    }
    if (ssh_key_public_line(line, sizeof line, key.pub, comment) < 0) return 0;
    memset(key.seed, 0, sizeof key.seed);
    printf("\nthe public key (for a server's authorized_keys):\n\n");
    show_line(line);
    printf("\nfingerprint ");
    fingerprint(key.pub);
    return 1;
}

static unsigned char make(void) {
    signed int r;
    if (!name[0]) return 0;
    strcpy(pubname, name);
    strcat(pubname, ".pub");
#ifndef DEMO
    if (!ssh_key_load(&key, 0, 0, name, DRIVE) || errno != ENOENT) {
        memset(&key, 0, sizeof key);
        ask("it is there: replace it (y/n)", answer, sizeof answer, "n");
        if (answer[0] != 'y' && answer[0] != 'Y') return 0;
    }
#endif
    printf("making the key pair...\n");
    ssh_key_generate(&key);
    r = ssh_key_save(&key, comment, name, DRIVE);
    r = r ? r : ssh_key_save_public(key.pub, comment, pubname, DRIVE);
    memset(key.seed, 0, sizeof key.seed);
    if (r) {
        printf("not written (errno %d)\n", errno);
        return 0;
    }
    printf("written: %s (the private key: keep it to yourself)\n", name);
    printf("         %s (the public key)\n", pubname);
    return 1;
}

int main(void) {
    putchar(14);                        /* upper and lower case */
    printf("sshkeygen: Ed25519 keys for SSH, on drive %d\n\n", DRIVE);
#ifdef DEMO
    strcpy(name, "demokey");
    strcpy(comment, "mega65-demo");
    if (!make()) return 1;
    return load_and_show() ? 0 : 1;
#else
    printf("  1  make a key pair\n");
    printf("  2  show the public key of a key file\n\n");
    ask("which", answer, sizeof answer, "1");
    if (answer[0] == '1') {
        ask("file", name, sizeof name, "id_ed25519");
        ask("comment", comment, sizeof comment, "mega65");
        if (make()) load_and_show();
    } else if (answer[0] == '2') {
        ask("file", name, sizeof name, "id_ed25519");
        load_and_show();
    }
    return 0;
#endif
}
