// Test: __budget(..., exact) (#773): ca45 pads the code so that every path
// takes the same time (NOPs on the shorter way from each branch, a branch
// turned round over them, filler after a routine's return). The padded code
// must still do what it did, on every path; in a loop, every time round.
//
// Expected at $C000: 01 02 03 04 05 06 07 09 0A 0B 0C 0D 0E 0F 10 11 12 13 14 15 16 17 18 AA

#define RESULT(i) (*(volatile unsigned char *)(0xC000 + (i)))

unsigned char v, w, t[4];
unsigned char *p;

// if / else: the shorter arm padded
__budget(cycles = 60, exact) void ifelse(void) {
    if (v) w = 1;
    else { w = 2; t[0] = 3; }
}

// no else: the taken way the shorter (the branch turned round)
__budget(cycles = 90, exact) void taken(void) {
    if (v == 7) { w = 3; t[0] = 2; t[1] = 3; t[2] = 4; }
}

// switch, and both limits exact (filler after the last return)
__budget(cycles = 70, bytes = 100, exact) void sw(void) {
    switch (v) { case 1: w = 5; break; case 2: w = 9; t[3] = 1; break; default: w = 4; break; }
}

// a call into this file: the callee's time fixed
unsigned char inc1(void) { return w + 1; }
__budget(cycles = 70, exact) void call(void) {
    if (v) w = inc1();
}

// a read through a pointer ((zp),z: no NOP right before it)
__budget(cycles = 60, exact) void ptr(void) {
    if (v) w = *p;
}

// a long way taken the shorter (16-bit branches once padded)
__budget(cycles = 800, exact) void far(void) {
    if (v == 9) { t[0] = 0; t[1] = 1; t[2] = 2; t[3] = 3; t[0] = 4; t[1] = 5; t[2] = 6; t[3] = 7; t[0] = 8; t[1] = 9; t[2] = 10; t[3] = 11; t[0] = 12; t[1] = 13; t[2] = 14; t[3] = 15; t[0] = 16; t[1] = 17; t[2] = 18; t[3] = 19; t[0] = 20; t[1] = 21; t[2] = 22; t[3] = 23; t[0] = 24; t[1] = 25; t[2] = 26; t[3] = 27; t[0] = 28; t[1] = 29; t[2] = 30; t[3] = 31; t[0] = 32; t[1] = 33; t[2] = 34; t[3] = 35; t[0] = 36; t[1] = 37; t[2] = 38; t[3] = 39; w = 16; }
}

// a block in a function
void block(void) {
    __budget(cycles = 40, exact) {
        if (v & 1) w++;
    }
    w++;
}

// loops (their exact number of times): the ways round evened, then the start
__budget(cycles = 400, exact) void lsum(void) {
    w = 0;
    for (unsigned char i = 0; i < 4; i++) if (t[i] & 1) w += t[i];
}
__budget(cycles = 400, exact) void lwh(void) {
    unsigned char n = 4;
    w = 0;
    while (n--) { if (t[n] > 2) w++; else w += 2; }
}
__budget(cycles = 400, exact) void ldo(void) {
    unsigned char i = 0;
    w = 0;
    do { if (t[i] == 2) w = i; } while (++i < 4);
}
__budget(cycles = 900, exact) void lnest(void) {
    w = 0;
    for (unsigned char i = 0; i < 2; i++)
        for (unsigned char j = 0; j < 3; j++) if (t[j] > i) w++;
}

// a long gap: delay loops (php phx ldx #n, dex bne, plx plp), the
// parameter kept through them; and in a branch's shorter way
__budget(cycles = 600, exact) unsigned char __fastcall__ addp(unsigned char a) {
    return a + 12;
}
__budget(cycles = 300, exact) void lopsided(void) {
    if (v == 3) { t[0] = 1; t[1] = 2; t[2] = 3; t[3] = 4; t[0] = 5; t[1] = 6; t[2] = 7; t[3] = 8; w = 23; }
}

// a block that begins with its loop (at -O0 the loop's header is the block's
// first instruction): the padding run once on the way in, not each time
// round; the block's every path its 600 cycles (#1178)
void lblk(void) {
    unsigned char n = 5;
    __budget(cycles = 600, exact) {
        while (n--) w += 3;
    }
}

void main() {
    v = 1; ifelse(); RESULT(0) = w;                          // 1
    v = 0; ifelse(); RESULT(1) = w + t[0] - 3;               // 2
    v = 7; taken();  RESULT(2) = w;                          // 3
    v = 6; w = 4; taken(); RESULT(3) = w;                    // 4 (unchanged)
    v = 1; sw(); RESULT(4) = w;                              // 5
    v = 3; sw(); RESULT(5) = w + 2;                          // 6
    v = 2; sw(); RESULT(6) = w - 2 + t[3] - 1;               // 7
    w = 8; v = 1; call(); RESULT(7) = w;                     // 9
    w = 10; v = 0; call(); RESULT(8) = w;                    // 10 (0x0A)
    t[1] = 11; p = &t[1]; v = 1; ptr(); RESULT(9) = w;       // 11 (0x0B)
    w = 12; v = 0; ptr(); RESULT(10) = w;                    // 12 (0x0C)
    w = 11; v = 1; block(); RESULT(11) = w;                  // 13 (0x0D)
    w = 13; v = 2; block(); RESULT(12) = w;                  // 14 (0x0E)
    w = 15; v = 0; block(); RESULT(13) = w - 1;              // 15 (0x0F)
    w = 0; v = 9; far(); RESULT(14) = w;                     // 16 (0x10)
    w = 17; v = 8; far(); RESULT(15) = w;                    // 17 (0x11)
    t[0] = 1; t[1] = 2; t[2] = 3; t[3] = 4;
    lsum();  RESULT(16) = w + 0x0E;                          // 1 + 3: 18 (0x12)
    lwh();   RESULT(17) = w + 0x0D;                          // 1 + 1 + 2 + 2: 19 (0x13)
    ldo();   RESULT(18) = w + 0x13;                          // 1: 20 (0x14)
    lnest(); RESULT(19) = w + 0x10;                          // 3 + 2: 21 (0x15)
    RESULT(20) = addp(10);                                   // 22 (0x16)
    w = 23; v = 2; lopsided(); RESULT(21) = w;               // 23 (0x17, unchanged)
    w = 1; lblk(); RESULT(22) = w + 8;                       // 1 + 5 * 3: 24 (0x18)
    RESULT(23) = 0xAA;
}
