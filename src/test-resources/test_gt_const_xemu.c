// Test: an 8-bit unsigned x > n / x <= n against a constant (#1168), compiled
// as x >= n + 1 / x < n + 1 (one branch on C) for n below 255; n = 255 as it
// was. Each n of 0, 1, 127, 128, 254, 255 against every x from 0 to 255:
// branched on (if) and as a value (0 / 1), counted; a 16-bit value (0 to 511,
// a high byte not 0) against a constant byte the same way.
//
// Expected at $C0C0: 01 01 01 01 01 01 01 01 01 AA

#define OUT ((volatile unsigned char *)0xC0C0)

volatile unsigned char src;   // (x read back, so nothing is folded)
volatile unsigned int srcw;

#define CHECK(n)                                                           \
    static unsigned char __attribute__((noinline)) check_##n(void) {      \
        unsigned int k, gt_if = 0, le_if = 0, gt_val = 0, le_val = 0;     \
        for (k = 0; k < 256; k++) {                                        \
            unsigned char x;                                               \
            src = (unsigned char)k;                                        \
            x = src;                                                       \
            if (x > n) gt_if++;                                            \
            if (x <= n) le_if++;                                           \
            gt_val += (unsigned char)(x > n);                              \
            le_val += (unsigned char)(x <= n);                             \
        }                                                                  \
        return gt_if == 255u - n && le_if == n + 1u &&                     \
               gt_val == 255u - n && le_val == n + 1u;                     \
    }

#define CHECK16(n)                                                         \
    static unsigned char __attribute__((noinline)) check16_##n(void) {    \
        unsigned int k, gt = 0, le = 0;                                    \
        for (k = 0; k < 512; k++) {                                        \
            unsigned int w;                                                \
            srcw = k;                                                      \
            w = srcw;                                                      \
            if (w > n) gt++;                                               \
            le += (unsigned char)(w <= n);                                 \
        }                                                                  \
        return gt == 511u - n && le == n + 1u;                             \
    }

CHECK16(10)
CHECK16(254)
CHECK(0)
CHECK(1)
CHECK(127)
CHECK(128)
CHECK(254)
CHECK(255)

int main(void) {
    unsigned char i, down = 0;
    OUT[0] = check_0();
    OUT[1] = check_1();
    OUT[2] = check_127();
    OUT[3] = check_128();
    OUT[4] = check_254();
    OUT[5] = check_255();
    // a countdown loop to above 0 by i > n
    for (i = 200; i > 130; i--) down++;
    OUT[6] = down == 70;
    OUT[7] = check16_10();
    OUT[8] = check16_254();
    OUT[9] = 0xAA;
    return 0;
}
