/* lto_inline_os/main.c: 17 calls of lib.c's wait_frame (#1086): at -Os
 * ln45 keeps them calls (each inlined copy is larger than its jsr) */
void wait_frame(void);
unsigned char out;

int main(void) {
    wait_frame(); out = 0;
    wait_frame(); out = 1;
    wait_frame(); out = 2;
    wait_frame(); out = 3;
    wait_frame(); out = 4;
    wait_frame(); out = 5;
    wait_frame(); out = 6;
    wait_frame(); out = 7;
    wait_frame(); out = 8;
    wait_frame(); out = 9;
    wait_frame(); out = 10;
    wait_frame(); out = 11;
    wait_frame(); out = 12;
    wait_frame(); out = 13;
    wait_frame(); out = 14;
    wait_frame(); out = 15;
    wait_frame(); out = 16;
    return 0;
}
