/* lto_inline/lib.c: the callees (#1056, link-time inlining, B7) */
extern unsigned char lim;
unsigned int calls;

/* small: inlined into main.c's code at link time */
unsigned char clampc(unsigned char v) { return v > lim ? lim : v; }
int twice(int x) { return x + x; }
void count(void) { calls++; }
unsigned char pick(unsigned char *p, unsigned char i) { return p[i]; }
long widen(unsigned char hi) { return (long)hi << 16; }

/* not inlined: a file-static of this file (main.c's object cannot name it) */
static unsigned char hidden = 9;
unsigned char get_hidden(void) { return hidden; }

/* not inlined: a static local (cc45 never copies one) */
unsigned char next_id(void) { static unsigned char id; return ++id; }

/* not inlined: weak, the link may replace it */
#pragma weak weak_one
unsigned char weak_one(void) { return 1; }
