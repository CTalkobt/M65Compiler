/* test_dir_sectors_xemu.c — a file on the directory track read by the DOS
 * (disk45 create --dir-sectors, #1082)
 *
 * Run by test_xemu.sh with a D81 made with --dir-sectors 4 as drive 8: a
 * file JUNK fills all but 5 blocks of the disk, then DIRTRK (12 blocks, a
 * SEQ file of the bytes (i * 7 + 3) & $FF) has 5 sectors there and 7 on
 * track 40 (the script checks its chain), and SMALL (1 block, "HELLO") is
 * on track 40 only.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] DIRTRK read through, every byte as written
 *   [1] its length: 3000 bytes
 *   [2] SMALL read: the 5 bytes of ASCII "HELLO"
 *   [3] $AA sentinel
 */
#include <stdio.h>
#include <string.h>
#define OUT ((volatile unsigned char *)0xC0C0)

int main(void) {
    FILE *f;
    unsigned int n = 0, bad = 0;
    int c;
    static char small[16];
    static const unsigned char hello[5] = { 0x48, 0x45, 0x4C, 0x4C, 0x4F };
    f = fopen("dirtrk", "r");
    if (f) {
        while ((c = fgetc(f)) != EOF) {
            if ((unsigned char)c != (unsigned char)(n * 7 + 3)) bad++;
            n++;
        }
        fclose(f);
    }
    OUT[0] = f != 0 && bad == 0;
    OUT[1] = n == 3000;
    f = fopen("small", "r");
    n = 0;
    if (f) {
        while (n < sizeof small - 1 && (c = fgetc(f)) != EOF) small[n++] = (char)c;
        fclose(f);
    }
    small[n] = 0;
    /* (the bytes disk45 stored: ASCII "HELLO", not a string literal's encoding) */
    OUT[2] = f != 0 && n == 5 && memcmp(small, hello, 5) == 0;
    OUT[3] = 0xAA;
    return 0;
}
