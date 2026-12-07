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

/* not inlined: a member of a file-static struct, at an offset (@_closet+2:
 * the static named with an offset, #1084) */
typedef struct { unsigned int pos; unsigned char stage, x; } thing_t;
static thing_t closet = {0, 4, 0};
unsigned char get_hidden_field(void) { return closet.stage; }

/* inlined: a member of a global struct at an offset (@_shelf+3: _shelf an
 * extern of main.c's code, not "_shelf+3", #1084) */
thing_t shelf = {0, 0, 7};
unsigned char get_shelf_x(void) { return shelf.x; }

/* not inlined: a static local (cc45 never copies one) */
unsigned char next_id(void) { static unsigned char id; return ++id; }

/* not inlined: weak, the link may replace it */
#pragma weak weak_one
unsigned char weak_one(void) { return 1; }
