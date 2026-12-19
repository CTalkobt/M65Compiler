// Test: __budget loops whose variable goes past its type's sign bit (#1165):
// counted (unsigned char to 200, an unsigned int to 40000, a countdown from
// 250 (a > test, #1168), a while and a do loop), padded by exact, and still
// doing what they did: each loop's work checked after it ran. And a
// rotated while (n--) loop, which ca45 rewrites to test n on the way in
// and dec / bne at its end (#1140): its bound moved to the loop's new first
// instruction (#1174), in exact and in a limit from __assume.
//
// Expected at $C000: 01 01 01 01 01 01 01 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned char seen[256];
unsigned int sum, n;
unsigned char count, got;

__budget(cycles = 12000, exact) void up200(void) {
    for (unsigned char i = 0; i < 200; i++) seen[i] = 1;
}

__budget(cycles = 4000, exact) void big_step(void) {
    for (unsigned int j = 0; j < 40000u; j += 1000) n++;
}

__budget(cycles = 12000, exact) void down(void) {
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

#pragma cc45 optimize(rotate-loops)
__budget(cycles = 2000, exact) void cdown(void) {
    unsigned char c = 0, m = 40;
    while (m--) c++;
    got = c;
}

#pragma cc45 optimize(rotate-loops)
__budget(cycles = 2000) unsigned char cfact(void) {
    unsigned char c = 0, m = count;
    __assume(m <= 40);
    while (m--) { c++; seen[m] = c; }
    return c;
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

    got = 0;
    cdown();
    RESULT(5) = got == 40;

    count = 0;  k = cfact() == 0;
    count = 1;  k &= cfact() == 1 && seen[0] == 1;
    count = 40; k &= cfact() == 40 && seen[0] == 40 && seen[39] == 1;
    RESULT(6) = k;

    RESULT(7) = 0xAA;
    return 0;
}
