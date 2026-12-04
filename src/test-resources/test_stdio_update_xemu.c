/* test_stdio_update_xemu.c — <stdio.h>'s '+' modes on the disk, block by
 * block once positioned (stdio_update.c, linked by fseek: a direct-access
 * channel, U1 / B-P / U2, appends through the DOS), on files of several
 * blocks (254 bytes each)
 *
 * Run by test_xemu.sh with an empty D81 attached as drive 8 (xemu -8).
 *
 *   [0] "w+": 1000 bytes (4 blocks) written, read back from 0 and from 600
 *   [1] the same stream: bytes 250-259 (across blocks 0 and 1) and 999
 *       overwritten, every byte read back; on the disk ("r") as well
 *   [2] "r+" of it: an overwrite at 508 (block 2's first byte), the length;
 *       "r+" of a 200-byte file: 100 bytes written at the end (appended,
 *       into a second block)
 *   [3] "a+" of a 50-byte file: writes at the end whatever the position;
 *       reads anywhere
 * (A file reopened is appended to only while it has one block: ROM
 * V920413's DOS cannot append to a longer one, 71 DIR ERROR.)
 *   [4] an fseek past the end and a write: the gap zeros; ftell, SEEK_END
 *   [5] a new file with "a+", one with "w+" closed with nothing written
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#include <stdio.h>
#include <string.h>


#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char pat(unsigned int k) { return (unsigned char)(k * 7 + 3); }

/* the file as "r" reads it: its length, and k (< n) against f(k) */
static unsigned char on_disk(const char *name, unsigned int n, unsigned char (*f)(unsigned int)) {
    FILE *r = fopen(name, "r");
    unsigned int k;
    int c;
    if (!r) return 0;
    for (k = 0; (c = fgetc(r)) != EOF; k++)
        if (k >= n || (unsigned char)c != f(k)) {
            fclose(r);
            return 0;
        }
    fclose(r);
    return k == n;
}

static unsigned char v1(unsigned int k) {
    if (k >= 250 && k < 260) return (unsigned char)(0xA0 + k - 250);
    if (k == 999) return 0x55;
    return pat(k);
}
static unsigned char v2(unsigned int k) {
    if (k == 508) return 0x77;
    return v1(k);
}
static unsigned char v3(unsigned int k) {
    if (k >= 200) return (unsigned char)(k - 200);
    return pat(k);
}
static unsigned char v4(unsigned int k) {
    if (k >= 50) return (unsigned char)(0xE0 + k - 50);
    return pat(k);
}

/* name: n bytes of pat */
static unsigned char make(const char *name, unsigned int n) {
    FILE *w = fopen(name, "w");
    unsigned int k;
    if (!w) return 0;
    for (k = 0; k < n; k++) fputc(pat(k), w);
    return fclose(w) == 0;
}

int main(void) {
    FILE *f;
    unsigned int k;
    unsigned char ok, i;
    for (i = 0; i < 7; i++) OUT[i] = 0;

    /* [0] */
    f = fopen("upd", "w+");
    ok = f != 0;
    for (k = 0; ok && k < 1000; k++) ok = fputc(pat(k), f) == pat(k);
    ok = ok && fseek(f, 0, SEEK_SET) == 0;
    for (k = 0; ok && k < 1000; k++) ok = fgetc(f) == pat(k);
    ok = ok && fgetc(f) == EOF && feof(f);
    ok = ok && fseek(f, 600, SEEK_SET) == 0 && ftell(f) == 600 && fgetc(f) == pat(600);
    OUT[0] = ok;

    /* [1] */
    ok = f && fseek(f, 250, SEEK_SET) == 0;
    for (k = 0; ok && k < 10; k++) ok = fputc(0xA0 + k, f) == 0xA0 + k;
    ok = ok && fseek(f, 999, SEEK_SET) == 0 && fputc(0x55, f) == 0x55;
    ok = ok && fseek(f, 0, SEEK_SET) == 0;
    for (k = 0; ok && k < 1000; k++) ok = fgetc(f) == v1(k);
    ok = ok && fclose(f) == 0 && on_disk("upd", 1000, v1);
    OUT[1] = ok;

    /* [2] */
    f = fopen("upd", "r+");
    ok = f != 0 && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 1000;
    ok = ok && fseek(f, 508, SEEK_SET) == 0 && fputc(0x77, f) == 0x77;
    ok = ok && fseek(f, 507, SEEK_SET) == 0 && fgetc(f) == v2(507) && fgetc(f) == 0x77;
    ok = ok && fclose(f) == 0 && on_disk("upd", 1000, v2);
    ok = ok && make("small", 200);
    f = fopen("small", "r+");
    ok = ok && f && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 200;
    for (k = 0; ok && k < 100; k++) ok = fputc(k, f) == (int)k;
    ok = ok && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 300;
    ok = ok && fseek(f, 199, SEEK_SET) == 0 && fgetc(f) == pat(199) && fgetc(f) == 0;
    ok = ok && fclose(f) == 0 && on_disk("small", 300, v3);
    OUT[2] = ok;

    /* [3] */
    ok = make("app", 50);
    f = fopen("app", "a+");
    ok = ok && f && fseek(f, 10, SEEK_SET) == 0;
    for (k = 0; ok && k < 20; k++) ok = fputc(0xE0 + k, f) == 0xE0 + (int)k;   /* (at the end) */
    ok = ok && fseek(f, 10, SEEK_SET) == 0 && fgetc(f) == pat(10);
    ok = ok && fseek(f, 50, SEEK_SET) == 0 && fgetc(f) == 0xE0;
    ok = ok && fclose(f) == 0 && on_disk("app", 70, v4);
    OUT[3] = ok;

    /* [4] */
    f = fopen("gap", "w+");
    ok = f != 0 && fputc('a', f) == 'a' && fseek(f, 300, SEEK_SET) == 0 && fputc('b', f) == 'b';
    ok = ok && ftell(f) == 301 && fseek(f, 0, SEEK_END) == 0 && ftell(f) == 301;
    ok = ok && fseek(f, 1, SEEK_SET) == 0;
    for (k = 1; ok && k < 300; k++) ok = fgetc(f) == 0;
    ok = ok && fgetc(f) == 'b';
    ok = ok && fclose(f) == 0;
    OUT[4] = ok;

    /* [5] */
    f = fopen("new", "a+");
    ok = f != 0 && fgetc(f) == EOF && fputs("xyz", f) >= 0 && fclose(f) == 0;
    f = fopen("new", "r");
    ok = ok && f && fgetc(f) == 'x' && fgetc(f) == 'y' && fgetc(f) == 'z' && fgetc(f) == EOF;
    if (f) fclose(f);
    f = fopen("empty", "w+");
    ok = ok && f && fclose(f) == 0;
    f = fopen("empty", "r");
    ok = ok && f != 0;
    if (f) fclose(f);
    OUT[5] = ok;

    OUT[6] = 0xAA;
    return 0;
}
