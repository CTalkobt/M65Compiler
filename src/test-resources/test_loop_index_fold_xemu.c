/* test_loop_index_fold_xemu.c — a pointer a loop steps by a constant, read
 * in it only as p[j] with j the loop does not change: j's offset added to p
 * before the loop (#1272). Below 128 a byte's doubling; past it, or where j
 * changes before the inner loop, the full offset
 *
 * Results at $C0C0 (01 = pass):
 *   +0 column sums of a 20 x 20 u16 matrix (b[k][j] in the k loop: matmul's)
 *   +1 a row of 200 elements: j * 2 past a byte
 *   +2 j changed in the inner loop: read as written
 *   +3 the pointer read after the inner loop
 *   +4 j stepped before the inner loop (j up to 128: j * 2 is 256)
 *   +5 $AA
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N 20

unsigned int B[N][N];
unsigned int W[3][200];
unsigned int V[2][129];
unsigned int sums[200];
volatile unsigned char vz;

static unsigned char t_cols(void) {
    unsigned char j, k;
    unsigned int s;
    for (k = 0; k < N; k++)
        for (j = 0; j < N; j++) B[k][j] = k * 7 + j * 3 + vz;
    for (j = 0; j < N; j++) {
        s = 0;
        for (k = 0; k < N; k++) s += B[k][j];
        sums[j] = s;
    }
    /* sum over k of 7k + 3j = 7 * 190 + 60j */
    for (j = 0; j < N; j++)
        if (sums[j] != 1330 + 60 * j) return 0;
    return 1;
}

static unsigned char t_wide(void) {
    unsigned char j, k;
    unsigned int s;
    for (k = 0; k < 3; k++)
        for (j = 0; j < 200; j++) W[k][j] = j + k * 1000 + vz;
    for (j = 0; j < 200; j++) {
        s = 0;
        for (k = 0; k < 3; k++) s += W[k][j];
        sums[j] = s;
    }
    for (j = 0; j < 200; j++)
        if (sums[j] != 3000 + 3 * j) return 0;
    return 1;
}

static unsigned char t_changed(void) {
    unsigned char j, k, m;
    unsigned int s;
    for (j = 0; j < N; j++) {
        s = 0;
        m = j;
        for (k = 0; k < 4; k++) { s += B[k][m]; m = (m + 1) % N; }
        if (s != B[0][j] + B[1][(j + 1) % N] + B[2][(j + 2) % N] + B[3][(j + 3) % N]) return 0;
    }
    return 1;
}

static unsigned int *last;
static unsigned char t_after(void) {
    unsigned char j, k;
    unsigned int s, *p;
    for (j = 0; j < N; j++) {
        s = 0;
        p = &B[0][0];
        for (k = 0; k < N; k++) { s += p[j]; p += N; }
        last = p;
        if (s != 1330 + 60 * j) return 0;
    }
    return last == &B[0][0] + N * N;
}

static unsigned char t_stepfirst(void) {
    unsigned char j, k;
    unsigned int s;
    for (k = 0; k < 2; k++)
        for (j = 0; j < 129; j++) V[k][j] = j * 5 + k + vz;
    for (j = 0; j < 128;) {
        j++;
        s = 0;
        for (k = 0; k < 2; k++) s += V[k][j];
        if (s != j * 10 + 1) return 0;
    }
    return 1;
}

int main(void) {
    vz = 0;
    OUT[0] = t_cols();
    OUT[1] = t_wide();
    OUT[2] = t_changed();
    OUT[3] = t_after();
    OUT[4] = t_stepfirst();
    OUT[5] = 0xAA;
    return 0;
}
