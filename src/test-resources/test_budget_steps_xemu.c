// Test: __budget loops whose step differs between passes, and loops whose
// variable a loop inside steps (#773): counted (and an exact one padded),
// and still doing what they did: each loop's work checked after it ran.
//
// Expected at $C000: 01 01 01 01 01 01 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned char seen[256];
volatile unsigned char flag;
unsigned int sum;

// up by 3 or 5 (the step chosen by seen[] as it is)
__budget(cycles = 30000) unsigned char varied(void) {
    unsigned char i = 0, passes = 0;
    while (i < 200) { passes++; if (seen[i] & 1) i += 3; else i += 5; }
    return passes;
}

// a do loop down by 1 or 3 while i > 2
__budget(cycles = 30000) void down(void) {
    signed char i = 90;
    do { seen[i] = 2; if (flag) i -= 3; else i--; } while (i > 2);
}

// +4 each time round, by the loop inside
__budget(cycles = 30000) void inner4(void) {
    unsigned char i = 0;
    while (i < 60) { unsigned char j; for (j = 0; j < 4; j++) { seen[i] = j; i++; } }
}

// the loop inside may stop early (0 to 3), then one more: 1 to 4 a pass
__budget(cycles = 30000) unsigned char early(void) {
    unsigned char i = 0, passes = 0;
    while (i < 60) { unsigned char j; passes++; for (j = 0; j < 3; j++) { if (flag && j == 1) break; i++; } i++; }
    return passes;
}

// two deep, padded: +6 a pass, every path the same time
__budget(cycles = 9000, exact) void deep(void) {
    unsigned char i = 0;
    while (i < 120) { unsigned char j, q; for (j = 0; j < 2; j++) for (q = 0; q < 3; q++) { sum += i; i++; } }
}

int main(void) {
    unsigned int k, ok;
    for (k = 0; k < 256; k++) seen[k] = 0;

    RESULT(0) = varied() == 40;                          // 0, 5 … 195: 40 passes of 5

    for (k = 0; k < 256; k++) seen[k] = 1;
    RESULT(1) = varied() == 67;                          // 0, 3 … 198: 67 passes of 3

    for (k = 0; k < 256; k++) seen[k] = 0;
    flag = 0;
    down();                                              // 90 … 3
    ok = seen[90] == 2 && seen[3] == 2 && seen[2] == 0;
    flag = 1;
    for (k = 0; k < 256; k++) seen[k] = 0;
    down();                                              // 90, 87 … 3
    RESULT(2) = ok && seen[90] == 2 && seen[87] == 2 && seen[89] == 0 && seen[3] == 2 && seen[0] == 0;

    for (k = 0; k < 256; k++) seen[k] = 9;
    inner4();
    RESULT(3) = seen[0] == 0 && seen[3] == 3 && seen[56] == 0 && seen[59] == 3 && seen[60] == 9;

    flag = 0;
    ok = early() == 15;                                  // 4 a pass
    flag = 1;
    RESULT(4) = ok && early() == 30;                     // 2 a pass

    sum = 0;
    deep();                                              // 0 + 1 + … + 119
    RESULT(5) = sum == 7140;

    RESULT(6) = 0xAA;
    return 0;
}
