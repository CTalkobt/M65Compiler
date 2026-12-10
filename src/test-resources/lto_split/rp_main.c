/* lto_split/rp_main.c — a pointer live around a loop's back edge whose
 * loop starts with a call: its range started at the call, which the
 * allocator did not count as crossed; the pointer was kept in the register
 * pool, which at() (another object) uses (#1095: test_vt100's row_is split
 * one function per file, without LTO).
 * Results at $C0C0: [0] row_is's answers  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
unsigned char at(unsigned char x, unsigned char y);
unsigned char row_is(unsigned char y, const char *codes) {
    unsigned char i;
    for (i = 0; codes[i]; i++)
        if (at(i, y) != (unsigned char)codes[i]) return 0;
    return 1;
}
int main(void) {
    OUT[0] = row_is(0, "\x01\x02  \x03\x04\x05\x06") && !row_is(0, "\x01\x02\x03");
    OUT[1] = 0xAA;
    return 0;
}
