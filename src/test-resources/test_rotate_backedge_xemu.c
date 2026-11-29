/* test_rotate_backedge_xemu.c — a value read round a rotated loop's back-edge
 *
 * With the loop's test at the bottom (loop rotation, -frotate-loops), the
 * test loads m_n[k], and the body, laid out before it, reuses that load for
 * m_n[k]--: the value reaches the body round the back-edge. Its live range
 * (first mention to last) began at the body's read, so the bytes between the
 * loop's start and that read went to another value (m_off[k][i], loaded at
 * the top of the body), and m_n[k]-- wrote that back. The ranges of values
 * read before they are written in a loop now cover the whole loop.
 * (test_far_malloc_xemu.c's m_release, built with -frotate-loops.)
 * Each check writes its number at $C0C0 + i (0 when wrong); $AA after the last.
 *
 * Expected at $C0C0: 01 02 03 AA
 */

#define RESULT(i) (*(volatile unsigned char *)(0xC0C0 + (i)))

static unsigned int m_off[2][8], m_size[2][8];
static unsigned char m_free[2][8], m_n[2];

static void m_release(unsigned char k, unsigned int at) {
    unsigned char i, j;
    for (i = 0; i < m_n[k]; i++)
        if (m_off[k][i] == at && !m_free[k][i]) break;
    if (i == m_n[k]) return;
    m_free[k][i] = 1;
    i = 0;
    while (i + 1 < m_n[k]) {
        if (m_free[k][i] == 1 && m_free[k][i + 1] == 1 && m_off[k][i] + m_size[k][i] == m_off[k][i + 1]) {
            m_size[k][i] += m_size[k][i + 1];
            for (j = i + 1; j + 1 < m_n[k]; j++) {
                m_off[k][j] = m_off[k][j + 1];
                m_size[k][j] = m_size[k][j + 1];
                m_free[k][j] = m_free[k][j + 1];
            }
            m_n[k]--;
        } else {
            i++;
        }
    }
}

static void setup(unsigned char k) {
    /* four blocks of 0x100 at 0x1000.. 0x1300, the second and third free */
    unsigned char i;
    m_n[k] = 4;
    for (i = 0; i < 4; i++) {
        m_off[k][i] = 0x1000 + (unsigned int)i * 0x100;
        m_size[k][i] = 0x100;
        m_free[k][i] = (unsigned char)(i == 1 || i == 2);
    }
}

int main(void) {
    for (unsigned char i = 0; i < 4; i++) RESULT(i) = 0;

    /* freeing the first merges blocks 0..2 into one: three blocks fewer than... */
    setup(1);
    m_release(1, 0x1000);
    RESULT(0) = (m_n[1] == 2 && m_size[1][0] == 0x300 && m_free[1][0] == 1 &&
                 m_off[1][1] == 0x1300 && m_free[1][1] == 0) ? 1 : 0;

    /* then the last: everything one free block */
    m_release(1, 0x1300);
    RESULT(1) = (m_n[1] == 1 && m_size[1][0] == 0x400 && m_free[1][0] == 1) ? 2 : 0;

    /* an address not allocated: nothing changes */
    setup(0);
    m_release(0, 0x1234);
    RESULT(2) = (m_n[0] == 4 && m_free[0][0] == 0 && m_free[0][3] == 0) ? 3 : 0;

    RESULT(3) = 0xAA;
    return 0;
}
