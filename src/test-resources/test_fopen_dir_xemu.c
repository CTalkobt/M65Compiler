/* test_fopen_dir_xemu.c — fopen("$", "rb") reads the directory (#1092): the
 * name goes to the DOS as given on secondary address 0, so the program reads
 * what LOAD"$" gives (the load address, then the BASIC-listing lines)
 *
 * Its disk (test_xemu.sh): "DIRTEST", with files ALPHA and BETA.
 * Results at $C0C0 (01 = pass):
 *   +0 fopen("$", "rb"): the load address, then the header line (line
 *      number 0, RVS ON, the disk name in quotes); ALPHA and BETA listed
 *   +1 fopen("$:a*", "rb"): ALPHA listed, BETA not
 *
 * (cc45's literals are PETSCII with the letters' case swapped: the names
 * the disk holds as $41-$5A, typed in the default mode, are written in
 * lower case here, as for any fopen name. The load address and the line
 * links are the DOS's own: LOAD"$" relinks the lines, so not checked)
 *   +2 fopen("$", "w") and ("$0", "a"): NULL, errno EINVAL
 *   +3 "$X" and "0:$" are files' names (#785): no such file, NULL
 *   +4 $AA
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char buf[1024];

static unsigned int slurp(const char *name) {
    FILE *f = fopen(name, "rb");
    unsigned int n = 0, r;
    if (!f) return 0;
    while (n < sizeof buf && (r = fread(buf + n, 1, sizeof buf - n, f)) > 0) n += r;
    fclose(f);
    return n;
}

/* the bytes of s in buf[0..n) */
static unsigned char has(unsigned int n, const char *s) {
    unsigned int i, k = strlen(s);
    for (i = 0; i + k <= n; i++)
        if (memcmp(buf + i, s, k) == 0) return 1;
    return 0;
}

int main(void) {
    unsigned int n;
    FILE *f;
    n = slurp("$");
    /* load address (2), line link (2), line number 0, RVS ON, quote, name */
    OUT[0] = n > 40 && buf[4] == 0 && buf[5] == 0 && buf[6] == 0x12 && buf[7] == 0x22 &&
             memcmp(buf + 8, "dirtest", 7) == 0 && has(n, "\"alpha\"") && has(n, "\"beta\"");
    n = slurp("$:a*");
    OUT[1] = n > 20 && has(n, "\"alpha\"") && !has(n, "\"beta\"");
    errno = 0;
    f = fopen("$", "w");
    OUT[2] = f == NULL && errno == EINVAL;
    errno = 0;
    f = fopen("$0", "a");
    OUT[2] = OUT[2] && f == NULL && errno == EINVAL;
    OUT[3] = fopen("$x", "rb") == NULL && fopen("0:$", "rb") == NULL;
    OUT[4] = 0xAA;
    return 0;
}
