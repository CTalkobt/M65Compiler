/* -fassume-check (#768): each __assume(e) tested; true, the code goes on
 * (with the fact used); false, __builtin_trap(): the program ends with
 * exit status $FFFE (as abort()), nothing after it runs.
 * $C0C0: 01 01 01 AA 00 — [4] would be $EE had anything run after the
 * failed assumption (cleared first: a MEGA65's RAM keeps what an earlier
 * program left there, #950); test_xemu.sh also checks the status $FFFE at
 * $FD/$FE. Built with -fassume-check. */
static volatile unsigned char *R = (unsigned char *)0xC0C0;   /* written only: $C000-$CFFF reads as ROM */

unsigned int big[300];

unsigned int pick(unsigned int k) {
    __assume(k >= 2 && k < 100);
    return big[k];
}

unsigned char small(unsigned char a, unsigned char b) {
    __assume(a <= 10);
    __assume(b == 3);
    return a + b;
}

int main(void) {
    unsigned int k;
    R[0] = R[1] = R[2] = R[3] = R[4] = 0;
    for (k = 0; k < 300; k++) big[k] = k + 5;

    /* true facts: no trap, the values as without them */
    unsigned char ok = 1;
    for (k = 2; k < 100; k++) ok &= pick(k) == k + 5;
    R[0] = ok;
    R[1] = small(0, 3) == 3 && small(10, 3) == 13;
    R[2] = 1;
    R[3] = 0xAA;
    /* false: k = 250 is not below 100 */
    big[0] = pick(250);
    R[4] = 0xEE;
    return 0;
}
