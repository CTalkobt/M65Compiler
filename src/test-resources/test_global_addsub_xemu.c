/* test_global_addsub_xemu.c — 16-bit x += y with globals: the
 * right-hand global read where it is, the sum stored byte by byte straight
 * into x (lda x / clc / adc y / sta x / lda x+1 / adc y+1 / sta x+1)
 *
 * Results at $C0C0 (01 = pass):
 *   +0 x += y and x -= y, with a carry and a borrow across the bytes
 *   +1 x = y - x and x = x + x (x written while it is read)
 *   +2 a volatile global, and a sum also used after its store
 *   +3 pointers stepped (p += n) and signed values
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

unsigned int ux, uy, uz;
signed int sx, sy;
volatile unsigned int vx;
unsigned char buf[600];
unsigned char *p;
unsigned int step;

void add(void) { ux += uy; }
void sub(void) { ux -= uy; }
void rsub(void) { uz = uy - uz; }
void dbl(void) { uz = uz + uz; }
void vadd(void) { vx += uy; }
unsigned int addget(void) { ux += uy; return ux; }
void padd(void) { p += step; }
void sadd(void) { sx += sy; }

int main(void) {
    unsigned int r;
    ux = 0x12F0; uy = 0x0125; add();
    r = ux == 0x1415;
    ux = 0x1400; uy = 0x0001; sub();
    OUT[0] = r && ux == 0x13FF;
    uy = 0x2000; uz = 0x0301; rsub();
    r = uz == 0x1CFF;
    uz = 0x4081; dbl();
    OUT[1] = r && uz == 0x8102;
    vx = 0x00FF; uy = 0x0101; vadd();
    r = vx == 0x0200;
    ux = 0x7FFF; uy = 2;
    OUT[2] = r && addget() == 0x8001 && ux == 0x8001;
    p = buf; step = 300; padd();
    r = p == buf + 300;
    sx = -5; sy = 3; sadd();
    r = r && sx == -2;
    sx = 100; sy = -300; sadd();
    OUT[3] = r && sx == -200;
    OUT[4] = 0xAA;
    return 0;
}
