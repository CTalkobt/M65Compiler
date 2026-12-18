// Test: __budget loops whose variable goes past its type's sign bit (#1165):
// counted (unsigned char to 200, an unsigned int to 40000, a countdown from
// 250, a while and a do loop), padded by exact (all but the countdown), and
// still doing what they did: each loop's work checked after it ran.
//
// Expected at $C000: 01 01 01 01 01 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned char seen[256];
unsigned int sum, n;

__budget(cycles = 12000, exact) void up200(void) {
    for (unsigned char i = 0; i < 200; i++) seen[i] = 1;
}

__budget(cycles = 4000, exact) void big_step(void) {
    for (unsigned int j = 0; j < 40000u; j += 1000) n++;
}

// (no exact: a > test is two branches, which exact cannot count yet)
__budget(cycles = 12000) void down(void) {
    for (unsigned char i = 250; i > 130; i--) seen[i] = 2;
}

__budget(cycles = 12000, exact) void wloop(void) {
    unsigned char i = 140;
    while (i < 220) { sum += i; i++; }
}

__budget(cycles = 12000, exact) void dloop(void) {
    unsigned char i = 0;
    do { n++; } while (++i != 220);
}

int main(void) {
    unsigned int k, ones = 0, twos = 0;
    for (k = 0; k < 256; k++) seen[k] = 0;

    up200();
    for (k = 0; k < 256; k++) ones += seen[k] == 1;
    RESULT(0) = ones == 200 && seen[199] == 1 && seen[200] == 0;

    n = 0;
    big_step();
    RESULT(1) = n == 40;

    down();
    for (k = 0; k < 256; k++) twos += seen[k] == 2;
    RESULT(2) = twos == 120 && seen[250] == 2 && seen[131] == 2 && seen[130] == 1;

    sum = 0;
    wloop();   // 140 + ... + 219
    RESULT(3) = sum == 14360;

    n = 0;
    dloop();
    RESULT(4) = n == 220;

    RESULT(5) = 0xAA;
    return 0;
}
