/* test_const_store2_xemu.c — constants stored field by field (#1130, #1138): ca45
 * stores a constant from a register that holds it already and drops the
 * load (stx _job+9 with X 0, not lda #0 / sta), so every byte must be the
 * constant the C wrote
 *
 * Results at $C0C0 (01 = pass):
 *   +0 a DMA job filled field by field: its 18 bytes
 *   +1 the same job cleared in part (count 1, source 0, destination $101)
 *   +2 a char function storing constants and returning one (X its high byte)
 *   +3 constants alternating with a parameter's bytes
 *   +4 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)

struct dmalist {
    unsigned char opt0, optarg0, opt1, optarg1, end_opts, cmd;
    unsigned int count, src;
    unsigned char srcb;
    unsigned int dst;
    unsigned char dstb, cmdhi;
    unsigned int modulo;
    unsigned char pad;
};
struct dmalist job;
unsigned char cells[8];

static const unsigned char want0[18] = {0x0A, 0x80, 0x81, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x6C,
                                        0x0D, 0x34, 0x12, 0x05, 0x00, 0x00, 0x00, 0x01};
static const unsigned char want1[18] = {0x0A, 0x80, 0x81, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00,
                                        0x00, 0x01, 0x01, 0x05, 0x00, 0x00, 0x00, 0x01};

void fill(unsigned int dst, unsigned char bank) {
    job.opt0 = 0x0A; job.optarg0 = 0x80; job.opt1 = 0x81; job.optarg1 = 0x00;
    job.end_opts = 0; job.cmd = 0;
    job.count = 512;
    job.src = 0x6C00; job.srcb = 0x0D;
    job.dst = dst; job.dstb = bank;
    job.cmdhi = 0; job.modulo = 0; job.pad = 1;
}

void clear_part(void) { job.cmd = 1; job.count = 1; job.src = 0; job.srcb = 0; job.dst = 0x101; }

unsigned char marks(void) {
    cells[0] = 3; cells[1] = 0; cells[2] = 3; cells[3] = 0;
    return 3;
}

void mixed(unsigned int v) {
    cells[4] = 7; cells[5] = (unsigned char)v; cells[6] = 7; cells[7] = (unsigned char)(v >> 8);
}

static unsigned char same(const unsigned char *a, const unsigned char *b, unsigned char n) {
    while (n--) if (*a++ != *b++) return 0;
    return 1;
}

int main(void) {
    unsigned int r;
    fill(0x1234, 5);
    OUT[0] = same((const unsigned char *)&job, want0, 18);
    clear_part();
    OUT[1] = same((const unsigned char *)&job, want1, 18);
    r = marks();
    OUT[2] = r == 3 && cells[0] == 3 && cells[1] == 0 && cells[2] == 3 && cells[3] == 0;
    mixed(0x9C42);
    OUT[3] = cells[4] == 7 && cells[5] == 0x42 && cells[6] == 7 && cells[7] == 0x9C;
    OUT[4] = 0xAA;
    return 0;
}
