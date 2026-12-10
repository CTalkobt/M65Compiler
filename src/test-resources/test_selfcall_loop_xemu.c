/* #1107: a function that calls itself as the first instruction of a loop.
 * codes + i is live around the loop's back edge, so its live range starts at
 * the self-call; the self-call must still save it (static allocation keeps it
 * in the function's static block, which the inner call overwrites). Built
 * with -fno-zp-locals too: the values in the static block, not the base page.
 * Results at $C0C0: 01 = pass, then $AA. */
#define OUT ((volatile unsigned char *)0xC0C0)

static unsigned char depth;

unsigned char row_is(unsigned char y, const char *codes) {
    unsigned char i, r = 1;
    (void)y;
    if (depth == 2) return 1;
    depth++;
    /* the inner call runs this loop too: its codes + i ends at the string's end */
    for (i = 0; codes[i]; i++)
        if (row_is(i, codes) != (unsigned char)codes[i]) { r = 0; break; }
    depth--;
    return r;
}

int main(void) {
    depth = 0;
    OUT[0] = row_is(0, "\x01\x01\x01") && depth == 0;
    OUT[1] = 0xAA;
    return 0;
}
