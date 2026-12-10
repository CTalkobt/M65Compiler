/* lto_split/sbv_lib.c — a struct passed by value, read through its
 * address (a bit-field): inlined into sbv_main.c at link time, the
 * parameter stays in memory (not a register-pool slot whose stores were
 * dropped; #1095, GCC's pr89195 split one function per file) */
struct S { unsigned long i : 24; };
volatile unsigned char x;
int foo(struct S d) { return d.i & x; }
