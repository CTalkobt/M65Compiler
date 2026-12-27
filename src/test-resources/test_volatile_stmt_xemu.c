/* test_volatile_stmt_xemu.c — a volatile read made for its effect alone
 * is made (#1230): REG(x); (void)REG(x); *p; and the like
 *
 * CIA 1's interrupt control register ($DC0D) clears its flags when read:
 * the timer is run out (flag 0 set), the statement under test reads the
 * register, and a second read must find the flag clear. CIA 1's
 * interrupts are masked and the CPU's held off throughout.
 *
 * Results at $C0C0 (01 = pass):
 *   [0] the flag is set without a read (the test sees it), and
 *       REG(0xDC0D); clears it
 *   [1] (void)REG(0xDC0D);
 *   [2] *p, p a global volatile unsigned char *; p[0]
 *   [3] *q, q a local volatile pointer; *r, r a parameter
 *   [4] REG(0xDC0D), 0; and c->icr, c a volatile struct cia * (icr also
 *       declared volatile)
 *   [5] *(volatile unsigned char *)&c->icr (a cast of a member's address)
 *   [6] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define REG(a) (*(volatile unsigned char *)(a))

struct cia {
    unsigned char pra, prb, ddra, ddrb, talo, tahi, tblo, tbhi;
    unsigned char tod[4], sdr;
    volatile unsigned char icr;
    unsigned char cra, crb;
};

volatile unsigned char *p = (volatile unsigned char *)0xDC0D;
static volatile unsigned char spin;

/* run CIA 1's timer A out once: flag 0 of $DC0D set */
static void arm(void) {
    unsigned char i;
    REG(0xDC04) = 16;
    REG(0xDC05) = 0;
    REG(0xDC0E) = 0x19;              /* force load, one shot, start */
    for (i = 0; i < 200; i++) spin = i;
}

static unsigned char clear_now(void) { return !(REG(0xDC0D) & 1); }

static void by_param(volatile unsigned char *r) { *r; }

int main(void) {
    unsigned char ok;
    volatile unsigned char *q = (volatile unsigned char *)0xDC0D;
    volatile struct cia *c = (volatile struct cia *)0xDC00;

    __asm__("sei");
    REG(0xDC0D) = 0x7F;              /* mask all of CIA 1's interrupts */
    REG(0xDC0D);

    arm();
    ok = !clear_now();               /* (set: the test can see it) */
    arm();
    REG(0xDC0D);
    OUT[0] = ok & clear_now();

    arm();
    (void)REG(0xDC0D);
    OUT[1] = clear_now();

    arm();
    *p;
    ok = clear_now();
    arm();
    p[0];
    OUT[2] = ok & clear_now();

    arm();
    *q;
    ok = clear_now();
    arm();
    by_param(q);
    OUT[3] = ok & clear_now();

    arm();
    REG(0xDC0D), 0;
    ok = clear_now();
    arm();
    c->icr;
    OUT[4] = ok & clear_now();

    arm();
    *(volatile unsigned char *)&c->icr;
    OUT[5] = clear_now();

    OUT[6] = 0xAA;
    __asm__("cli");
    return 0;
}
