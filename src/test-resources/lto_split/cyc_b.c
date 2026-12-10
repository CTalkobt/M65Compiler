/* lto_split/cyc_b.c — the rest of the cycle (#1095): report and again
 * call (not tail calls) on the way back to check.
 * Results at $C0C0: [0] the depth reached, the calls returned  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
void check(const char *exp);
int depth, back, done;   /* (not static: report is inlined into cyc_a.c) */
void again(void);
void report(const char *v) { again(); done = v[0]; }
void again(void) { if (++depth < 3) check("const"); back++; }
int main(void) {
    check("const");
    OUT[0] = depth == 3 && back == 3 && done == 'b';
    OUT[1] = 0xAA;
    return 0;
}
