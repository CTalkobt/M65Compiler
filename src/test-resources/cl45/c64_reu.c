// cl45 --target=c64: far memory in main's file after reu_init: not reported (#1425)
#include <far_ptr.h>
#include <reu.h>

int main(void) {
    unsigned char __far *p = (unsigned char __far *)0x40000ul;
    if (!reu_init()) return 1;
    *p = 1;
    return 0;
}
