/* lto_split/sbv_main.c — calls sbv_lib.c's foo (#1095).
 * Results at $C0C0: [0] foo's result  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
struct S { unsigned long i : 24; };
extern volatile unsigned char x;
int foo(struct S d);
int main(void) {
    struct S d = { 0x123456 };
    x = 0x75;
    OUT[0] = foo(d) == (0x56 & 0x75);
    OUT[1] = 0xAA;
    return 0;
}
