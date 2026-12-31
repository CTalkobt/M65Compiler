/* test_frame_address_xemu.c — __builtin_frame_address (Issue #1332: it was a
 * library routine returning whatever $FD/$FE held, which a static-allocation
 * function never sets; now a builtin: the function gets a frame on the stack
 * and level 0 is its frame pointer, outer levels 0)
 *
 * Results at $C0C0 (01 = pass):
 *   [0] three nested calls: each frame address is non-zero and an inner
 *       frame's is below its caller's (the stack grows down)
 *   [1] a local of the function with a frame lies near its frame address
 *       (within 32 bytes)
 *   [2] __builtin_frame_address(1) is 0; the same frame twice is the same
 *   [3] $AA sentinel
 */
#define OUT ((volatile unsigned char *)0xC0C0)
#define N __attribute__((noinline))

static unsigned int fa[3];
static unsigned int near_local;

N static void inner(void) { fa[2] = (unsigned int)__builtin_frame_address(0); }
N static void mid(void) { fa[1] = (unsigned int)__builtin_frame_address(0); inner(); }
N static void outer(void) { fa[0] = (unsigned int)__builtin_frame_address(0); mid(); }

N static unsigned int with_local(void) {
    volatile unsigned char buf[4];
    unsigned int f = (unsigned int)__builtin_frame_address(0);
    unsigned int b = (unsigned int)&buf[0];
    buf[0] = 1;
    near_local = (b > f ? b - f : f - b);
    return f;
}

N static unsigned int twice(void) {
    unsigned int a = (unsigned int)__builtin_frame_address(0);
    unsigned int b = (unsigned int)__builtin_frame_address(0);
    return a == b;
}

N static unsigned int level1(void) { return (unsigned int)__builtin_frame_address(1); }

int main(void) {
    outer();
    OUT[0] = fa[0] != 0 && fa[1] != 0 && fa[2] != 0 && fa[2] < fa[1] && fa[1] < fa[0];
    OUT[1] = with_local() != 0 && near_local < 32;
    OUT[2] = level1() == 0 && twice();
    OUT[3] = 0xAA;
    return 0;
}
