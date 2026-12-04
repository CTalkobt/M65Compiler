/* test_stdio_seq_xemu.c — <stdio.h>'s '+' modes in a program that never
 * calls fseek: sequential, a channel for reading and one for writing
 * (stdio_file.c's __stdio_upd_seq), the block code (stdio_update.c) not
 * linked
 *
 * Run by test_xemu.sh with an empty D81 attached as drive 8 (xemu -8).
 *   [0] "w+": written, then reads give EOF; the file on the disk
 *   [1] "r+": read to the end, then written: appended
 *   [2] "a+": reads from the start; a write goes to the end
 *   [3] "r+" writing before the end (an overwrite): EOF, errno ESPIPE;
 *       "r+" of a missing file NULL
 *   [4] "w+" and "a+" closed with nothing written make the file
 *   [5] "w", "a", "r" as before
 * Results at $C0C0 (01 pass), $AA after the last.
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define OUT ((volatile unsigned char *)0xC0C0)

/* the file as "r" reads it, against s */
static unsigned char on_disk(const char *name, const char *s) {
    FILE *r = fopen(name, "r");
    int c;
    if (!r) return 0;
    while ((c = fgetc(r)) != EOF)
        if (c != (unsigned char)*s++) {
            fclose(r);
            return 0;
        }
    fclose(r);
    return *s == 0;
}

int main(void) {
    FILE *f;
    unsigned char ok, i;
    char line[8];
    for (i = 0; i < 7; i++) OUT[i] = 0;

    /* [0] */
    f = fopen("seq", "w+");
    ok = f && fgetc(f) == EOF && fputs("abc", f) != EOF && fgetc(f) == EOF && feof(f);
    ok = ok && fclose(f) == 0 && on_disk("seq", "abc");
    OUT[0] = ok;

    /* [1] */
    f = fopen("seq", "r+");
    ok = f && fgetc(f) == 'a' && fgetc(f) == 'b' && fgetc(f) == 'c' && fgetc(f) == EOF;
    ok = ok && fputs("de", f) != EOF && fclose(f) == 0 && on_disk("seq", "abcde");
    OUT[1] = ok;

    /* [2] */
    f = fopen("seq", "a+");
    ok = f && fgets(line, 3, f) && strcmp(line, "ab") == 0;
    ok = ok && fputc('f', f) == 'f' && fclose(f) == 0 && on_disk("seq", "abcdef");
    OUT[2] = ok;

    /* [3] */
    f = fopen("seq", "r+");
    errno = 0;
    ok = f && fgetc(f) == 'a' && fputc('z', f) == EOF && errno == ESPIPE;
    ok = ok && fclose(f) == 0 && on_disk("seq", "abcdef");
    ok = ok && fopen("nothere", "r+") == 0;
    OUT[3] = ok;

    /* [4] */
    f = fopen("e1", "w+");
    ok = f && fclose(f) == 0;
    f = fopen("e2", "a+");
    ok = ok && f && fgetc(f) == EOF && fclose(f) == 0;
    f = fopen("e1", "r");
    ok = ok && f;
    if (f) fclose(f);
    f = fopen("e2", "r");
    ok = ok && f;
    if (f) fclose(f);
    OUT[4] = ok;

    /* [5] */
    f = fopen("x", "w");
    ok = f && fputs("ab", f) != EOF && fclose(f) == 0;
    f = fopen("x", "a");
    ok = ok && f && fputc('c', f) == 'c' && fclose(f) == 0 && on_disk("x", "abc");
    OUT[5] = ok;

    OUT[6] = 0xAA;
    return 0;
}
