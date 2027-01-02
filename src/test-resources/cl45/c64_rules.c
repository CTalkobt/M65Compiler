// cl45 --target=c64: the C64's rules (#1425): the 6510's port, the KERNAL's
// zero page, a MEGA65 register, far memory with no reu_init in main's file;
// the MEGA65's DMA order and I/O knock not checked
#include <far_ptr.h>
#define POKE(a, v) (*(volatile unsigned char *)(a) = (v))
#define PEEK(a) (*(volatile unsigned char *)(a))

unsigned char v;

void banks(void) {
    POKE(0x01, 0x36);           // EXPECT mega65-c64-cpu-port
    v = PEEK(0x01);
    POKE(0xC6, 0);              // EXPECT mega65-c64-kernal-zp
    POKE(0xFB, 0);
    v = PEEK(0x90);
}

void mega65(void) {
    POKE(0xD031, 0x40);         // EXPECT mega65-c64-mega65-io
    v = PEEK(0xD610);           // EXPECT mega65-c64-mega65-io
    POKE(0xD020, 0);
    POKE(0xD418, 15);
}

int main(void) {
    unsigned char __far *p = (unsigned char __far *)0x40000ul;
    *p = 1;                     // EXPECT mega65-c64-far-no-reu
    banks();
    mega65();
    return 0;
}
