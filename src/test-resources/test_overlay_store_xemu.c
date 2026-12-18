/* test_overlay_store_xemu.c — stores through a constant address plus an
 * offset (#1164): a register overlay's members (R->m = v), elements of a
 * constant pointer (((T *)a)[k] = v), absolute stores at -O2; written to RAM
 * at $C100 and read back through a plain pointer.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] byte members, a constant and a parameter (volatile and not)
 *   [1] an array member's element, a constant pointer's element
 *   [2] a 16-bit and a 32-bit member
 *   [3] a volatile member written twice (the last store kept), a variable index
 *   [4] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct r {
    unsigned char a;
    unsigned char b;
    unsigned char c[4];
    unsigned int w;
    unsigned long l;
    unsigned char log[4];
};

#define R   ((volatile struct r *)0xC100)
#define RN  ((struct r *)0xC100)
#define RAW ((volatile unsigned char *)0xC100)

static void __attribute__((noinline)) set_b(unsigned char v) { R->b = v; }
static void __attribute__((noinline)) set_nv(unsigned char v) { RN->c[0] = v; }
static void __attribute__((noinline)) set_w(unsigned int v) { R->w = v; }
static void __attribute__((noinline)) set_l(unsigned long v) { R->l = v; }
static void __attribute__((noinline)) set_i(unsigned char i, unsigned char v) { R->log[i] = v; }

int main(void) {
    unsigned char i;
    for (i = 0; i < 16; i++) RAW[i] = 0;

    R->a = 0x11;
    set_b(0x22);
    set_nv(0x33);
    OUT[0] = RAW[0] == 0x11 && RAW[1] == 0x22 && RAW[2] == 0x33;

    R->c[3] = 0x44;
    ((volatile unsigned char *)0xC100)[4] = 0x55;
    OUT[1] = RAW[5] == 0x44 && RAW[4] == 0x55 && RAW[3] == 0;

    set_w(0xBEEF);
    set_l(0x12345678UL);
    OUT[2] = RAW[6] == 0xEF && RAW[7] == 0xBE &&
             RAW[8] == 0x78 && RAW[9] == 0x56 && RAW[10] == 0x34 && RAW[11] == 0x12;

    R->log[0] = 1;
    R->log[0] = 2;
    for (i = 1; i < 4; i++) set_i(i, (unsigned char)(i * 3));
    OUT[3] = RAW[12] == 2 && RAW[13] == 3 && RAW[14] == 6 && RAW[15] == 9;

    OUT[4] = 0xAA;
    return 0;
}
