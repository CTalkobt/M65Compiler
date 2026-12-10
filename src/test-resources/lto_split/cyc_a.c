/* lto_split/cyc_a.c — check's call of cyc_b.c's report is a tail call (no
 * recursion: check has finished when report runs). Inlined at link time,
 * report's call of again is check's own: check is then on the cycle
 * check -> again -> check and needs a stack frame too (#1095, GCC's
 * pr103052 split one function per file) */
void report(const char *v);
void check(const char *exp) { if (exp[0] == 'c') report("boom"); }
