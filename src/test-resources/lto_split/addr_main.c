/* lto_split/addr_main.c — calls addr_lib.c's compound (#1095).
 * Results at $C0C0: [0] the stores' value  [1] $AA sentinel */
#define OUT ((volatile unsigned char *)0xC0C0)
void compound(void);
int main(void) {
    *(volatile unsigned char *)0xA0D2 = 0x35;
    compound();
    OUT[0] = *(volatile unsigned char *)0xA0D2 == ((0x35 ^ 0x0F) | 0x80);
    OUT[1] = 0xAA;
    return 0;
}
