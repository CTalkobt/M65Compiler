/* lto_split/pta_lib.c — pointers to arrays defined here, used by
 * pta_main.c through extern declarations (#1095: GCC's strlen-6 split). */
const char ca[2][3] = { "12", "x" };
const char (*pca)[3] = &ca[0];
char va[2][4] = { "abc", "de" };
char (*pva)[4] = &va[1];
