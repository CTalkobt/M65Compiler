/* lto_split/lr_lib.c — bump_x for lr_main.c (#1095) */
extern unsigned int x[4];
void bump_x(unsigned char k) { x[k] += 1000; }
