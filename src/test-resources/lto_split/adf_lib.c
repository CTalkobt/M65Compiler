/* lto_split/adf_lib.c — f and Int for adf_main.c (#1095) */
int f(int x) { return x * x; }
int Int(int (*g)(int), int a) { return (*g)(a); }
