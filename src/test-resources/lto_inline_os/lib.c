/* lto_inline_os/lib.c: a small function called from 17 places (#1086) */
volatile unsigned char frames;
void wait_frame(void) {
    unsigned char f = frames;
    while (frames == f) {}
}
