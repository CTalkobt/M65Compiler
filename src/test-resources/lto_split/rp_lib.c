/* lto_split/rp_lib.c — at() for rp_main.c: its arguments widened in the
 * register pool for get() (as test_vt100's at() for getch_xy; #1095) */
static unsigned char cells[8] = { 1, 2, 32, 32, 3, 4, 5, 6 };
unsigned char get(unsigned int x, unsigned int y) __attribute__((noinline));
unsigned char get(unsigned int x, unsigned int y) { return cells[(x + y * 8) & 7]; }
unsigned char at(unsigned char x, unsigned char y) { return get(x, y); }
