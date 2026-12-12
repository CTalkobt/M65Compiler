/* test_addr_fold_xemu.c — address arithmetic as #1132 folds it: the bytes
 * of a symbol's address as lda #<sym / lda #>sym, and p[k + i] (p a
 * pointer, i a byte, k a constant) as element i of p + k
 *
 * Results at $C0C0 (01 = pass):
 *   +0 (unsigned)&sym & 0xFF and >> 8, of an array and of an element past
 *      its first page (the carry into the high byte), as stored bytes
 *   +1 p[5 + i] and p[i + 5] read, i + 5 past 255 (into p's second page)
 *   +2 p[3 + i] written, i + 3 past 255
 *   +3 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned char buf[600];
unsigned char job[4];

void set_job(void) {
    job[0] = (unsigned)buf & 0xFF;
    job[1] = (unsigned)buf >> 8;
    job[2] = (unsigned)&buf[0x1FB] & 0xFF;
    job[3] = (unsigned)&buf[0x1FB] >> 8;
}

unsigned char rd5(unsigned char *p, unsigned char i) { return p[5 + i]; }
unsigned char rd5b(unsigned char *p, unsigned char i) { return p[i + 5]; }
void wr3(unsigned char *p, unsigned char i, unsigned char v) { p[3 + i] = v; }

static unsigned char pat(unsigned int j) { return (unsigned char)(j ^ (j >> 8) * 0x55); }

int main(void) {
    unsigned int j;
    unsigned char ok, i;
    unsigned int a = (unsigned)buf, b = (unsigned)&buf[0x1FB];

    set_job();
    OUT[0] = job[0] == (a & 0xFF) && job[1] == (a >> 8) && job[2] == (b & 0xFF) && job[3] == (b >> 8);

    for (j = 0; j < 600; j++) buf[j] = pat(j);
    ok = 1;
    i = 0;
    do {
        if (rd5(buf + 40, i) != pat(45 + i) || rd5b(buf + 40, i) != pat(45 + i)) ok = 0;
    } while (++i);
    OUT[1] = ok;

    i = 0;
    do wr3(buf, i, (unsigned char)(i ^ 0xC3)); while (++i);
    ok = buf[2] == pat(2) && buf[259] == pat(259);
    for (j = 3; j < 259; j++)
        if (buf[j] != (unsigned char)((j - 3) ^ 0xC3)) ok = 0;
    OUT[2] = ok;

    OUT[3] = 0xAA;
    return 0;
}
