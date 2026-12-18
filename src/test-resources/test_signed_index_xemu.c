/* test_signed_index_xemu.c — a negative index (Issue #1173: cc45 read a
 * signed char index as unsigned, and folded the constant of tab[i + 5] into
 * the address with Y = i alone, so tab[-3 + 5] read tab + 5 + 253)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] tab[du + 5] with a signed char du: -5, -3, 0, 3; an unsigned char too
 *   [1] tab[i + 5] with an int i = -3 (wrapping); a word array, wt[du + 3]
 *   [2] p[du] through a pointer, (tab + 5)[du], du = -3 and -128
 *   [3] stores: buf[du + 6] = v, wb[du + 2] = v, p[du] = v; in a loop,
 *       wl[k + 3] = w and bl[k + 3] = b for k = -3..2, then read back
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

static const unsigned char tab[11] = {25, 16, 9, 4, 1, 0, 1, 4, 9, 16, 25};
static const int wt[7] = {1000, 2000, 3000, 4000, 5000, 6000, 7000};
static unsigned char big[300];
unsigned char buf[12];
int wb[5];
int wl[6];
unsigned char bl[6];
const unsigned char *mid = tab + 5;
volatile signed char g_du;
volatile unsigned char g_u;

N static unsigned char sq(void) { signed char du = g_du; return tab[du + 5]; }
N static unsigned char usq(void) { unsigned char u = g_u; return tab[u + 5]; }
N static unsigned char isq(void) { int i = g_du; return tab[i + 5]; }
N static int wget(void) { signed char du = g_du; return wt[du + 3]; }
N static unsigned char pget(void) { signed char du = g_du; return mid[du]; }
N static unsigned char aget(void) { signed char du = g_du; return (tab + 5)[du]; }
N static unsigned char bget(const unsigned char *p) { signed char du = g_du; return p[du]; }
N static void bput(void) { signed char du = g_du; buf[du + 6] = 77; }
N static void wput(void) { signed char du = g_du; wb[du + 2] = -1234; }
N static void pput(unsigned char *p, unsigned char v) { signed char du = g_du; p[du] = v; }
N static void lput(signed char from) {
    signed char k;
    for (k = from; k < 3; k++) { wl[k + 3] = k * 100; bl[k + 3] = (unsigned char)(k + 10); }
}
N static int lsum(signed char from) {
    signed char k;
    int s = 0;
    for (k = from; k < 3; k++) s += wl[k + 3] + bl[k + 3];
    return s;
}

int main(void) {
    unsigned char ok;

    ok = 1;
    g_du = -5; if (sq() != 25) ok = 0;
    g_du = -3; if (sq() != 9) ok = 0;
    g_du = 0;  if (sq() != 0) ok = 0;
    g_du = 3;  if (sq() != 9) ok = 0;
    g_u = 2;   if (usq() != 4) ok = 0;
    OUT[0] = ok;

    ok = 1;
    g_du = -3; if (isq() != 9) ok = 0;
    g_du = -3; if (wget() != 1000) ok = 0;
    g_du = 2;  if (wget() != 6000) ok = 0;
    OUT[1] = ok;

    ok = 1;
    big[0] = 11; big[150] = 22; big[278] = 33;
    g_du = -3; if (pget() != 9) ok = 0;
    g_du = -3; if (aget() != 9) ok = 0;
    g_du = -128; if (bget(big + 278) != 22) ok = 0;
    g_du = 0;  if (bget(big + 278) != 33) ok = 0;
    OUT[2] = ok;

    ok = 1;
    g_du = -4; bput();
    if (buf[2] != 77 || buf[10] != 0) ok = 0;
    g_du = -2; wput();
    if (wb[0] != -1234 || wb[4] != 0) ok = 0;
    g_du = -100; pput(big + 250, 99);
    if (big[150] != 99 || big[278] != 33) ok = 0;
    lput(-3);
    if (wl[0] != -300 || wl[2] != -100 || wl[5] != 200 || bl[0] != 7 || bl[5] != 12) ok = 0;
    if (lsum(-3) != -300 + (7 + 8 + 9 + 10 + 11 + 12)) ok = 0;
    OUT[3] = ok;

    OUT[4] = 0xAA;
    return 0;
}
